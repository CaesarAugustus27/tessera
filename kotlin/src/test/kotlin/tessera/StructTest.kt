package tessera

import io.github.octaviusframework.annotation.PgName
import io.github.octaviusframework.driver.codec.TypeCodec
import io.github.octaviusframework.driver.converter.parameter.mapper.ParameterConverter
import io.github.octaviusframework.driver.converter.parameter.mapper.SerializationContext
import io.github.octaviusframework.driver.exception.MappingException
import io.github.octaviusframework.driver.exception.MappingExceptionReason
import io.github.octaviusframework.driver.exception.TypeException
import io.github.octaviusframework.driver.io.PgByteWriter
import io.github.octaviusframework.driver.jdbc.getOctaviusSession
import io.github.octaviusframework.driver.properties.OctaviusProperties
import io.github.octaviusframework.driver.session.OctaviusSession
import io.github.octaviusframework.driver.type.withPgType
import kotlinx.datetime.LocalDate
import kotlinx.serialization.json.JsonArray
import org.junit.jupiter.api.AfterAll
import org.junit.jupiter.api.BeforeAll
import org.junit.jupiter.api.BeforeEach
import org.junit.jupiter.api.TestInstance
import java.math.BigDecimal
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertIs
import kotlin.test.assertNull

enum class Mood { Sad, Ok, Happy }

data class Address(val street: String, val zip: Int)

data class Guest(val name: String, val age: Int?)

data class Visit(
    val who: String,
    val mood: Mood,
    val visitedAt: LocalDate,
    @PgName("denarii") val amount: BigDecimal,
    val home: Address?,
    val companion: Guest?,
    val tags: List<String>,
    val guests: List<Guest>,
    val note: String? = null,
    val rating: Long? = null
)

data class Small(val a: Int, val b: String = "default")

data class Holder(val id: Int, val body: Small)

data class Coin(val name: String)

object CoinConverter : ParameterConverter<Coin> {
    override val supportedClass = Coin::class
    override fun convert(source: Coin, expectedOid: Int, context: SerializationContext): Any =
        context.types.containers.createComposite("coin").also { it["label"] = source.name }
}

object Dye

object DyeCodec : TypeCodec<Dye> {
    override val pgTypeName = "dye"
    override val kotlinClass = Dye::class
    override fun fromBinary(data: ByteArray, offset: Int, length: Int) = Dye
    override fun toBinary(value: Dye, writer: PgByteWriter) = error("read only")
}

data class Parcel(val id: Int, val content: Small)

data class Vague(val what: Any?)

enum class Unregistered { One }

data class WithUnregistered(val e: Unregistered?)

@TestInstance(TestInstance.Lifecycle.PER_CLASS)
class StructTest {

    private lateinit var session: OctaviusSession

    private val visit = Visit(
        who = "Marcus", mood = Mood.Ok, visitedAt = LocalDate(2026, 12, 26), amount = BigDecimal("12.50"),
        home = Address("Via Appia", 1), companion = Guest("Livia", null), tags = listOf("a", "b c"),
        guests = listOf(Guest("Gaius", 40), Guest("Titus", null))
    )

    @BeforeAll
    fun prepare() {
        session = getOctaviusSession(
            System.getProperty("tessera.url", "jdbc:octavius://localhost:5441/play"),
            OctaviusProperties().apply {
                user = System.getProperty("tessera.user", "postgres")
                System.getProperty("tessera.password")?.let { password = it }
            }
        )
        session.createNativeQuery(
            """
            CREATE EXTENSION IF NOT EXISTS tessera;
            DROP SCHEMA IF EXISTS kotlin_test CASCADE;
            CREATE SCHEMA kotlin_test;
            SET search_path = kotlin_test, public;
            CREATE TYPE mood AS ENUM ('SAD', 'OK', 'HAPPY');
            CREATE TYPE address AS (street text, zip int);
            CREATE TYPE coin AS (label text);
            CREATE TYPE dye AS (name text);
            CREATE DOMAIN small_body AS struct CHECK (VALUE ? 'a');
            CREATE TYPE parcel AS (id int, content struct);
            CREATE TABLE event (id int, body struct);
            """
        ).execute()
        session.reloadTypes()
        // Ahead of the struct's converter, which is therefore asked first.
        session.typeManager.registerParameterConverter(CoinConverter)
        registerStruct(session.typeManager)
        session.typeManager.registerEnum<Mood>()
        session.typeManager.registerAutoComposite<Address>()
        session.typeManager.registerAutoComposite<Parcel>()
    }

