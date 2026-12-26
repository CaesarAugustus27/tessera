/*
 * tessera.h
 *		The struct type: a list of named, typed values in one datum.
 *
 * Bytes of a struct, n being the number of fields:
 *
 *		int32	vl_len_
 *		int32	nfields
 *		Oid		types[n]
 *		uint32	ends[n]		where the value ends, counted from the start of the
 *							struct; the high bit marks a null
 *		uint8	tags[n]		name length (low 6 bits), alignment (high 2 bits)
 *		char	names[]		the names, one after another
 *		char	values[]	the values, each aligned as its tag says
 *
 * The alignment is kept next to the value so that a field can be moved to
 * another struct without looking at its type, which may no longer exist.
 */
#ifndef TESSERA_H
#define TESSERA_H

#include "postgres.h"

#include "access/htup_details.h"
#include "access/tupdesc.h"
#include "fmgr.h"
#include "lib/stringinfo.h"

typedef struct Struct
{
	int32		vl_len_;		/* varlena header, do not touch directly */
	int32		nfields;
	char		data[FLEXIBLE_ARRAY_MEMBER];
} Struct;

#define STRUCT_MAX_FIELDS	MaxTupleAttributeNumber
#define STRUCT_MAX_NAME		63

/* One field, either pointing into a struct or about to be put into one. */
typedef struct Field
{
	const char *name;			/* not null-terminated */
	int			namelen;
	Oid			typid;
	bool		isnull;
	const char *bytes;			/* the value as stored, NULL if isnull */
	uint32		len;
	uint8		align;			/* log2 of the alignment of bytes */
} Field;

/* Walks the fields of a struct in order; start with FIELD_WALK(s). */
typedef struct FieldWalk
{
	Struct	   *s;
	int			next;
	const char *name;
	uint32		end;			/* where the previous value ended */
} FieldWalk;

#define DatumGetStructP(d)		((Struct *) PG_DETOAST_DATUM(d))
#define PG_GETARG_STRUCT_P(n)	DatumGetStructP(PG_GETARG_DATUM(n))
#define PG_RETURN_STRUCT_P(s)	PG_RETURN_POINTER(s)

/* layout.c */
extern void walk_start(FieldWalk *walk, Struct *s);
extern bool walk_next(FieldWalk *walk, Field *field);
extern bool find_field(Struct *s, const char *name, int namelen, Field *field);
extern Struct *build_struct(const Field *fields, int nfields);
extern void make_field(Field *field, const char *name, int namelen,
					   Oid typid, Datum value, bool isnull);
extern Datum field_value(const Field *field);
extern bool type_exists(Oid typid);
pg_noreturn extern void report_dead_type(const Field *field);
extern Oid	struct_oid(void);

/* convert.c */
extern Struct *struct_from_row(HeapTupleHeader row);
extern Datum row_from_struct(Struct *s, TupleDesc desc, HeapTupleHeader base);
extern Datum convert_field(const Field *field, Oid want, int32 typmod, bool *isnull);

#endif							/* TESSERA_H */
