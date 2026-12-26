/*
 * layout.c
 *		The bytes of a struct: building them and finding fields in them.
 *		See tessera.h for the layout.
 */
#include "tessera.h"

#include "access/tupmacs.h"
#include "catalog/pg_type.h"
#include "commands/extension.h"
#include "utils/builtins.h"
#include "utils/inval.h"
#include "utils/lsyscache.h"
#include "utils/memutils.h"
#include "utils/syscache.h"

PG_MODULE_MAGIC_EXT(.name = "tessera", .version = "dev");

#define NULL_BIT		((uint32) 0x80000000)
#define NAMELEN_MASK	0x3F
#define ALIGN_SHIFT		6

#define TYPES(s)	((Oid *) (s)->data)
#define ENDS(s)		((uint32 *) (TYPES(s) + (s)->nfields))
#define TAGS(s)		((uint8 *) (ENDS(s) + (s)->nfields))
#define NAMES(s)	((char *) (TAGS(s) + (s)->nfields))

#define ALIGN_TO(off, align)	TYPEALIGN(1 << (align), (off))

/* ----------------------------------------------------------- Reading ---------------------------------------------------------- */

void
walk_start(FieldWalk *walk, Struct *s)
{
	uint32		end = NAMES(s) - (char *) s;

	for (int i = 0; i < s->nfields; i++)
		end += TAGS(s)[i] & NAMELEN_MASK;

	walk->s = s;
	walk->next = 0;
	walk->name = NAMES(s);
	walk->end = end;
}

bool
walk_next(FieldWalk *walk, Field *field)
{
	Struct	   *s = walk->s;
	int			i = walk->next;
	uint8		tag;
	uint32		end;

	if (i >= s->nfields)
		return false;

	tag = TAGS(s)[i];
	end = ENDS(s)[i];

	field->name = walk->name;
	field->namelen = tag & NAMELEN_MASK;
	field->typid = TYPES(s)[i];
	field->isnull = (end & NULL_BIT) != 0;
	field->align = tag >> ALIGN_SHIFT;
	field->bytes = NULL;
	field->len = 0;
	end &= ~NULL_BIT;

	if (!field->isnull)
	{
		uint32		start = ALIGN_TO(walk->end, field->align);

		field->bytes = (const char *) s + start;
		field->len = end - start;
	}

	walk->next = i + 1;
	walk->name += field->namelen;
	walk->end = end;
	return true;
}

bool
find_field(Struct *s, const char *name, int namelen, Field *field)
{
	FieldWalk	walk;

	walk_start(&walk, s);
	while (walk_next(&walk, field))
	{
		if (field->namelen == namelen && memcmp(field->name, name, namelen) == 0)
			return true;
	}
	return false;
}

bool
type_exists(Oid typid)
{
	return SearchSysCacheExists1(TYPEOID, ObjectIdGetDatum(typid));
}

void
report_dead_type(const Field *field)
{
	char	   *name = pnstrdup(field->name, field->namelen);

	ereport(ERROR,
			(errcode(ERRCODE_UNDEFINED_OBJECT),
			 errmsg("the type of field \"%s\" (OID %u) has been dropped", name, field->typid),
			 errhint("The other fields are intact: remove this one with  - %s.",
					 quote_literal_cstr(name))));
}

/* The value of a field that is not null.  It points into the struct unless passed by value. */
Datum
field_value(const Field *field)
{
	HeapTuple	tuple = SearchSysCache1(TYPEOID, ObjectIdGetDatum(field->typid));
	Form_pg_type type;
	int16		typlen;
	bool		typbyval;

	Assert(!field->isnull);
	if (!HeapTupleIsValid(tuple))
		report_dead_type(field);
	type = (Form_pg_type) GETSTRUCT(tuple);
	typlen = type->typlen;
	typbyval = type->typbyval;
	ReleaseSysCache(tuple);

	/* catches most cases of an OID that now belongs to another type */
	if (field->len != (typlen > 0 ? (uint32) typlen : (uint32) VARSIZE_ANY(field->bytes)))
		ereport(ERROR,
				(errcode(ERRCODE_DATA_CORRUPTED),
				 errmsg("field \"%.*s\" does not hold a value of type %s",
						field->namelen, field->name, format_type_be(field->typid))));

	return fetch_att(field->bytes, typbyval, typlen);
}

