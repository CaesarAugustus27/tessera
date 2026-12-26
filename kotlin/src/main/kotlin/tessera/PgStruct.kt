package tessera

import io.github.octaviusframework.driver.container.PgContainer

/** A struct as the codec layer has it: its fields in order, each value as the codec for its OID decoded it. */
class PgStruct(override val containerOid: Int, val fields: List<Field>) : PgContainer {

    /** One field: its name, the OID of its type, and its value. */
    class Field(val name: String, val oid: Int, val value: Any?)

    /** Returns the field named [name], or `null` if there is none. */
    operator fun get(name: String): Field? = fields.find { it.name == name }

    override fun toString(): String = fields.joinToString(prefix = "{", postfix = "}") { "${it.name}=${it.value}" }
}
