/*
 * compare.c
 *		Ordering, equality and hashing.
 *
 * Structs compare like rows, field by field from the first.  At each
 * position the names decide, then the types, then the values, with nulls
 * last and equal to each other.  The same fields in another order make a
 * different struct.
 *
 * Values of a type that has no ordering, such as point or json, compare by
 * their bytes.  A row or an array with such a type inside compares by its
 * fields or elements, because its own bytes also show how it was stored: the
 * same row can be compressed or not.
 *
 * So any two structs compare, which ANALYZE relies on: it sorts a sample of
 * every column whose type has an ordering, and struct has one.
 */
#include "tessera.h"

#include "common/hashfn.h"
#include "miscadmin.h"
#include "utils/array.h"
#include "utils/builtins.h"
#include "utils/fmgrprotos.h"
#include "utils/lsyscache.h"
#include "utils/memutils.h"
#include "utils/typcache.h"

PG_FUNCTION_INFO_V1(struct_eq);
PG_FUNCTION_INFO_V1(struct_ne);
PG_FUNCTION_INFO_V1(struct_lt);
PG_FUNCTION_INFO_V1(struct_le);
PG_FUNCTION_INFO_V1(struct_ge);
PG_FUNCTION_INFO_V1(struct_gt);
PG_FUNCTION_INFO_V1(struct_cmp);
PG_FUNCTION_INFO_V1(struct_hash);
PG_FUNCTION_INFO_V1(struct_hash_extended);

static int	compare_values(const Field *a, const Field *b);
static int	compare_structs(Struct *a, Struct *b);
static uint64 hash_struct(Struct *s, uint64 seed);

/*
 * The field's type with its comparison and hash functions, or NULL if it has
 * no ordering.  A dropped type is an error: falling back to bytes for it
 * would change the order of an index built while the type was there.
 */
static TypeCacheEntry *
ordered_type(const Field *field)
{
	TypeCacheEntry *type;

	if (!type_exists(field->typid))
		report_dead_type(field);
	type = lookup_type_cache(field->typid,
							 TYPECACHE_CMP_PROC_FINFO | TYPECACHE_HASH_EXTENDED_PROC_FINFO);
	return OidIsValid(type->cmp_proc_finfo.fn_oid) ? type : NULL;
}

/* ------------------------------------------------------ Rows and arrays ------------------------------------------------------- */

static Struct *
row_of(const Field *field)
{
	return struct_from_row(DatumGetHeapTupleHeader(field_value(field)));
}

static ArrayType *
array_of(const Field *field)
{
	return DatumGetArrayTypeP(field_value(field));
}

/* The elements of an array as fields without names. */
static Field *
array_elements(ArrayType *array, int *nelems)
{
	Oid			typid = ARR_ELEMTYPE(array);
	int16		typlen;
	bool		typbyval;
	char		typalign;
	Datum	   *values;
	bool	   *nulls;
	Field	   *elems;

	get_typlenbyvalalign(typid, &typlen, &typbyval, &typalign);
	deconstruct_array(array, typid, typlen, typbyval, typalign, &values, &nulls, nelems);
	elems = palloc(sizeof(Field) * Max(*nelems, 1));
	for (int i = 0; i < *nelems; i++)
		make_field(&elems[i], "", 0, typid, values[i], nulls[i]);
	return elems;
}

/* --------------------------------------------------------- Comparing ---------------------------------------------------------- */

static int
compare_bytes(const char *a, uint32 alen, const char *b, uint32 blen)
{
	int			result = memcmp(a, b, Min(alen, blen));

	return result != 0 ? result : (alen > blen) - (alen < blen);
}

/* The order of array_cmp(): by the elements, then their number, then the dimensions and lower bounds. */
static int
compare_arrays(ArrayType *a, ArrayType *b)
{
	int			na;
	int			nb;
	Field	   *ea = array_elements(a, &na);
	Field	   *eb = array_elements(b, &nb);
	int			result = 0;

	for (int i = 0; result == 0 && i < Min(na, nb); i++)
		result = compare_values(&ea[i], &eb[i]);
	if (result == 0)
		result = na - nb;
	if (result == 0)
		result = ARR_NDIM(a) - ARR_NDIM(b);
	/* the lower bounds are stored right after the dimensions */
	for (int i = 0; result == 0 && i < ARR_NDIM(a) * 2; i++)
		result = (ARR_DIMS(a)[i] > ARR_DIMS(b)[i]) - (ARR_DIMS(a)[i] < ARR_DIMS(b)[i]);
	return result;
}

/* Two values of the same type. */
static int
compare_values(const Field *a, const Field *b)
{
	TypeCacheEntry *type;
	MemoryContext scratch;
	MemoryContext caller;
	int			result;

	if (a->isnull || b->isnull)
		return (int) a->isnull - (int) b->isnull;

	type = ordered_type(a);
	if (type != NULL)
		return DatumGetInt32(FunctionCall2Coll(&type->cmp_proc_finfo, type->typcollation,
											   field_value(a), field_value(b)));

	if (!type_is_rowtype(a->typid) && !type_is_array_domain(a->typid))
		return compare_bytes(a->bytes, a->len, b->bytes, b->len);

	/* a sort calls this many times over without freeing anything in between */
	scratch = AllocSetContextCreate(CurrentMemoryContext, "struct comparison", ALLOCSET_SMALL_SIZES);
	caller = MemoryContextSwitchTo(scratch);
	if (type_is_rowtype(a->typid))
		result = compare_structs(row_of(a), row_of(b));
	else
		result = compare_arrays(array_of(a), array_of(b));
	MemoryContextSwitchTo(caller);
	MemoryContextDelete(scratch);
	return result;
}