/* ---------------------------------------------------------- Building ---------------------------------------------------------- */

static uint8
align_log2(char typalign)
{
	switch (typalign)
	{
		case TYPALIGN_CHAR:
			return 0;
		case TYPALIGN_SHORT:
			return 1;
		case TYPALIGN_INT:
			return 2;
		case TYPALIGN_DOUBLE:
			return 3;
		default:
			elog(ERROR, "unrecognized typalign: %c", typalign);
	}
	return 0;					/* keep compiler quiet */
}

/*
 * Turns a value into a field ready for build_struct().  The name must stay
 * valid until then.  A row of type record becomes a struct, because the
 * description of an anonymous row lives only in this session, and a literal
 * that never got a type becomes text.
 */
void
make_field(Field *field, const char *name, int namelen, Oid typid, Datum value, bool isnull)
{
	HeapTuple	tuple;
	FormData_pg_type type;

	if (typid == RECORDOID)
	{
		typid = struct_oid();
		if (!isnull)
			value = PointerGetDatum(struct_from_row(DatumGetHeapTupleHeader(value)));
	}
	else if (typid == UNKNOWNOID)
	{
		typid = TEXTOID;
		if (!isnull)
			value = CStringGetTextDatum(DatumGetCString(value));
	}

	tuple = SearchSysCache1(TYPEOID, ObjectIdGetDatum(typid));
	if (!HeapTupleIsValid(tuple))
		elog(ERROR, "cache lookup failed for type %u", typid);
	memcpy(&type, GETSTRUCT(tuple), sizeof(type));
	ReleaseSysCache(tuple);

	if (type.typtype == TYPTYPE_PSEUDO)
		ereport(ERROR,
				(errcode(ERRCODE_FEATURE_NOT_SUPPORTED),
				 errmsg("field \"%.*s\" cannot be of pseudo-type %s",
						namelen, name, format_type_be(typid))));

	field->name = name;
	field->namelen = namelen;
	field->typid = typid;
	field->isnull = isnull;
	field->bytes = NULL;
	field->len = 0;
	field->align = 0;
	if (isnull)
		return;

	if (type.typbyval)
	{
		char	   *buf = palloc0(sizeof(Datum));

		store_att_byval(buf, value, type.typlen);
		field->bytes = buf;
		field->len = type.typlen;
		field->align = align_log2(type.typalign);
	}
	else if (type.typlen > 0)
	{
		field->bytes = DatumGetPointer(value);
		field->len = type.typlen;
		field->align = align_log2(type.typalign);
	}
	else if (type.typlen == -1)
	{
		struct varlena *v = PG_DETOAST_DATUM_PACKED(value);

		if (!VARATT_IS_SHORT(v) && type.typstorage != TYPSTORAGE_PLAIN && VARATT_CAN_MAKE_SHORT(v))
		{
			Size		len = VARATT_CONVERTED_SHORT_SIZE(v);
			char	   *buf = palloc(len);

			SET_VARSIZE_SHORT(buf, len);
			memcpy(buf + VARHDRSZ_SHORT, VARDATA(v), len - VARHDRSZ_SHORT);
			v = (struct varlena *) buf;
		}
		field->bytes = (const char *) v;
		field->len = VARSIZE_ANY(v);
		field->align = VARATT_IS_SHORT(v) ? 0 : align_log2(type.typalign);
	}
	else
		elog(ERROR, "unexpected typlen %d of type %u", type.typlen, typid);
}

