/*
 * ops.c
 *		Constructors, field access and editing.
 */
#include "tessera.h"

#include "catalog/pg_type.h"
#include "funcapi.h"
#include "utils/builtins.h"
#include "utils/lsyscache.h"
#include "utils/tuplestore.h"
#include "utils/typcache.h"

PG_FUNCTION_INFO_V1(struct_make);
PG_FUNCTION_INFO_V1(struct_empty);
PG_FUNCTION_INFO_V1(struct_get);
PG_FUNCTION_INFO_V1(struct_get_struct);
PG_FUNCTION_INFO_V1(struct_get_text);
PG_FUNCTION_INFO_V1(struct_typeof);
PG_FUNCTION_INFO_V1(struct_has);
PG_FUNCTION_INFO_V1(struct_merge);
PG_FUNCTION_INFO_V1(struct_remove);
PG_FUNCTION_INFO_V1(struct_fields);
PG_FUNCTION_INFO_V1(struct_to_record);
PG_FUNCTION_INFO_V1(struct_to_row);

static bool
find_field_arg(Struct *s, text *name, Field *field)
{
	return find_field(s, VARDATA_ANY(name), VARSIZE_ANY_EXHDR(name), field);
}

/* -------------------------------------------------------- Constructors -------------------------------------------------------- */

/* struct(VARIADIC "any"): either name, value, name, value, ... or a single row */
Datum
struct_make(PG_FUNCTION_ARGS)
{
	Datum	   *args;
	Oid		   *types;
	bool	   *nulls;
	int			nargs = extract_variadic_args(fcinfo, 0, true, &args, &types, &nulls);
	Field	   *fields;

	if (nargs < 0)
		PG_RETURN_NULL();		/* VARIADIC NULL */

	/* an array of rows is not a row, even when it holds just one */
	if (nargs == 1 && type_is_rowtype(types[0]) && !get_fn_expr_variadic(fcinfo->flinfo))
	{
		if (nulls[0])
			PG_RETURN_NULL();
		PG_RETURN_STRUCT_P(struct_from_row(DatumGetHeapTupleHeader(args[0])));
	}

	if (nargs % 2 != 0)
		ereport(ERROR,
				(errcode(ERRCODE_INVALID_PARAMETER_VALUE),
				 errmsg("struct() takes a row, or pairs of a field name and a value")));

	fields = palloc(sizeof(Field) * Max(nargs / 2, 1));
	for (int i = 0; i < nargs; i += 2)
	{
		text	   *name;

		if (getBaseType(types[i]) != TEXTOID && getBaseType(types[i]) != VARCHAROID)
			ereport(ERROR,
					(errcode(ERRCODE_DATATYPE_MISMATCH),
					 errmsg("argument %d of struct() is a field name and must be text, not %s",
							i + 1, format_type_be(types[i]))));
		if (nulls[i])
			ereport(ERROR,
					(errcode(ERRCODE_NULL_VALUE_NOT_ALLOWED),
					 errmsg("argument %d of struct() is a field name and cannot be null", i + 1)));

		name = DatumGetTextPP(args[i]);
		make_field(&fields[i / 2], VARDATA_ANY(name), VARSIZE_ANY_EXHDR(name),
				   types[i + 1], args[i + 1], nulls[i + 1]);
	}
	PG_RETURN_STRUCT_P(build_struct(fields, nargs / 2));
}

/* struct(): VARIADIC does not match an empty argument list */
Datum
struct_empty(PG_FUNCTION_ARGS)
{
	PG_RETURN_STRUCT_P(build_struct(NULL, 0));
}

/* ------------------------------------------------------- Reading a field ------------------------------------------------------ */

