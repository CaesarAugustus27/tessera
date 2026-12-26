-- large values: compressed, moved out of line, and out of line inside the source
CREATE TABLE big (id int, s struct);
CREATE TABLE source (id int, body text);
ALTER TABLE source ALTER body SET STORAGE EXTERNAL;
INSERT INTO source SELECT i, string_agg(md5(i::text || j), '') FROM generate_series(1, 5) i, generate_series(1, 1000) j GROUP BY i;
INSERT INTO big SELECT id, struct('id', id, 'body', body, 'after', id * 2::int8) FROM source;
SELECT count(*), bool_and(get(s, 'body', NULL::text) = body AND get(s, 'after', NULL::int8) = big.id * 2) AS intact
FROM big JOIN source USING (id);
TRUNCATE source;
SELECT sum(length(s ->> 'body')) FROM big;

-- values PL/pgSQL keeps expanded
CREATE FUNCTION collect() RETURNS struct LANGUAGE plpgsql AS $$
DECLARE a int[] := '{}'; p person;
BEGIN
    FOR i IN 1..5 LOOP a := a || i; END LOOP;
    p.id := 1; p.name := 'x';
    RETURN struct('a', a, 'p', p);
END $$;
SELECT collect();

-- binary form there and back
CREATE TABLE copied (LIKE big);
\getenv abs_builddir PG_ABS_BUILDDIR
\set file :abs_builddir '/results/big.bin'
COPY big TO :'file' (FORMAT binary);
COPY copied FROM :'file' (FORMAT binary);
SELECT count(*) FROM big JOIN copied USING (id, s);
SELECT struct_send(struct('id', 5, 'x', NULL::text));

-- parallel workers
CREATE TABLE many AS SELECT struct('n', i, 'mood', (enum_range(NULL::mood))[1 + i % 3]) AS s FROM generate_series(1, 20000) i;
ANALYZE many;
SET parallel_setup_cost = 0; SET parallel_tuple_cost = 0; SET min_parallel_table_scan_size = 0;
SET debug_parallel_query = regress;
SELECT s ->> 'mood' AS mood, sum(get(s, 'n', 0)) FROM many GROUP BY 1 ORDER BY 1;
SELECT count(DISTINCT s) FROM many;

-- as many fields as a row can have columns, and one more
SELECT count(*) FROM fields((SELECT ('{' || string_agg(format('f%s int: %s', i, i), ', ') || '}')::struct FROM generate_series(1, 1664) i));
SELECT ('{' || string_agg(format('f%s int: %s', i, i), ', ') || '}')::struct FROM generate_series(1, 1665) i;