    @BeforeEach
    fun empty() {
        session.createNativeQuery("TRUNCATE event").execute()
    }

    @AfterAll
    fun close() = session.close()

    private inline fun <reified T> field(sql: String, vararg params: Any?): T =
        session.createNativeQuery(sql).fetchField<T>(*params)

    /** What the server says the fields of [body] are. */
    private fun typesOf(body: Any): Map<String, String> =
        session.createNativeQuery("SELECT name, type::text FROM fields($1)").fetchRows(body)
            .associate { it.get<String>("name") to it.get<String>("type") }

    // ---------------------------------------------------- Data classes ---------------------------------------------------

    @Test
    fun `a data class comes back from a column as it went in`() {
        session.createNativeQuery("INSERT INTO event VALUES (1, $1)").executeUpdate(visit.withPgType("struct"))

        assertEquals(visit, field<Visit>("SELECT body FROM event"))
    }

    @Test
    fun `each property goes out as its own PostgreSQL type`() {
        assertEquals(
            mapOf(
                "who" to "text", "mood" to "mood", "visited_at" to "date", "denarii" to "numeric",
                "home" to "address", "companion" to "struct", "tags" to "text[]", "guests" to "struct[]",
                "note" to "text", "rating" to "bigint"
            ),
            typesOf(visit.withPgType("struct"))
        )
    }

    @Test
    fun `nulls and empty lists keep the type their property declares`() {
        val bare = visit.copy(home = null, companion = null, tags = emptyList(), guests = emptyList())

        val types = typesOf(bare.withPgType("struct"))
        assertEquals(listOf("address", "struct", "text[]", "struct[]"),
            listOf("home", "companion", "tags", "guests").map(types::get))
        assertEquals(bare, field<Visit>("SELECT $1", bare.withPgType("struct")))
    }

    @Test
    fun `arrays go out by the class of their elements, null and empty ones included`() {
        data class Arrays(
            val ints: IntArray, val none: IntArray?, val texts: Array<String>, val grid: List<List<Long>>?,
            val blobs: List<ByteArray> = emptyList(), val json: JsonArray? = null
        )

        assertEquals(
            mapOf("ints" to "integer[]", "none" to "integer[]", "texts" to "text[]", "grid" to "bigint[]",
                "blobs" to "bytea[]", "json" to "jsonb"),
            typesOf(Arrays(intArrayOf(), null, arrayOf(), null).withPgType("struct"))
        )
        val read = field<Arrays>("SELECT $1", Arrays(intArrayOf(1, 2), null, arrayOf("x"), listOf(listOf(1L), listOf(2L))).withPgType("struct"))
        assertContentEquals(intArrayOf(1, 2), read.ints)
        assertContentEquals(arrayOf("x"), read.texts)
        assertEquals(listOf(listOf(1L), listOf(2L)), read.grid)
    }

    @Test
    fun `a struct made in SQL reads into a class by name`() {
        assertEquals(Small(1, "x"), field<Small>("SELECT struct('ignored', now(), 'b', 'x', 'a', 1)"))
    }

    @Test
    fun `a missing field takes the default and a null one does not`() {
        assertEquals(Small(1, "default"), field<Small>("SELECT struct('a', 1)"))

        val e = assertFailsWith<MappingException> { field<Small>("SELECT struct('a', 1, 'b', NULL)") }
        assertEquals(MappingExceptionReason.REQUIRED_ATTRIBUTE_MISSING, e.reason)
    }

    @Test
    fun `a composite inside a struct reads into an unregistered class too`() {
        data class Place(val street: String, val zip: Int)
        data class Trip(val home: Place)

        assertEquals(Trip(Place("Via Appia", 1)), field<Trip>("SELECT struct('home', ROW('Via Appia', 1)::address)"))
    }

    // -------------------------------------------------------- Maps -------------------------------------------------------