static int
compare_structs(Struct *a, Struct *b)
{
	FieldWalk	wa;
	FieldWalk	wb;
	Field		fa;
	Field		fb;

	check_stack_depth();

	walk_start(&wa, a);
	walk_start(&wb, b);
	while (walk_next(&wa, &fa) && walk_next(&wb, &fb))
	{
		int			result = compare_bytes(fa.name, fa.namelen, fb.name, fb.namelen);

		if (result != 0)
			return result;
		if (fa.typid != fb.typid)
			return fa.typid < fb.typid ? -1 : 1;
		result = compare_values(&fa, &fb);
		if (result != 0)
			return result;
	}
	return a->nfields - b->nfields;
}

#define COMPARISON(name, op) \
Datum \
name(PG_FUNCTION_ARGS) \
{ \
	Struct	   *a = PG_GETARG_STRUCT_P(0); \
	Struct	   *b = PG_GETARG_STRUCT_P(1); \
	int			result = compare_structs(a, b); \
\
	PG_FREE_IF_COPY(a, 0); \
	PG_FREE_IF_COPY(b, 1); \
	PG_RETURN_BOOL(result op 0); \
}

COMPARISON(struct_eq, ==)
COMPARISON(struct_ne, !=)
COMPARISON(struct_lt, <)
COMPARISON(struct_le, <=)
COMPARISON(struct_ge, >=)
COMPARISON(struct_gt, >)

/* struct_cmp(struct, struct) RETURNS int4 */
Datum
struct_cmp(PG_FUNCTION_ARGS)
{
	Struct	   *a = PG_GETARG_STRUCT_P(0);
	Struct	   *b = PG_GETARG_STRUCT_P(1);
	int			result = compare_structs(a, b);

	PG_FREE_IF_COPY(a, 0);
	PG_FREE_IF_COPY(b, 1);
	PG_RETURN_INT32(result);
}

/* ---------------------------------------------------------- Hashing ----------------------------------------------------------- */

#define ADD_HASH(result, element)	((result) = ((result) << 5) - (result) + (element))

/*
 * Values that compare equal have equal hashes.  A type with an ordering but no
 * hash function, such as bit, hashes to 0, like a null: values of it that
 * compare equal may differ in their bytes.
 */
static uint64
hash_value(const Field *field, uint64 seed)
{
	TypeCacheEntry *type;
	MemoryContext scratch;
	MemoryContext caller;
	uint64		result = 0;

	if (field->isnull)
		return 0;

	type = ordered_type(field);
	if (type != NULL)
	{
		if (!OidIsValid(type->hash_extended_proc_finfo.fn_oid))
			return 0;
		return DatumGetUInt64(FunctionCall2Coll(&type->hash_extended_proc_finfo, type->typcollation,
												field_value(field), UInt64GetDatum(seed)));
	}

	if (!type_is_rowtype(field->typid) && !type_is_array_domain(field->typid))
		return hash_bytes_extended((const unsigned char *) field->bytes, field->len, seed);

	scratch = AllocSetContextCreate(CurrentMemoryContext, "struct hashing", ALLOCSET_SMALL_SIZES);
	caller = MemoryContextSwitchTo(scratch);
	if (type_is_rowtype(field->typid))
		result = hash_struct(row_of(field), seed);
	else
	{
		int			nelems;
		Field	   *elems = array_elements(array_of(field), &nelems);

		for (int i = 0; i < nelems; i++)
			ADD_HASH(result, hash_value(&elems[i], seed));
	}
	MemoryContextSwitchTo(caller);
	MemoryContextDelete(scratch);
	return result;
}

static uint64
hash_struct(Struct *s, uint64 seed)
{
	uint64		result = 0;
	FieldWalk	walk;
	Field		field;

	check_stack_depth();

	walk_start(&walk, s);
	while (walk_next(&walk, &field))
	{
		ADD_HASH(result, hash_bytes_extended((const unsigned char *) field.name, field.namelen, seed));
		ADD_HASH(result, hash_bytes_uint32_extended(field.typid, seed));
		ADD_HASH(result, hash_value(&field, seed));
	}
	return result;
}

/* struct_hash(struct) RETURNS int4: with seed 0 the low half of the extended hash has to equal the plain one */
Datum
struct_hash(PG_FUNCTION_ARGS)
{
	Struct	   *s = PG_GETARG_STRUCT_P(0);
	uint32		result = (uint32) hash_struct(s, 0);

	PG_FREE_IF_COPY(s, 0);
	PG_RETURN_UINT32(result);
}

/* struct_hash_extended(struct, int8) RETURNS int8 */
Datum
struct_hash_extended(PG_FUNCTION_ARGS)
{
	Struct	   *s = PG_GETARG_STRUCT_P(0);
	uint64		result = hash_struct(s, DatumGetUInt64(PG_GETARG_DATUM(1)));

	PG_FREE_IF_COPY(s, 0);
	PG_RETURN_UINT64(result);
}
