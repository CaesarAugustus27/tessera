/*
 * io.c
 *		Text and binary forms of a struct.
 *
 * Text:   {id integer: 5, name text: "Ala ma kota", home struct: {city text: Rzym}, note text: null}
 * Binary: int32 number of fields, then for each one its name (null-terminated),
 *		   type OID, length of the value (-1 for null) and the value in its
 *		   type's binary format.
 *
 * Both carry the types, so a struct survives a dump and a client can read
 * one without asking the server what is in it.
 */
#include "tessera.h"

#include <ctype.h>

#include "catalog/pg_type.h"
#include "libpq/pqformat.h"
#include "miscadmin.h"
#include "nodes/miscnodes.h"
#include "parser/parse_type.h"
#include "parser/scansup.h"
#include "utils/builtins.h"
#include "utils/lsyscache.h"

PG_FUNCTION_INFO_V1(struct_in);
PG_FUNCTION_INFO_V1(struct_out);
PG_FUNCTION_INFO_V1(struct_recv);
PG_FUNCTION_INFO_V1(struct_send);

/* -------------------------------------------------------- Text output --------------------------------------------------------- */

static void
append_quoted(StringInfo buf, const char *str, int len)
{
	appendStringInfoChar(buf, '"');
	for (int i = 0; i < len; i++)
	{
		if (str[i] == '"' || str[i] == '\\')
			appendStringInfoChar(buf, str[i]);
		appendStringInfoChar(buf, str[i]);
	}
	appendStringInfoChar(buf, '"');
}

static void
append_name(StringInfo buf, const char *name, int len)
{
	bool		plain = true;

	for (int i = 0; i < len && plain; i++)
		plain = isalnum((unsigned char) name[i]) || name[i] == '_' || IS_HIGHBIT_SET(name[i]);

	if (plain)
		appendBinaryStringInfo(buf, name, len);
	else
		append_quoted(buf, name, len);
}

static void
append_value(StringInfo buf, const char *str)
{
	bool		plain = str[0] != '\0' && pg_strcasecmp(str, "null") != 0;

	for (const char *p = str; *p && plain; p++)
		plain = strchr("\"\\,{}", *p) == NULL && !scanner_isspace(*p);

	if (plain)
		appendStringInfoString(buf, str);
	else
		append_quoted(buf, str, strlen(str));
}

static void
append_struct(StringInfo buf, Struct *s)
{
	FieldWalk	walk;
	Field		field;

	check_stack_depth();

	appendStringInfoChar(buf, '{');
	walk_start(&walk, s);
	while (walk_next(&walk, &field))
	{
		if (walk.next > 1)
			appendStringInfoString(buf, ", ");
		append_name(buf, field.name, field.namelen);

		if (!type_exists(field.typid))
			report_dead_type(&field);

		/* with TYPEMOD_GIVEN, char and bit come out as bpchar and "bit", which mean any length */
		appendStringInfo(buf, " %s: ",
						 format_type_extended(field.typid, -1, FORMAT_TYPE_TYPEMOD_GIVEN));

		if (field.isnull)
			appendStringInfoString(buf, "null");
		else if (field.typid == struct_oid())
			append_struct(buf, DatumGetStructP(field_value(&field)));
		else
		{
			Oid			func;
			bool		isvarlena;

			getTypeOutputInfo(field.typid, &func, &isvarlena);
			append_value(buf, OidOutputFunctionCall(func, field_value(&field)));
		}
	}
	appendStringInfoChar(buf, '}');
}

/* struct_out(struct) RETURNS cstring */
Datum
struct_out(PG_FUNCTION_ARGS)
{
	StringInfoData buf;

	initStringInfo(&buf);
	append_struct(&buf, PG_GETARG_STRUCT_P(0));
	PG_RETURN_CSTRING(buf.data);
}

/* --------------------------------------------------------- Text input --------------------------------------------------------- */

typedef struct Parser
{
	const char *input;			/* the whole string, for error messages */
	const char *p;
	Node	   *escontext;
} Parser;

#define syntax_error(ps, ...) \
	ereturn((ps)->escontext, NULL, \
			(errcode(ERRCODE_INVALID_TEXT_REPRESENTATION), \
			 errmsg("invalid input syntax for type struct: \"%s\"", (ps)->input), \
			 errdetail(__VA_ARGS__)))

static void
skip_space(Parser *ps)
{
	while (scanner_isspace(*ps->p))
		ps->p++;
}

