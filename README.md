# tessera

> [!WARNING]
> **This is a toy.** It works and its tests pass, but do not keep data in it that
> you would miss. PostgreSQL does not see the types inside a struct, so dropping one
> makes `pg_dump` of the whole database fail. The format on disk can change, and
> there will be no upgrade path.

`struct` for PostgreSQL: a row you can store without declaring its type first.
It carries its own field names and types, so it is as free in shape as `jsonb`,
and the values inside are real PostgreSQL values.

```sql
CREATE EXTENSION tessera;

CREATE TYPE mood AS ENUM ('sad', 'ok', 'happy');
CREATE TABLE event (id int, body struct);

INSERT INTO event VALUES
    (1, struct('who', 'Marcus', 'mood', 'ok'::mood, 'at', date '2026-12-26')),
    (2, struct('amount', 12.50, 'span', int4range(1, 5)));

SELECT body FROM event;
-- {who text: Marcus, mood mood: ok, at date: 2026-12-26}
-- {amount numeric: 12.50, span int4range: "[1,5)"}

SELECT get(body, 'at', NULL::date) + 7 FROM event WHERE body ? 'at';
-- 2027-01-02
```

A tessera is one tile of a mosaic, and also the Roman token that said on itself
what it was good for.

## Making a struct

| Call                          | Gives                                                  |
|-------------------------------|--------------------------------------------------------|
| `struct('a', 1, 'b', 'x')`    | fields from pairs of a name and a value                |
| `struct(t)`                   | fields from the columns of a row, such as a table's    |
| `struct()`                    | no fields                                              |
| `'{a int: 1, b text: x}'`     | the text form, as a literal of type `struct`           |

A value can be of any type a column can have: enums, ranges, arrays, domains,
composite types, another struct, `struct[]`. An anonymous `ROW(...)` inside
becomes a struct with fields `f1`, `f2` and so on.

Names are kept as written, are unique within a struct, and have at most 63 bytes.
Fields keep their order.

## Reading it

| Expression                         | Gives                                                               |
|------------------------------------|---------------------------------------------------------------------|
| `get(s, 'id', NULL::int)`          | the value, as the type of the third argument                        |
| `get(s, 'retries', 3)`             | the same, and `3` if there is no such field                         |
| `s ->> 'id'`                       | the value as text                                                   |
| `s -> 'home' ->> 'city'`           | a way into a nested struct or composite value                       |
| `s ? 'id'`                         | whether the field exists                                            |
| `typeof(s, 'id')`                  | its type, a `regtype`                                               |
| `fields(s)`                        | a table of `name`, `type`, `value`                                  |
| `to_record(s) AS r(id int, ...)`   | a row with the listed columns, used in `FROM`                       |
| `to_row(s, NULL::person)`          | a row of a named type; a row instead of `NULL` fills missing fields |

PostgreSQL has to know the type of an expression before it runs it, and a struct
tells its types only when it is read. This is why `get()` takes the type as an
argument.

`get()`, `to_record()` and `to_row()` convert what PostgreSQL would convert
implicitly (`int` to `bigint`) and refuse the rest: `field "id" is integer, not text`.
They also refuse conversions that depend on session settings, such as `date` to
`timestamptz`. In return they are immutable, so a field can be indexed:

```sql
CREATE INDEX ON event (get(body, 'at', NULL::date));
ALTER TABLE event ADD CHECK (NOT body ? 'at' OR typeof(body, 'at') = 'date'::regtype);
```

## Changing it

`s || struct('b', 2)` replaces field `b`, or adds it at the end. `s - 'b'` removes it.

## Comparing

Structs compare like rows: field by field, by name, then type, then value. The
same fields in another order make a different struct, and so does `int` 1 against
`bigint` 1. Values of a type without an ordering, such as `point` or `json`,
compare by their bytes, also inside a row or an array, so `=`, `ORDER BY`,
`DISTINCT`, unique indexes, hash joins and hash partitioning work whatever is
inside.

## On the wire

In the binary protocol a struct is an `int32` number of fields, and then for each
field its name (null-terminated), type OID, length (-1 for null) and the value in
its type's own binary format. A client can build an object from it without asking
the server what is inside.

`kotlin/` does that for the Octavius driver: a data class or a map goes into a
struct and comes back.

## Limits

- **PostgreSQL does not see the types inside.** `DROP TYPE mood` succeeds while
  structs still hold moods. Such a struct can no longer be printed, compared or
  dumped, `ANALYZE` fails on its table, and the error names the field. Its other
  fields can still be read, `fields(s)` lists it, and `s - 'mood'` repairs it.
- **The same goes for `ALTER TYPE ... ALTER ATTRIBUTE ... TYPE`** on a composite
  type held in a struct. Before 18.7, reading the old value afterwards crashes the
  backend. From 18.7 on it is an error, provided the extension was built against
  that version.
- **Every value repeats its field names**, like `jsonb`.
- **Reading one field reads the whole struct**, which matters once it is large
  enough to be stored out of line.
- There is no containment operator and no GIN index.

## Building

`make && make install && make installcheck`, or `build.cmd` and `test.cmd` with
MSVC. `build.cmd` says how to point a server at `build\` without installing.
Written for PostgreSQL 18.
