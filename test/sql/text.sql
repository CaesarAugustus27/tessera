-- what is written is what can be read back
CREATE TEMP TABLE samples (id int GENERATED ALWAYS AS IDENTITY, s struct);
INSERT INTO samples (s) VALUES
    (struct()),
    (struct('id', 5, 'big', 5::int8, 'small', 5::int2, 'ok', true, 'x', 1.5::float8)),
    (struct('empty', '', 'null', 'null', 'none', NULL::text, 'quote', 'a "b" \ c', 'braces', '{a, b}')),
    (struct('mood', 'ok'::mood, 'home', ROW('Via Appia', 1)::address, 'n', 5::positive)),
    (struct('tags', ARRAY['a', 'b c'], 'span', int4range(1, 5), 'moods', '{ok,sad}'::mood[])),
    (struct('c', 'abc'::char(5), 'b', B'101', 'q', 'x'::"char", 'v', 'abc'::varchar(5))),
    (struct('in', struct('deeper', struct('city', 'Rzym')), 'list', ARRAY[struct('a', 1), struct('b', 'x y')])),
    (struct('odd', ROW(1)::"Odd: type", 'two words', 1, 'userName', 2, 'a"b', 3, 'łódź', 4)),
    (struct('t', '2026-12-26 12:30:00'::timestamp, 'time', '12:30'::time));
SELECT s FROM samples ORDER BY id;
SELECT id FROM samples WHERE s::text::struct IS DISTINCT FROM s;

-- the same from a session that sees no schema but pg_catalog, like pg_dump's
CREATE FUNCTION as_dumped(s struct) RETURNS text LANGUAGE plpgsql SET search_path = '' AS
    $$ BEGIN RETURN s::text; END $$;
SELECT as_dumped(s) FROM samples WHERE id IN (4, 7, 8) ORDER BY id;
SELECT id FROM samples WHERE as_dumped(s)::struct <> s;

-- spacing and quoting are free
SELECT ' { a int:5 ,"b c"   text :  x , "d" text:"null",e text:NULL } '::struct;
SELECT '{n numeric(10,2): 1.239, t timestamp with time zone: null}'::struct;

-- what cannot be read
SELECT ''::struct;
SELECT '{'::struct;
SELECT '{a: 5}'::struct;
SELECT '{a int}'::struct;
SELECT '{a int: }'::struct;
SELECT '{a int: 5'::struct;
SELECT '{a int: 5 6}'::struct;
SELECT '{a int: 5,}'::struct;
SELECT '{a int: 5} x'::struct;
SELECT '{a text: "x}'::struct;
SELECT '{"" text: x}'::struct;
SELECT '{a int: five}'::struct;
SELECT '{a nosuchtype: 5}'::struct;
SELECT '{a int: 5, a text: x}'::struct;
SELECT '{a record: 5}'::struct;
SELECT '{a positive: -1}'::struct;
SELECT '{a required: null}'::struct;

-- and the same without raising an error
SELECT v, pg_input_is_valid(v, 'struct') FROM (VALUES
    ('{a int: 5}'), ('{a int: five}'), ('{a nosuchtype: 5}'), ('{a positive: -1}'),
    ('{a record: 5}'), ('{a: 5}'), ('{b struct: {a int: x}}'), ('{'), ('{a int: 5} x')) v(v);