/*
 * Reads a quoted string, or anything up to white space or one of the stop
 * characters.  Returns NULL if a quote is left open.
 */
static char *
read_token(Parser *ps, const char *stops, bool *quoted)
{
	StringInfoData buf;

	initStringInfo(&buf);
	*quoted = (*ps->p == '"');
	if (!*quoted)
	{
		while (*ps->p && !scanner_isspace(*ps->p) && strchr(stops, *ps->p) == NULL)
			appendStringInfoChar(&buf, *ps->p++);
		return buf.data;
	}

	for (ps->p++; *ps->p; ps->p++)
	{
		if (*ps->p == '"')
		{
			ps->p++;
			if (*ps->p != '"')
				return buf.data;
		}
		else if (*ps->p == '\\' && ps->p[1])
			ps->p++;
		appendStringInfoChar(&buf, *ps->p);
	}
	syntax_error(ps, "A quoted string is not closed.");
}

/* Reads a type name: everything up to a colon outside double quotes. */
static char *
read_type_name(Parser *ps, const char *field)
{
	const char *start = ps->p;
	bool		quoted = false;

	for (; *ps->p && (quoted || *ps->p != ':'); ps->p++)
	{
		if (*ps->p == '"')
			quoted = !quoted;
	}
	if (*ps->p != ':' || ps->p == start)
		syntax_error(ps, "Field \"%s\" needs a type, as in  %s text: value.", field, field);
	return pnstrdup(start, ps->p++ - start);
}

static Struct *parse_struct(Parser *ps);

/* Reads "name type: value".  Returns the name, or NULL after a soft error. */
static char *
parse_field(Parser *ps, Field *field)
{
	bool		quoted;
	char	   *name;
	char	   *type;
	Oid			typid;
	int32		typmod;
	Datum		value = (Datum) 0;
	bool		isnull = false;

	name = read_token(ps, ":,{}", &quoted);
	if (name == NULL)
		return NULL;
	if (name[0] == '\0')
		syntax_error(ps, "A field name is missing.");

	skip_space(ps);
	type = read_type_name(ps, name);
	if (type == NULL || !parseTypeString(type, &typid, &typmod, ps->escontext))
		return NULL;
	if (get_typtype(typid) == TYPTYPE_PSEUDO)
		ereturn(ps->escontext, NULL,
				(errcode(ERRCODE_FEATURE_NOT_SUPPORTED),
				 errmsg("field \"%s\" cannot be of pseudo-type %s", name, format_type_be(typid))));

	skip_space(ps);
	if (typid == struct_oid() && *ps->p == '{')
	{
		Struct	   *inner = parse_struct(ps);

		if (inner == NULL)
			return NULL;
		value = PointerGetDatum(inner);
	}
	else
	{
		char	   *str = read_token(ps, ",{}\"", &quoted);
		Oid			func;
		Oid			ioparam;
		FmgrInfo	flinfo;

		if (str == NULL)
			return NULL;
		if (!quoted && str[0] == '\0')
			syntax_error(ps, "Field \"%s\" has no value.", name);
		isnull = !quoted && pg_strcasecmp(str, "null") == 0;

		/* a null goes through the input function too: a domain may refuse it */
		getTypeInputInfo(typid, &func, &ioparam);
		fmgr_info(func, &flinfo);
		if (!InputFunctionCallSafe(&flinfo, isnull ? NULL : str, ioparam, typmod,
								   ps->escontext, &value))
			return NULL;
	}

	make_field(field, name, strlen(name), typid, value, isnull);
	return name;
}

static Struct *
parse_struct(Parser *ps)
{
	int			nfields = 0;
	int			allocated = 8;
	Field	   *fields = palloc(sizeof(Field) * allocated);
	char	   *name;

	check_stack_depth();

	if (*ps->p != '{')
		syntax_error(ps, "A struct starts with \"{\".");
	ps->p++;
	skip_space(ps);
	if (*ps->p == '}')
	{
		ps->p++;
		return build_struct(fields, 0);
	}

	for (;;)
	{
		if (nfields == allocated)
		{
			allocated *= 2;
			fields = repalloc(fields, sizeof(Field) * allocated);
		}
		skip_space(ps);
		name = parse_field(ps, &fields[nfields++]);
		if (name == NULL)
			return NULL;
		skip_space(ps);
		if (*ps->p == '}')
			break;
		if (*ps->p != ',')
			syntax_error(ps, "Expected \",\" or \"}\" after field \"%s\".", name);
		ps->p++;
	}
	ps->p++;
	return build_struct(fields, nfields);
}