/* get(struct, name text, fallback anyelement) RETURNS anyelement */
Datum
struct_get(PG_FUNCTION_ARGS)
{
	Oid			want = get_fn_expr_argtype(fcinfo->flinfo, 2);
	Field		field;
	Datum		value;
	bool		isnull;

	if (!OidIsValid(want))
		elog(ERROR, "could not determine the requested type");
	if (PG_ARGISNULL(0) || PG_ARGISNULL(1))
		PG_RETURN_NULL();

	if (!find_field_arg(PG_GETARG_STRUCT_P(0), PG_GETARG_TEXT_PP(1), &field))
	{
		if (PG_ARGISNULL(2))
			PG_RETURN_NULL();
		PG_RETURN_DATUM(PG_GETARG_DATUM(2));
	}

	value = convert_field(&field, want, -1, &isnull);
	if (isnull)
		PG_RETURN_NULL();
	PG_RETURN_DATUM(value);
}

/* struct -> name: a field that is itself a struct or a row, as a struct */
Datum
struct_get_struct(PG_FUNCTION_ARGS)
{
	Field		field;
	Datum		value;
	bool		isnull;

	if (!find_field_arg(PG_GETARG_STRUCT_P(0), PG_GETARG_TEXT_PP(1), &field))
		PG_RETURN_NULL();
	if (type_exists(field.typid) &&
		getBaseType(field.typid) != struct_oid() && !type_is_rowtype(field.typid))
		ereport(ERROR,
				(errcode(ERRCODE_DATATYPE_MISMATCH),
				 errmsg("field \"%.*s\" is %s, not a struct",
						field.namelen, field.name, format_type_be(field.typid)),
				 errhint("Use ->> for its text, or get() for the value itself.")));

	value = convert_field(&field, struct_oid(), -1, &isnull);
	if (isnull)
		PG_RETURN_NULL();
	PG_RETURN_DATUM(value);
}

/* struct ->> name: the text a cast to text would give */
Datum
struct_get_text(PG_FUNCTION_ARGS)
{
	Field		field;
	Datum		value;
	Oid			func;
	bool		isvarlena;

	if (!find_field_arg(PG_GETARG_STRUCT_P(0), PG_GETARG_TEXT_PP(1), &field) || field.isnull)
		PG_RETURN_NULL();
	value = field_value(&field);
	getTypeOutputInfo(field.typid, &func, &isvarlena);
	PG_RETURN_TEXT_P(cstring_to_text(OidOutputFunctionCall(func, value)));
}

/* typeof(struct, name text) RETURNS regtype */
Datum
struct_typeof(PG_FUNCTION_ARGS)
{
	Field		field;

	if (!find_field_arg(PG_GETARG_STRUCT_P(0), PG_GETARG_TEXT_PP(1), &field))
		PG_RETURN_NULL();
	PG_RETURN_OID(field.typid);
}

/* struct ? name */
Datum
struct_has(PG_FUNCTION_ARGS)
{
	Field		field;

	PG_RETURN_BOOL(find_field_arg(PG_GETARG_STRUCT_P(0), PG_GETARG_TEXT_PP(1), &field));
}

/* fields(struct) RETURNS TABLE (name text, type regtype, value text) */
Datum
struct_fields(PG_FUNCTION_ARGS)
{
	ReturnSetInfo *rsinfo = (ReturnSetInfo *) fcinfo->resultinfo;
	FieldWalk	walk;
	Field		field;

	InitMaterializedSRF(fcinfo, 0);
	walk_start(&walk, PG_GETARG_STRUCT_P(0));
	while (walk_next(&walk, &field))
	{
		Datum		values[3] = {0};
		bool		nulls[3] = {false, false, true};

		values[0] = PointerGetDatum(cstring_to_text_with_len(field.name, field.namelen));
		values[1] = ObjectIdGetDatum(field.typid);
		/* a dropped type leaves the value null here, so that the rest can still be listed */
		if (!field.isnull && type_exists(field.typid))
		{
			Oid			func;
			bool		isvarlena;

			getTypeOutputInfo(field.typid, &func, &isvarlena);
			values[2] = CStringGetTextDatum(OidOutputFunctionCall(func, field_value(&field)));
			nulls[2] = false;
		}
		tuplestore_putvalues(rsinfo->setResult, rsinfo->setDesc, values, nulls);
	}
	return (Datum) 0;
}

