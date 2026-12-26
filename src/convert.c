/*
 * convert.c
 *		Between structs, rows and values of a requested type.
 */
#include "tessera.h"

#include "access/htup_details.h"
#include "catalog/pg_proc.h"
#include "catalog/pg_type.h"
#include "funcapi.h"
#include "miscadmin.h"
#include "parser/parse_coerce.h"
#include "utils/builtins.h"
#include "utils/lsyscache.h"
#include "utils/typcache.h"

/* A field per column of the row, dropped columns left out. */
Struct *
struct_from_row(HeapTupleHeader row)
{
	TupleDesc	desc = lookup_rowtype_tupdesc(HeapTupleHeaderGetTypeId(row),
											  HeapTupleHeaderGetTypMod(row));
	Datum	   *values = palloc(sizeof(Datum) * Max(desc->natts, 1));
	bool	   *nulls = palloc(sizeof(bool) * Max(desc->natts, 1));
	Field	   *fields = palloc(sizeof(Field) * Max(desc->natts, 1));
	int			nfields = 0;
	HeapTupleData tuple;
	Struct	   *result;

	check_stack_depth();		/* a row inside a row comes back here through make_field() */

	tuple.t_len = HeapTupleHeaderGetDatumLength(row);
	ItemPointerSetInvalid(&tuple.t_self);
	tuple.t_tableOid = InvalidOid;
	tuple.t_data = row;
	heap_deform_tuple(&tuple, desc, values, nulls);

	for (int i = 0; i < desc->natts; i++)
	{
		Form_pg_attribute att = TupleDescAttr(desc, i);

		if (att->attisdropped)
			continue;
		make_field(&fields[nfields++], NameStr(att->attname), strlen(NameStr(att->attname)),
				   att->atttypid, values[i], nulls[i]);
	}

	result = build_struct(fields, nfields);
	ReleaseTupleDesc(desc);
	return result;
}

/*
 * A row of the given description, its columns taken from the struct by
 * name.  Columns the struct does not have come from base, or are null.
 */
Datum
row_from_struct(Struct *s, TupleDesc desc, HeapTupleHeader base)
{
	Datum	   *values = palloc0(sizeof(Datum) * Max(desc->natts, 1));
	bool	   *nulls = palloc(sizeof(bool) * Max(desc->natts, 1));

	check_stack_depth();
	memset(nulls, true, sizeof(bool) * desc->natts);

	if (base != NULL)
	{
		HeapTupleData tuple;

		tuple.t_len = HeapTupleHeaderGetDatumLength(base);
		ItemPointerSetInvalid(&tuple.t_self);
		tuple.t_tableOid = InvalidOid;
		tuple.t_data = base;
		heap_deform_tuple(&tuple, desc, values, nulls);
	}

	for (int i = 0; i < desc->natts; i++)
	{
		Form_pg_attribute att = TupleDescAttr(desc, i);
		const char *name = NameStr(att->attname);
		Field		field;

		if (att->attisdropped)
			continue;
		if (find_field(s, name, strlen(name), &field))
			values[i] = convert_field(&field, att->atttypid, att->atttypmod, &nulls[i]);
		else if (nulls[i] && get_typtype(att->atttypid) == TYPTYPE_DOMAIN)
			domain_check((Datum) 0, true, att->atttypid, NULL, NULL);
	}

	return HeapTupleGetDatum(heap_form_tuple(desc, values, nulls));
}

static Datum
call_cast(Oid funcid, Datum value, int32 typmod)
{
	/* the optional arguments of a cast function: typmod, and whether the cast is explicit */
	switch (get_func_nargs(funcid))
	{
		case 1:
			return OidFunctionCall1(funcid, value);
		case 2:
			return OidFunctionCall2(funcid, value, Int32GetDatum(typmod));
		default:
			return OidFunctionCall3(funcid, value, Int32GetDatum(typmod), BoolGetDatum(false));
	}
}

/*
 * The value of a field as type want.  Only what PostgreSQL would convert
 * implicitly is converted, and only if the result cannot depend on session
 * settings, so that callers can be IMMUTABLE and used in indexes.
 */
Datum
convert_field(const Field *field, Oid want, int32 typmod, bool *isnull)
{
	int32		basetypmod = typmod;
	Oid			target = getBaseTypeAndTypmod(want, &basetypmod);
	Oid			source;
	Oid			funcid;
	Datum		value = (Datum) 0;

	*isnull = field->isnull;
	if (!field->isnull)
	{
		value = field_value(field);
		source = getBaseType(field->typid);

		if (source == target)
			 /* nothing to do */ ;
		else if (target == struct_oid() && get_typtype(source) == TYPTYPE_COMPOSITE)
			value = PointerGetDatum(struct_from_row(DatumGetHeapTupleHeader(value)));
		else if (source == struct_oid() && get_typtype(target) == TYPTYPE_COMPOSITE)
		{
			TupleDesc	desc = lookup_rowtype_tupdesc(target, -1);

			value = row_from_struct(DatumGetStructP(value), desc, NULL);
			ReleaseTupleDesc(desc);
		}
		else
		{
			switch (find_coercion_pathway(target, source, COERCION_IMPLICIT, &funcid))
			{
				case COERCION_PATH_RELABELTYPE:
					break;
				case COERCION_PATH_FUNC:
					if (func_volatile(funcid) != PROVOLATILE_IMMUTABLE)
						ereport(ERROR,
								(errcode(ERRCODE_DATATYPE_MISMATCH),
								 errmsg("field \"%.*s\" is %s, and converting it to %s depends on session settings",
										field->namelen, field->name,
										format_type_be(field->typid), format_type_be(want)),
								 errhint("Read it as %s and cast the result.",
										 format_type_be(field->typid))));
					value = call_cast(funcid, value, -1);
					break;
				default:
					ereport(ERROR,
							(errcode(ERRCODE_DATATYPE_MISMATCH),
							 errmsg("field \"%.*s\" is %s, not %s",
									field->namelen, field->name,
									format_type_be(field->typid), format_type_be(want))));
			}
		}

		if (basetypmod >= 0 &&
			find_typmod_coercion_function(target, &funcid) == COERCION_PATH_FUNC)
			value = call_cast(funcid, value, basetypmod);
	}

	if (want != target)
		domain_check(value, *isnull, want, NULL, NULL);
	return value;
}