/* struct_in(cstring) RETURNS struct */
Datum
struct_in(PG_FUNCTION_ARGS)
{
	Parser		ps;
	Struct	   *result;

	ps.input = ps.p = PG_GETARG_CSTRING(0);
	ps.escontext = fcinfo->context;

	skip_space(&ps);
	result = parse_struct(&ps);
	if (result == NULL)
		PG_RETURN_NULL();
	skip_space(&ps);
	if (*ps.p)
		ereturn(ps.escontext, (Datum) 0,
				(errcode(ERRCODE_INVALID_TEXT_REPRESENTATION),
				 errmsg("invalid input syntax for type struct: \"%s\"", ps.input),
				 errdetail("Unexpected \"%s\" after the closing brace.", ps.p)));
	PG_RETURN_STRUCT_P(result);
}

/* ----------------------------------------------------------- Binary ----------------------------------------------------------- */

/* struct_send(struct) RETURNS bytea */
Datum
struct_send(PG_FUNCTION_ARGS)
{
	Struct	   *s = PG_GETARG_STRUCT_P(0);
	StringInfoData buf;
	FieldWalk	walk;
	Field		field;

	check_stack_depth();

	pq_begintypsend(&buf);
	pq_sendint32(&buf, s->nfields);
	walk_start(&walk, s);
	while (walk_next(&walk, &field))
	{
		pq_sendstring(&buf, pnstrdup(field.name, field.namelen));
		pq_sendint32(&buf, field.typid);
		if (field.isnull)
			pq_sendint32(&buf, -1);
		else
		{
			Oid			func;
			bool		isvarlena;
			Datum		value = field_value(&field);
			bytea	   *out;

			getTypeBinaryOutputInfo(field.typid, &func, &isvarlena);
			out = OidSendFunctionCall(func, value);
			pq_sendint32(&buf, VARSIZE(out) - VARHDRSZ);
			pq_sendbytes(&buf, VARDATA(out), VARSIZE(out) - VARHDRSZ);
		}
	}
	PG_RETURN_BYTEA_P(pq_endtypsend(&buf));
}

/* struct_recv(internal) RETURNS struct */
Datum
struct_recv(PG_FUNCTION_ARGS)
{
	StringInfo	buf = (StringInfo) PG_GETARG_POINTER(0);
	int			nfields = pq_getmsgint(buf, 4);
	Field	   *fields;

	check_stack_depth();

	if (nfields < 0 || nfields > STRUCT_MAX_FIELDS)
		ereport(ERROR,
				(errcode(ERRCODE_INVALID_BINARY_REPRESENTATION),
				 errmsg("invalid number of fields in a struct: %d", nfields)));

	fields = palloc(sizeof(Field) * Max(nfields, 1));
	for (int i = 0; i < nfields; i++)
	{
		const char *name = pq_getmsgstring(buf);
		Oid			typid = pq_getmsgint(buf, 4);
		int			len = pq_getmsgint(buf, 4);
		StringInfoData item;
		Oid			func;
		Oid			ioparam;
		Datum		value;

		if (len < -1 || len > buf->len - buf->cursor)
			ereport(ERROR,
					(errcode(ERRCODE_INVALID_BINARY_REPRESENTATION),
					 errmsg("insufficient data left in message")));
		if (!type_exists(typid) || get_typtype(typid) == TYPTYPE_PSEUDO)
			ereport(ERROR,
					(errcode(ERRCODE_INVALID_BINARY_REPRESENTATION),
					 errmsg("field \"%s\" has an invalid type OID: %u", name, typid)));

		getTypeBinaryInputInfo(typid, &func, &ioparam);
		if (len == -1)
			value = OidReceiveFunctionCall(func, NULL, ioparam, -1);
		else
		{
			initReadOnlyStringInfo(&item, &buf->data[buf->cursor], len);
			buf->cursor += len;
			value = OidReceiveFunctionCall(func, &item, ioparam, -1);
			if (item.cursor != len)
				ereport(ERROR,
						(errcode(ERRCODE_INVALID_BINARY_REPRESENTATION),
						 errmsg("improper binary format in field \"%s\"", name)));
		}
		make_field(&fields[i], name, strlen(name), typid, value, len == -1);
	}
	PG_RETURN_STRUCT_P(build_struct(fields, nfields));
}
