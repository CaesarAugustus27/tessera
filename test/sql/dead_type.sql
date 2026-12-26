-- PostgreSQL does not know which types a struct uses, so nothing stops this
CREATE TYPE doomed AS ENUM ('a', 'b');
CREATE TYPE doomed_too AS (x int, y text);
CREATE TEMP TABLE t AS SELECT struct('id', 1, 'd', 'a'::doomed, 'name', 'Marcus', 'dt', ROW(1, 'y')::doomed_too, 'n', 5::int8) AS s;
DROP TYPE doomed, doomed_too;

\set VERBOSITY terse
\set SHOW_CONTEXT never
-- OIDs differ from run to run
CREATE FUNCTION attempt(q text) RETURNS text LANGUAGE plpgsql AS $$
DECLARE r text; h text;
BEGIN
    EXECUTE q INTO r;
    RETURN r;
EXCEPTION WHEN OTHERS THEN
    GET STACKED DIAGNOSTICS h = PG_EXCEPTION_HINT;
    RETURN 'ERROR: ' || regexp_replace(SQLERRM, '\d+', '#') || coalesce(' HINT: ' || nullif(h, ''), '');
END $$;
SELECT attempt('SELECT s FROM t');
SELECT attempt($$SELECT s ->> 'd' FROM t$$);
SELECT attempt($$SELECT s -> 'dt' FROM t$$);
SELECT attempt($$SELECT get(s, 'd', NULL::text) FROM t$$);
SELECT attempt('SELECT s = s FROM t');
SELECT attempt('SELECT struct_hash(s) FROM t');
SELECT attempt('SELECT struct_send(s) FROM t');

-- the rest can still be read, listed and saved
SELECT get(s, 'id', NULL::int) AS id, s ->> 'name' AS name, get(s, 'n', NULL::int8) AS n, s ? 'd' AS has_d FROM t;
SELECT name, regexp_replace(type::text, '^\d+$', '#') AS type, value FROM t, fields(s);
UPDATE t SET s = s - 'd' - 'dt' || struct('d', 'a');
SELECT s FROM t;