    @Test
    fun `a map comes back with its values, types and order`() {
        val map = mapOf(
            "z" to 1, "empty" to "", "a" to 2L, "mood" to Mood.Happy, "at" to LocalDate(2026, 12, 26), "none" to null,
            "home" to Address("Via Appia", 1), "in" to mapOf("city" to "Rzym", "deep" to mapOf("x" to true)),
            "list" to listOf(mapOf("n" to 1), mapOf("n" to 2)), "ints" to listOf(1, 2, 3)
        )
        session.createNativeQuery("INSERT INTO event VALUES (1, $1)").executeUpdate(map.withPgType("struct"))

        val read = field<Map<String, Any?>>("SELECT body FROM event")
        assertEquals(map.keys.toList(), read.keys.toList())
        assertEquals(map, read)
        assertEquals("integer", typesOf(map.withPgType("struct"))["z"])
        assertEquals("bigint", typesOf(map.withPgType("struct"))["a"])
        assertEquals("struct[]", typesOf(map.withPgType("struct"))["list"])
    }

    @Test
    fun `a map reads into the value type asked for`() {
        assertEquals(mapOf("a" to 1, "b" to 2), field<Map<String, Int>>("SELECT struct('a', 1, 'b', 2)"))
        assertFailsWith<MappingException> { field<Map<String, Int>>("SELECT struct('a', 'x')") }
        assertFailsWith<MappingException> { field<Map<Int, Any?>>("SELECT struct('a', 1)") }
    }

    @Test
    fun `a value can name its type, a null included`() {
        val map = mapOf(
            "short" to "x".withPgType("varchar"), "none" to null.withPgType("date"), "plain" to null,
            "moods" to emptyList<Mood>().withPgType("mood", isArray = true)
        )

        assertEquals(
            mapOf("short" to "character varying", "none" to "date", "plain" to "text", "moods" to "mood[]"),
            typesOf(map.withPgType("struct"))
        )
    }

    @Test
    fun `what a class writes a map reads, and the other way round`() {
        assertEquals(mapOf("a" to 1, "b" to "x"), field<Map<String, Any?>>("SELECT $1", Small(1, "x").withPgType("struct")))
        assertEquals(Small(1, "x"), field<Small>("SELECT $1", mapOf("b" to "x", "a" to 1).withPgType("struct")))
    }

    @Test
    fun `an empty map is a struct without fields`() {
        assertEquals("{}", field<String>("SELECT ($1::struct)::text", emptyMap<String, Any?>().withPgType("struct")))
        assertEquals(emptyMap(), field<Map<String, Any?>>("SELECT struct()"))
    }

    // ------------------------------------------------ Where a struct can stand -------------------------------------------

    @Test
    fun `a list of classes goes out as an array of structs`() {
        val list = listOf(Small(1, "x"), Small(2, "y"))

        assertEquals("struct[]", field<String>("SELECT pg_typeof($1)::text", list.withPgType("struct", isArray = true)))
        assertEquals(list, field<List<Small>>("SELECT $1", list.withPgType("struct", isArray = true)))
    }

    @Test
    fun `a struct column is a property like any other`() {
        session.createNativeQuery("INSERT INTO event VALUES (7, $1)").executeUpdate(Small(1, "x").withPgType("struct"))

        assertEquals(Holder(7, Small(1, "x")), session.createNativeQuery("SELECT * FROM event").fetchObjectStrict<Holder>())
        assertEquals(
            mapOf("id" to 7, "body" to mapOf("a" to 1, "b" to "x")),
            session.createNativeQuery("SELECT * FROM event").fetchObjectStrict<Map<String, Any?>>()
        )
    }

    @Test
    fun `a domain over struct and a struct in a composite work the same`() {
        assertEquals(Small(1, "x"), field<Small>("SELECT $1", Small(1, "x").withPgType("small_body")))

        // The attribute is a struct, so a registered class around it names nothing.
        val parcel = Parcel(3, Small(1, "x"))
        assertEquals("(3,\"{a integer: 1, b text: x}\")", field<String>("SELECT ($1::parcel)::text", parcel))
        assertEquals(parcel, field<Parcel>("SELECT $1", parcel))
    }

