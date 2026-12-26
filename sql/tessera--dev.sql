\echo Use "CREATE EXTENSION tessera" to load this file. \quit

------------------------------------------------------------ The type ------------------------------------------------------------

CREATE TYPE struct;

CREATE FUNCTION struct_in(cstring) RETURNS struct
    AS 'MODULE_PATHNAME' LANGUAGE C STABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_out(struct) RETURNS cstring
    AS 'MODULE_PATHNAME' LANGUAGE C STABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_recv(internal) RETURNS struct
    AS 'MODULE_PATHNAME' LANGUAGE C STABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_send(struct) RETURNS bytea
    AS 'MODULE_PATHNAME' LANGUAGE C STABLE STRICT PARALLEL SAFE;

CREATE TYPE struct (
    INPUT = struct_in,
    OUTPUT = struct_out,
    RECEIVE = struct_recv,
    SEND = struct_send,
    INTERNALLENGTH = VARIABLE,
    -- Values inside lie at offsets counted from the start of the struct, and some need an address divisible by 8,
    -- so the struct itself has to start at such an address.
    ALIGNMENT = double,
    STORAGE = extended
);
COMMENT ON TYPE struct IS 'a list of named values, each with its own type';

---------------------------------------------------------- Constructors ----------------------------------------------------------

CREATE FUNCTION struct(VARIADIC "any") RETURNS struct
    AS 'MODULE_PATHNAME', 'struct_make' LANGUAGE C IMMUTABLE PARALLEL SAFE;
COMMENT ON FUNCTION struct(VARIADIC "any") IS 'a struct from pairs of a name and a value, or from a row';

CREATE FUNCTION struct() RETURNS struct
    AS 'MODULE_PATHNAME', 'struct_empty' LANGUAGE C IMMUTABLE PARALLEL SAFE;
COMMENT ON FUNCTION struct() IS 'a struct without fields';

--------------------------------------------------------- Reading fields ---------------------------------------------------------

CREATE FUNCTION get(s struct, name text, fallback anyelement) RETURNS anyelement
    AS 'MODULE_PATHNAME', 'struct_get' LANGUAGE C IMMUTABLE PARALLEL SAFE;
COMMENT ON FUNCTION get(struct, text, anyelement) IS 'the value of a field as the type of the fallback, which is returned if there is no such field';

CREATE FUNCTION struct_get_struct(struct, text) RETURNS struct
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_get_text(struct, text) RETURNS text
    AS 'MODULE_PATHNAME' LANGUAGE C STABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_has(struct, text) RETURNS boolean
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;

CREATE OPERATOR ->  (LEFTARG = struct, RIGHTARG = text, FUNCTION = struct_get_struct);
CREATE OPERATOR ->> (LEFTARG = struct, RIGHTARG = text, FUNCTION = struct_get_text);
CREATE OPERATOR ?   (LEFTARG = struct, RIGHTARG = text, FUNCTION = struct_has,
                     RESTRICT = contsel, JOIN = contjoinsel);
COMMENT ON OPERATOR ->  (struct, text) IS 'a nested struct or row, as a struct';
COMMENT ON OPERATOR ->> (struct, text) IS 'a field as text';
COMMENT ON OPERATOR ?   (struct, text) IS 'does the struct have this field?';

CREATE FUNCTION typeof(s struct, name text) RETURNS regtype
    AS 'MODULE_PATHNAME', 'struct_typeof' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
COMMENT ON FUNCTION typeof(struct, text) IS 'the type of a field';

CREATE FUNCTION fields(s struct, OUT name text, OUT type regtype, OUT value text) RETURNS SETOF record
    AS 'MODULE_PATHNAME', 'struct_fields' LANGUAGE C STABLE STRICT PARALLEL SAFE ROWS 10;
COMMENT ON FUNCTION fields(struct) IS 'the fields of a struct, one per row';

------------------------------------------------------------ Editing -------------------------------------------------------------

