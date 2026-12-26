SELECT struct('a', 1) = struct('a', 1) AS same, struct('a', 1) = struct('a', 2) AS value, struct('a', 1) = struct('b', 1) AS name,
       struct('a', 1) = struct('a', 1::int8) AS type, struct('a', 1, 'b', 2) = struct('b', 2, 'a', 1) AS "order",
       struct('a', 1) = struct('a', 1, 'b', 2) AS longer;
SELECT struct('a', 1.0) = struct('a', 1.00) AS by_value, struct('a', NULL::int) = struct('a', NULL::int) AS nulls;
SELECT s FROM (VALUES (struct('b', 1)), (struct('a', 2)), (struct('a', NULL::int)), (struct('a', 1, 'b', 1)), (struct('a', 1)),
                      (struct()), (struct('ab', 1))) v(s) ORDER BY s;

-- btree, hash and duplicates
CREATE TEMP TABLE t AS SELECT struct('n', i % 100, 'in', struct('m', i % 10)) AS s FROM generate_series(1, 1000) i;
SELECT count(DISTINCT s) FROM t;
SET enable_sort = off;
SELECT count(*) FROM (SELECT s FROM t GROUP BY s) x;
RESET enable_sort;
SELECT bool_and((struct_hash_extended(s, 0) & 4294967295) = (struct_hash(s)::int8 & 4294967295)) AS hashes_agree FROM t;
\set VERBOSITY terse
CREATE UNIQUE INDEX ON t (s);
\set VERBOSITY default
CREATE TEMP TABLE u (s struct PRIMARY KEY);
INSERT INTO u VALUES (struct('a', 1.0));
INSERT INTO u VALUES (struct('a', 1.00));
INSERT INTO u VALUES (struct('a', 1.00)) ON CONFLICT DO NOTHING;
CREATE TEMP TABLE p (s struct) PARTITION BY HASH (s);
CREATE TEMP TABLE p0 PARTITION OF p FOR VALUES WITH (MODULUS 2, REMAINDER 0);
CREATE TEMP TABLE p1 PARTITION OF p FOR VALUES WITH (MODULUS 2, REMAINDER 1);
INSERT INTO p SELECT DISTINCT s FROM t;
SELECT count(*), count(DISTINCT tableoid) FROM p;

-- types without an ordering compare by their bytes, so that every struct can be sorted, grouped and hashed
SELECT struct('p', point(1, 2)) = struct('p', point(1, 2)) AS same, struct('p', point(1, 2)) = struct('p', point(1, 3)) AS other,
       struct('j', '{"a":1}'::json) = struct('j', '{"a": 1}'::json) AS spaced_json;
-- and one with an ordering but no hash functions is still hashed
CREATE TEMP TABLE loose AS
    SELECT struct('p', point(i % 5, 0), 'b', (i % 3)::bit(4), 'j', format('[%s]', i % 2)::json) AS s FROM generate_series(1, 300) i;
SELECT count(DISTINCT s) FROM loose;
SET enable_sort = off;
SELECT count(*) FROM (SELECT s FROM loose GROUP BY s) x;
RESET enable_sort;
SELECT count(*) FROM (SELECT s, struct_hash(s) AS h FROM loose GROUP BY s HAVING count(DISTINCT struct_hash(s)) > 1) x;
SELECT bool_and((struct_hash_extended(s, 0) & 4294967295) = (struct_hash(s)::int8 & 4294967295)) AS hashes_agree FROM loose;

-- a row or an array around such a type compares by its fields or elements, not by how it happens to be stored
CREATE TABLE note (id int, body json);
CREATE DOMAIN memo AS note;
CREATE DOMAIN papers AS json[];
INSERT INTO note VALUES (1, json_build_object('text', repeat('x', 5000)));
CREATE TEMP TABLE stored AS
    SELECT struct('n', note) AS one, struct('n', ARRAY[note]) AS list, struct('n', note::memo) AS memo FROM note
    UNION ALL
    SELECT struct('n', r), struct('n', ARRAY[r]), struct('n', r::memo) FROM (SELECT ROW(id, body::text::json)::note AS r FROM note) x;
SELECT count(DISTINCT pg_column_size(get(one, 'n', NULL::note))) AS sizes, count(DISTINCT one) AS one, count(DISTINCT list) AS list,
       count(DISTINCT memo) AS memo FROM stored;
SELECT count(DISTINCT struct_hash(one)) AS one, count(DISTINCT struct_hash(list)) AS list, count(DISTINCT struct_hash(memo)) AS memo,
       bool_and((struct_hash_extended(list, 0) & 4294967295) = (struct_hash(list)::int8 & 4294967295)) AS hashes_agree FROM stored;

SELECT array_agg(i ORDER BY struct('n', ROW(i, '1')::note)) AS rows, array_agg(i ORDER BY struct('n', ARRAY[ROW(i, '1')::note])) AS lists
    FROM unnest(ARRAY[257, 2, NULL, 256, 1]) i;

CREATE TEMP TABLE slices AS
    SELECT struct('a', ARRAY['1', '2']::json[]) AS whole, struct('a', (ARRAY['1', '2', NULL]::json[])[1:2]) AS slice,
           struct('a', ARRAY['1', '2']::papers) AS whole_domain, struct('a', (ARRAY['1', '2', NULL]::json[])[1:2]::papers) AS slice_domain;
SELECT whole = slice AS same, struct_hash(whole) = struct_hash(slice) AS same_hash,
       whole_domain = slice_domain AS same_domain, struct_hash(whole_domain) = struct_hash(slice_domain) AS same_domain_hash FROM slices;
SELECT v, struct('a', v::json[]) = struct('a', '{1,2}'::json[]) AS same
    FROM unnest(ARRAY['{{1,2}}', '{1,NULL}', '{1,2,3}', '[2:3]={1,2}', '{1,3}', '{}', '{1,2}', '{1}', '{{1},{2}}']) v
    ORDER BY struct('a', v::json[]);
SELECT struct('a', '{1,NULL}'::json[]) = struct('a', '{1,NULL}'::json[]) AS nulls;

-- ANALYZE sorts a sample, of whatever the struct sits in
CREATE TYPE pouch AS (id int, content struct);
CREATE TEMP TABLE around AS SELECT s, ARRAY[s] AS list, ROW(1, s)::pouch AS pouch FROM loose;
ANALYZE around;
SELECT attname, n_distinct FROM pg_stats WHERE tablename = 'around' ORDER BY attname;