    @Test
    fun `a struct read raw can be sent back untouched`() {
        val raw = field<PgStruct>("SELECT struct('a', 1, 'p', ROW('x', 2)::address, 'in', struct('b', NULL::date))")

        assertEquals(listOf("a", "p", "in"), raw.fields.map { it.name })
        assertIs<PgStruct>(raw["in"]?.value)
        assertNull(raw["nope"])
        assertEquals(
            "{a integer: 1, p address: \"(x,2)\", in struct: {b date: null}}",
            field<String>("SELECT ($1::struct)::text", raw)
        )
    }

    @Test
    fun `a type created after the registration works once the types are reloaded`() {
        session.createNativeQuery("CREATE TYPE colour AS (name text, code int)").execute()
        session.reloadTypes()

        assertEquals(
            mapOf("c" to mapOf("name" to "red", "code" to 1)),
            field<Map<String, Any?>>("SELECT struct('c', ROW('red', 1)::colour)")
        )
    }

    @Test
    fun `a class with a converter of its own goes out as that converter says`() {
        assertEquals(mapOf("c" to "coin"), typesOf(mapOf("c" to Coin("denarius")).withPgType("struct")))
    }

    @Test
    fun `a struct knows its own type, off the search path too`() {
        val raw = field<PgStruct>("SELECT struct('a', 1)")
        assertEquals(session.typeManager.resolveOid("struct"), raw.containerOid)

        session.createNativeQuery("SET search_path = kotlin_test").execute()
        try {
            assertEquals("public.struct", field<String>("SELECT pg_typeof($1)::text", raw))
            assertEquals("public.struct[]", field<String>("SELECT pg_typeof($1)::text", listOf(raw)))

            assertFailsWith<TypeException> { registerStruct(session.typeManager) }
            registerStruct(session.typeManager, schema = "public")
            assertEquals(Small(1, "x"), field<Small>("SELECT $1", Small(1, "x").withPgType("struct", schema = "public")))
        } finally {
            session.createNativeQuery("SET search_path = kotlin_test, public").execute()
        }
    }

    @Test
    fun `the fields are read to the end with the codecs the query started with, as a column is`() {
        val sql = "SELECT ROW('red')::dye AS plain, struct('c', ROW('red')::dye) AS body FROM generate_series(1, 4)"
        val columns = mutableListOf<Any>()
        val fields = mutableListOf<Any>()

        session.createNativeQuery(sql).forEachRow(fetchSize = 1) { row ->
            columns += row.get<Any>("plain")
            fields += row.get<Map<String, Any?>>("body")["c"]!!
            if (fields.size == 2) session.typeManager.registerCodec(DyeCodec)
        }

        assertEquals(List<Any>(4) { mapOf("name" to "red") }, columns)
        assertEquals(columns, fields)
        assertEquals(mapOf("c" to Dye), session.createNativeQuery(sql).fetchRows().first().get<Map<String, Any?>>("body"))
    }

    // ------------------------------------------------------- Refusals ----------------------------------------------------

    @Test
    fun `a class nobody called a struct is refused as before`() {
        val e = assertFailsWith<MappingException> { field<Any?>("SELECT $1", Small(1)) }
        assertEquals(MappingExceptionReason.NO_CONVERTER_FOUND, e.reason)
    }

    @Test
    fun `a failure names the field it is in`() {
        val reading = assertFailsWith<MappingException> { field<Holder>("SELECT struct('id', 1, 'body', struct('a', 'x'))") }
        assertContentEquals(listOf("body", "a"), reading.path.reversed().takeLast(2))

        val writing = assertFailsWith<MappingException> {
            field<Any?>("SELECT $1", mapOf("in" to WithUnregistered(Unregistered.One)).withPgType("struct"))
        }
        assertContentEquals(listOf("in", "e"), writing.path.reversed().takeLast(2))
    }

    @Test
    fun `a null of a type the driver cannot name is refused, and one of Any is text`() {
        assertFailsWith<MappingException> { field<Any?>("SELECT $1", WithUnregistered(null).withPgType("struct")) }
        assertEquals(mapOf("what" to "text"), typesOf(Vague(null).withPgType("struct")))
    }

    @Test
    fun `a map with other keys than strings is refused`() {
        assertFailsWith<MappingException> { field<Any?>("SELECT $1", mapOf(1 to 2).withPgType("struct")) }
    }
}