static void
check_names(const Field *fields, int nfields)
{
	if (nfields > STRUCT_MAX_FIELDS)
		ereport(ERROR,
				(errcode(ERRCODE_PROGRAM_LIMIT_EXCEEDED),
				 errmsg("a struct can have at most %d fields", STRUCT_MAX_FIELDS)));

	for (int i = 0; i < nfields; i++)
	{
		if (fields[i].namelen == 0)
			ereport(ERROR,
					(errcode(ERRCODE_INVALID_NAME),
					 errmsg("a field name cannot be empty")));
		if (fields[i].namelen > STRUCT_MAX_NAME)
			ereport(ERROR,
					(errcode(ERRCODE_NAME_TOO_LONG),
					 errmsg("field name \"%.*s\" is longer than %d bytes",
							fields[i].namelen, fields[i].name, STRUCT_MAX_NAME)));
		for (int j = 0; j < i; j++)
		{
			if (fields[i].namelen == fields[j].namelen &&
				memcmp(fields[i].name, fields[j].name, fields[i].namelen) == 0)
				ereport(ERROR,
						(errcode(ERRCODE_DUPLICATE_COLUMN),
						 errmsg("field \"%.*s\" appears more than once",
								fields[i].namelen, fields[i].name)));
		}
	}
}

Struct *
build_struct(const Field *fields, int nfields)
{
	Size		size;
	Struct	   *s;
	char	   *name;
	uint32		pos;

	check_names(fields, nfields);

	size = offsetof(Struct, data) + nfields * (sizeof(Oid) + sizeof(uint32) + sizeof(uint8));
	for (int i = 0; i < nfields; i++)
		size += fields[i].namelen;
	pos = size;
	for (int i = 0; i < nfields; i++)
	{
		if (!fields[i].isnull)
			size = ALIGN_TO(size, fields[i].align) + fields[i].len;
		if (!AllocSizeIsValid(size))
			ereport(ERROR,
					(errcode(ERRCODE_PROGRAM_LIMIT_EXCEEDED),
					 errmsg("the struct would be larger than 1 GB")));
	}

	s = palloc0(size);
	SET_VARSIZE(s, size);
	s->nfields = nfields;
	name = NAMES(s);
	for (int i = 0; i < nfields; i++)
	{
		const Field *f = &fields[i];

		memcpy(name, f->name, f->namelen);
		name += f->namelen;
		if (!f->isnull)
		{
			pos = ALIGN_TO(pos, f->align);
			memcpy((char *) s + pos, f->bytes, f->len);
			pos += f->len;
		}
		TYPES(s)[i] = f->typid;
		ENDS(s)[i] = pos | (f->isnull ? NULL_BIT : 0);
		TAGS(s)[i] = (uint8) (f->namelen | (f->align << ALIGN_SHIFT));
	}
	Assert(pos == size);
	return s;
}

/* ------------------------------------------------------- The type's OID ------------------------------------------------------- */

static Oid	cached_struct_oid = InvalidOid;

static void
forget_struct_oid(Datum arg, int cacheid, uint32 hashvalue)
{
	cached_struct_oid = InvalidOid;
}

Oid
struct_oid(void)
{
	static bool registered = false;

	if (!registered)
	{
		CacheRegisterSyscacheCallback(TYPEOID, forget_struct_oid, (Datum) 0);
		registered = true;
	}
	if (!OidIsValid(cached_struct_oid))
	{
		Oid			nsp = get_extension_schema(get_extension_oid("tessera", false));
		Oid			typid = GetSysCacheOid2(TYPENAMENSP, Anum_pg_type_oid,
											CStringGetDatum("struct"), ObjectIdGetDatum(nsp));

		if (!OidIsValid(typid))
			elog(ERROR, "type struct not found in the schema of extension tessera");
		cached_struct_oid = typid;
	}
	return cached_struct_oid;
}