CREATE FUNCTION struct_merge(struct, struct) RETURNS struct
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_remove(struct, text) RETURNS struct
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;

CREATE OPERATOR || (LEFTARG = struct, RIGHTARG = struct, FUNCTION = struct_merge);
CREATE OPERATOR -  (LEFTARG = struct, RIGHTARG = text, FUNCTION = struct_remove);
COMMENT ON OPERATOR || (struct, struct) IS 'both structs in one; fields of the right one win';
COMMENT ON OPERATOR -  (struct, text) IS 'the struct without this field';

-------------------------------------------------------------- Rows --------------------------------------------------------------

CREATE FUNCTION to_record(s struct) RETURNS record
    AS 'MODULE_PATHNAME', 'struct_to_record' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
COMMENT ON FUNCTION to_record(struct) IS 'the struct as a row with the columns listed after AS';

CREATE FUNCTION to_row(s struct, base anyelement) RETURNS anyelement
    AS 'MODULE_PATHNAME', 'struct_to_row' LANGUAGE C IMMUTABLE PARALLEL SAFE;
COMMENT ON FUNCTION to_row(struct, anyelement) IS 'the struct as a row of the type of base, which supplies the missing columns';

------------------------------------------------------------ Comparing -----------------------------------------------------------

CREATE FUNCTION struct_eq(struct, struct) RETURNS boolean
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_ne(struct, struct) RETURNS boolean
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_lt(struct, struct) RETURNS boolean
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_le(struct, struct) RETURNS boolean
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_ge(struct, struct) RETURNS boolean
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_gt(struct, struct) RETURNS boolean
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_cmp(struct, struct) RETURNS integer
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_hash(struct) RETURNS integer
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;
CREATE FUNCTION struct_hash_extended(struct, bigint) RETURNS bigint
    AS 'MODULE_PATHNAME' LANGUAGE C IMMUTABLE STRICT PARALLEL SAFE;

CREATE OPERATOR = (LEFTARG = struct, RIGHTARG = struct, FUNCTION = struct_eq,
                   COMMUTATOR = =, NEGATOR = <>, RESTRICT = eqsel, JOIN = eqjoinsel, HASHES, MERGES);
CREATE OPERATOR <> (LEFTARG = struct, RIGHTARG = struct, FUNCTION = struct_ne,
                    COMMUTATOR = <>, NEGATOR = =, RESTRICT = neqsel, JOIN = neqjoinsel);
CREATE OPERATOR < (LEFTARG = struct, RIGHTARG = struct, FUNCTION = struct_lt,
                   COMMUTATOR = >, NEGATOR = >=, RESTRICT = scalarltsel, JOIN = scalarltjoinsel);
CREATE OPERATOR <= (LEFTARG = struct, RIGHTARG = struct, FUNCTION = struct_le,
                    COMMUTATOR = >=, NEGATOR = >, RESTRICT = scalarlesel, JOIN = scalarlejoinsel);
CREATE OPERATOR >= (LEFTARG = struct, RIGHTARG = struct, FUNCTION = struct_ge,
                    COMMUTATOR = <=, NEGATOR = <, RESTRICT = scalargesel, JOIN = scalargejoinsel);
CREATE OPERATOR > (LEFTARG = struct, RIGHTARG = struct, FUNCTION = struct_gt,
                   COMMUTATOR = <, NEGATOR = <=, RESTRICT = scalargtsel, JOIN = scalargtjoinsel);

CREATE OPERATOR CLASS struct_ops DEFAULT FOR TYPE struct USING btree AS
    OPERATOR 1 <,
    OPERATOR 2 <=,
    OPERATOR 3 =,
    OPERATOR 4 >=,
    OPERATOR 5 >,
    FUNCTION 1 struct_cmp(struct, struct);

CREATE OPERATOR CLASS struct_ops DEFAULT FOR TYPE struct USING hash AS
    OPERATOR 1 =,
    FUNCTION 1 struct_hash(struct),
    FUNCTION 2 struct_hash_extended(struct, bigint);