/* ---------------------------------------------------------- Editing ----------------------------------------------------------- */

/* struct || struct: fields of the right one replace those of the left one in place, new ones go to the end */
Datum
struct_merge(PG_FUNCTION_ARGS)
{
	Struct	   *left = PG_GETARG_STRUCT_P(0);
	Struct	   *right = PG_GETARG_STRUCT_P(1);
	Field	   *fields = palloc(sizeof(Field) * Max(left->nfields + right->nfields, 1));
	int			nfields = 0;
	FieldWalk	walk;
	Field		field;
	Field		other;

	walk_start(&walk, left);
	while (walk_next(&walk, &field))
		fields[nfields++] = find_field(right, field.name, field.namelen, &other) ? other : field;

	walk_start(&walk, right);
	while (walk_next(&walk, &field))
	{
		if (!find_field(left, field.name, field.namelen, &other))
			fields[nfields++] = field;
	}
	PG_RETURN_STRUCT_P(build_struct(fields, nfields));
}

/* struct - name */
Datum
struct_remove(PG_FUNCTION_ARGS)
{
	Struct	   *s = PG_GETARG_STRUCT_P(0);
	text	   *name = PG_GETARG_TEXT_PP(1);
	Field	   *fields = palloc(sizeof(Field) * Max(s->nfields, 1));
	int			nfields = 0;
	FieldWalk	walk;

	walk_start(&walk, s);
	while (walk_next(&walk, &fields[nfields]))
	{
		if (fields[nfields].namelen != VARSIZE_ANY_EXHDR(name) ||
			memcmp(fields[nfields].name, VARDATA_ANY(name), fields[nfields].namelen) != 0)
			nfields++;
	}
	PG_RETURN_STRUCT_P(build_struct(fields, nfields));
}

/* ------------------------------------------------------------ Rows ------------------------------------------------------------ */

/* to_record(struct) RETURNS record, for use with a column definition list */
Datum
struct_to_record(PG_FUNCTION_ARGS)
{
	TupleDesc	desc;

	if (get_call_result_type(fcinfo, NULL, &desc) != TYPEFUNC_COMPOSITE)
		ereport(ERROR,
				(errcode(ERRCODE_FEATURE_NOT_SUPPORTED),
				 errmsg("to_record() needs a list of columns"),
				 errhint("Write  FROM to_record(s) AS r(id int, name text).")));
	PG_RETURN_DATUM(row_from_struct(PG_GETARG_STRUCT_P(0), BlessTupleDesc(desc), NULL));
}

/* to_row(struct, base anyelement) RETURNS anyelement */
Datum
struct_to_row(PG_FUNCTION_ARGS)
{
	Oid			want = get_fn_expr_argtype(fcinfo->flinfo, 1);
	Oid			rowtype = OidIsValid(want) ? getBaseType(want) : InvalidOid;
	TupleDesc	desc;
	Datum		row;

	if (get_typtype(rowtype) != TYPTYPE_COMPOSITE)
		ereport(ERROR,
				(errcode(ERRCODE_DATATYPE_MISMATCH),
				 errmsg("the second argument of to_row() must be of a named row type"),
				 errhint("Write  to_row(s, NULL::some_table), or use to_record() for other shapes.")));
	if (PG_ARGISNULL(0))
		PG_RETURN_NULL();

	desc = lookup_rowtype_tupdesc(rowtype, -1);
	row = row_from_struct(PG_GETARG_STRUCT_P(0), desc,
						  PG_ARGISNULL(1) ? NULL : PG_GETARG_HEAPTUPLEHEADER(1));
	ReleaseTupleDesc(desc);
	if (want != rowtype)
		domain_check(row, false, want, NULL, NULL);
	PG_RETURN_DATUM(row);
}
