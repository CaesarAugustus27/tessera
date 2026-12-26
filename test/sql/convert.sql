-- rows to structs
SELECT struct(p) FROM person p ORDER BY id;
SELECT struct(r) FROM (SELECT 1 AS a, ROW(2, 'x') AS b, 'z' AS c) r;
SELECT struct('r', ROW(1, 'x'));
SELECT struct(NULL::person);
SELECT struct(r) FROM (SELECT 1, 2) r;

-- and back
SELECT (to_row(struct(p), NULL::person)).* FROM person p ORDER BY id;
SELECT bool_and(to_row(struct(p), NULL::person) IS NOT DISTINCT FROM p) FROM person p;
SELECT to_row(struct('id', 9, 'unused', 'x'), p) FROM person p WHERE id = 1;
SELECT to_row(struct('home', struct('zip', 7)), NULL::person);
SELECT * FROM to_record(struct('id', 5, 'n', 1.239, 'v', 'abc'::text)) AS r(id bigint, n numeric(10,2), missing text);
SELECT * FROM to_record(struct('v', 'abcdef'::text)) AS r(v varchar(3));
SELECT to_record(struct('a', 1));
SELECT to_row(struct('a', 1), 5);

-- implicit conversions only
SELECT get(struct('a', 5), 'a', NULL::numeric) AS widened, get(struct('a', 'x'::varchar), 'a', NULL::text) AS relabeled,
       get(struct('a', 5::positive), 'a', NULL::int) AS from_domain, get(struct('a', 5), 'a', NULL::positive) AS to_domain;
SELECT get(struct('a', 5), 'a', NULL::text);
SELECT get(struct('a', 5.5), 'a', NULL::int);
SELECT get(struct('a', -5), 'a', NULL::positive);
SELECT get(struct('a', NULL::text), 'a', NULL::required);
-- this one would depend on TimeZone
SELECT get(struct('d', date '2026-12-26'), 'd', NULL::timestamptz);

-- constructor errors
SELECT struct('a', 1, 'b');
SELECT struct(1, 2);
SELECT struct(NULL::text, 2);
SELECT struct('', 2);
SELECT struct('a', 1, 'a', 2);
SELECT struct(repeat('x', 64), 1);
SELECT struct(VARIADIC ARRAY['a', 'b', 'c', 'd']);
-- an array of rows is not a row, even with one row in it
SELECT struct(VARIADIC array_agg(p)) FROM person p WHERE id = 1;
SELECT struct(VARIADIC array_agg(p)) FROM person p WHERE id <= 2;
