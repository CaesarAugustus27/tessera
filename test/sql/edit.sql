SELECT struct('a', 1, 'b', 2) || struct('c', 3, 'a', 'one') AS merged;
SELECT struct('a', 1) || struct() AS right_empty, struct() || struct('a', 1) AS left_empty;
SELECT struct('a', 1, 'b', 'x', 'c', 2.5) - 'b' AS middle, struct('a', 1) - 'a' AS last, struct('a', 1) - 'z' AS none;
SELECT struct('a', 1) || NULL AS n;

-- every alignment, moved around: a value must come back whatever precedes it
WITH parts AS (
    SELECT * FROM (VALUES
        (1, struct('c', 'x'::"char")), (2, struct('s', 2::int2)), (3, struct('i', 3)), (4, struct('d', 4::int8)),
        (5, struct('t', 'text')), (6, struct('long', repeat('x', 200))), (7, struct('u', '11111111-2222-3333-4444-555555555555'::uuid)),
        (8, struct('n', NULL::int8)), (9, struct('b', true)), (10, struct('p', point(1, 2)))) v(id, s)
), pairs AS (
    SELECT x.s AS a, y.s AS b, z.s AS c FROM parts x, parts y, parts z WHERE x.id <> y.id AND y.id <> z.id AND x.id <> z.id
)
SELECT count(*), bool_and((a || b || c)::text = format('{%s, %s, %s}', trim(both '{}' from a::text), trim(both '{}' from b::text), trim(both '{}' from c::text))) AS intact,
       bool_and(((a || b || c) - (SELECT name FROM fields(b)))::text = (a || c)::text) AS removed,
       bool_and(pg_column_size((a || b || c) - (SELECT name FROM fields(b))) = pg_column_size(a || c)) AS same_size
FROM pairs;

-- an update of one field
CREATE TEMP TABLE t AS SELECT struct('id', 1, 'visits', 10) AS s;
UPDATE t SET s = s || struct('visits', get(s, 'visits', 0) + 1);
SELECT s FROM t;
