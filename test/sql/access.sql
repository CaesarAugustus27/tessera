CREATE TEMP TABLE t (s struct);
INSERT INTO t VALUES (struct('id', 5, 'name', 'Marcus', 'mood', 'ok'::mood, 'home', ROW('Via Appia', 1)::address,
                             'tags', ARRAY['a', 'b'], 'in', struct('city', 'Rzym'), 'none', NULL::date));

SELECT get(s, 'id', NULL::int) + 1 AS id, pg_typeof(get(s, 'mood', NULL::mood)) AS mood,
       (get(s, 'home', NULL::address)).zip, (get(s, 'tags', NULL::text[]))[2] AS tag FROM t;

-- the fallback is for a missing field, not for a null one
SELECT get(s, 'retries', 3) AS missing, get(s, 'none', date '2000-01-01') AS "null", get(s, 'retries', NULL::int) FROM t;

SELECT s ->> 'id' AS id, s ->> 'home' AS home, s ->> 'none' AS none, s ->> 'nope' AS nope FROM t;
SELECT s -> 'in' ->> 'city' AS city, s -> 'home' ->> 'street' AS street, s -> 'nope' AS nope FROM t;
SELECT s -> 'id' FROM t;
SELECT s ? 'id' AS id, s ? 'none' AS none, s ? 'nope' AS nope FROM t;
SELECT typeof(s, 'id') AS id, typeof(s, 'home') AS home, typeof(s, 'none') AS none, typeof(s, 'nope') AS nope FROM t;
SELECT f.* FROM t, fields(s) f;

-- a field in an index and in a check
CREATE TEMP TABLE events (body struct CHECK (typeof(body, 'id') = 'int'::regtype));
INSERT INTO events SELECT struct('id', i, 'note', 'event ' || i) FROM generate_series(1, 2000) i;
CREATE INDEX events_id ON events (get(body, 'id', NULL::int));
ANALYZE events;
EXPLAIN (COSTS OFF) SELECT * FROM events WHERE get(body, 'id', NULL::int) = 1234;
SELECT * FROM events WHERE get(body, 'id', NULL::int) = 1234;
INSERT INTO events VALUES (struct('id', 'five'));
