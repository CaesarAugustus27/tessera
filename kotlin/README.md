# tessera in Kotlin

Reads and writes `struct` through [Octavius](https://github.com/octavius-framework/octavius-postgresql), as a data
class or a map.

```kotlin
data class Guest(val name: String, val age: Int?)
data class Visit(val who: String, val visitedAt: LocalDate, val guests: List<Guest>)

registerStruct(session.typeManager)     // once, at startup, for the whole database

val visit = Visit("Marcus", LocalDate(2026, 12, 26), listOf(Guest("Livia", null)))
session.createNativeQuery("INSERT INTO event (id, body) VALUES (1, $1)")
    .executeUpdate(visit.withPgType("struct"))

session.createNativeQuery("SELECT body FROM event").fetchField<Visit>()
session.createNativeQuery("SELECT body FROM event").fetchField<Map<String, Any?>>()
```

On the server that struct is
`{who text: Marcus, visited_at date: 2026-12-26, guests struct[]: "{...}"}`.

## Reading

| Asked for as              | Gives                                                                 |
|---------------------------|-----------------------------------------------------------------------|
| a data class              | each property from the field of its name, nested ones included        |
| `Map<String, T>`          | every field, in order, converted to `T`                               |
| `Any`                     | `Map<String, Any?>`                                                   |
| `PgStruct`                | a container like `PgComposite`, which can be sent back as it is       |

Names, `@PgName`, defaults and nulls follow the driver's rules for composites: a property takes the field of its name in
`snake_case`, a missing field takes the declared default, a null one does not, and a field with no property is ignored.

## Writing

`withPgType("struct")` makes a struct of any data class or map with `String` keys, and
`withPgType("struct", isArray = true)` a `struct[]` of a list of them. Where a struct is already expected, as in an
attribute of a composite, nothing has to be named.

Each value goes out as the type the driver would send it as on its own:

| Value                                              | Field type                                             |
|----------------------------------------------------|--------------------------------------------------------|
| `Int`, `String`, `LocalDate`, ...                  | `integer`, `text`, `date`, ...                         |
| an enum or a class registered with the driver      | its PostgreSQL type                                    |
| a map, or a data class that is not registered      | a nested struct                                        |
| a list or an array                                 | an array of the above                                  |
| `x.withPgType("jsonb")`                            | the type named                                         |
| `null` in a data class                             | the type its property declares, `text` for `Any?`      |
| `null` in a map                                    | `text`, unless given a type with `withPgType`          |

An empty list is typed by its property too. In a map nothing says what it holds, so it needs `withPgType`.

A data class sent without `withPgType("struct")` is refused, as it is without this module.

## Tests

`gradlew test` runs against `jdbc:octavius://localhost:5441/play`, in a schema of its own, `kotlin_test`. Another
server is given with `-Dtessera.url`, `-Dtessera.user` and `-Dtessera.password`.
