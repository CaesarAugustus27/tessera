package tessera

import io.github.octaviusframework.driver.container.PgContainer
import io.github.octaviusframework.driver.converter.parameter.mapper.ParameterConverter
import io.github.octaviusframework.driver.converter.parameter.mapper.SerializationContext
import io.github.octaviusframework.driver.exception.MappingException
import io.github.octaviusframework.driver.exception.MappingExceptionReason
import io.github.octaviusframework.driver.type.PgStandardType
import io.github.octaviusframework.driver.type.PgType
import io.github.octaviusframework.driver.type.PgTyped
import io.github.octaviusframework.driver.type.UNRESOLVED_OID
import io.github.octaviusframework.driver.type.isKnownOid
import io.github.octaviusframework.driver.util.reflection.ReflectionCache
import kotlin.reflect.KClass
import kotlin.reflect.KType

/**
 * Writes a map or a data class as a struct where a struct is expected. Each value goes out as the type the driver
 * would send it as on its own, and a map or a data class it has no type for becomes a nested struct.
 */
internal object StructParameterConverter : ParameterConverter<Any> {

    override val supportedClass: KClass<Any> = Any::class

    override fun canConvert(sourceClass: KClass<*>, expectedOid: Int, context: SerializationContext): Boolean {
        if (!expectedOid.isKnownOid) return false
        val target = context.types.dictionary.getBaseType(expectedOid)
        return context.types.codecs.getCodecByOid<Any>(target.oid) is StructCodec && holdsFields(sourceClass)
    }

    override fun convert(source: Any, expectedOid: Int, context: SerializationContext): PgStruct {
        val structOid = context.types.dictionary.getBaseType(expectedOid).oid
        val fields = FieldWriter(structOid, context)

        if (source is Map<*, *>) {
            return PgStruct(structOid, source.map { (key, value) -> fields.write(nameOf(key), value, null) })
        }

        @Suppress("UNCHECKED_CAST")
        val metadata = ReflectionCache.getOrCreateDataObjectMetadata(source::class as KClass<Any>)
        return PgStruct(
            structOid,
            metadata.constructorProperties.map { fields.write(it.keyName, it.property.get(source), it.type) }
        )
    }

    private fun nameOf(key: Any?): String = key as? String ?: throw MappingException(
        MappingExceptionReason.CONVERSION_ERROR,
        "The fields of a struct are named by strings, and this map has the key $key"
    )

    private fun holdsFields(kClass: KClass<*>): Boolean =
        Map::class.java.isAssignableFrom(kClass.java) || kClass.isData

    /** Writes the fields of one struct, whose own type is [structOid]. */
    private class FieldWriter(private val structOid: Int, private val context: SerializationContext) {
        private val types = context.types

        /** Converts [value] and finds the type it goes out as. [declared] is what its property says it is, if any. */
        fun write(name: String, value: Any?, declared: KType?): PgStruct.Field {
            if (value is PgTyped) {
                val oid = oidOf(value)
                return PgStruct.Field(name, oid, value.value?.let { context.convert(it, oid, name) })
            }
            if (value == null) return PgStruct.Field(name, oidOfNull(name, declared), null)

            val oid = oidOf(value, declared)
            return when (val converted = context.convert(value, oid, name)) {
                is PgTyped -> PgStruct.Field(name, oidOf(converted), converted.value)
                is PgContainer -> PgStruct.Field(name, converted.containerOid, converted)
                else -> PgStruct.Field(name, if (oid.isKnownOid) oid else oidOfConverted(converted), converted)
            }
        }

        private fun oidOf(typed: PgTyped): Int =
            types.resolveOid(typed.pgType.name, typed.pgType.schema, typed.pgType.isArray)

        /** The type to convert [value] for, or [UNRESOLVED_OID] where the driver infers it, as from a list's elements. */
        private fun oidOf(value: Any, declared: KType?): Int {
            context.defaultOidForClass(value::class)?.let { return it }
            if (isStruct(value::class)) return structOid
            if (!isCollection(value::class)) return UNRESOLVED_OID

            declared?.let(::oidOfDeclared)?.let { return it }
            val element = firstElement(value) ?: return UNRESOLVED_OID
            return if (isStruct(element::class)) arrayOidOf(structOid) else UNRESOLVED_OID
        }

        private fun oidOfConverted(converted: Any?): Int =
            converted?.let { context.defaultOidForClass(it::class) } ?: PgStandardType.TEXT.oid

        /** The type of a null: its property's, or `text` where nothing says, as `struct('a', NULL)` gives in SQL. */
        private fun oidOfNull(name: String, declared: KType?): Int {
            if (declared == null || declared.classifier == Any::class) return PgStandardType.TEXT.oid
            return oidOfDeclared(declared) ?: throw MappingException(
                MappingExceptionReason.NO_CONVERTER_FOUND,
                "Nothing says which type a null $declared goes out as",
                path = mutableListOf(name)
            )
        }

        /** The type of a property declared as [type], or `null` where the driver has none for it. */
        private fun oidOfDeclared(type: KType): Int? {
            val kClass = type.classifier as? KClass<*> ?: return null
            context.defaultOidForClass(kClass)?.let { return it }
            if (isStruct(kClass)) return structOid
            if (!isCollection(kClass)) return null

            val primitive = kClass.java.componentType?.takeIf { it.isPrimitive }
            val element = if (primitive != null) context.defaultOidForClass(primitive.kotlin)
            else type.arguments.firstOrNull()?.type?.let(::oidOfDeclared)
            return element?.let(::arrayOidOf)
        }

        /** The array of [elementOid], which is itself for an array: PostgreSQL has one type for any number of dimensions. */
        private fun arrayOidOf(elementOid: Int): Int =
            if (types.dictionary.getPgType(elementOid) is PgType.Array) elementOid
            else types.dictionary.getArrayType(elementOid).oid

        /** Whether the driver has no type of its own for [kClass] and it has fields to write. */
        private fun isStruct(kClass: KClass<*>): Boolean =
            holdsFields(kClass) && context.findConverterByClass(kClass, UNRESOLVED_OID) == null &&
                    types.codecs.getCodecByClass(kClass) == null

        private fun isCollection(kClass: KClass<*>): Boolean =
            Collection::class.java.isAssignableFrom(kClass.java) || kClass.java.isArray

        private fun firstElement(value: Any?): Any? = when (value) {
            is Collection<*> -> value.firstNotNullOfOrNull(::firstElement)
            is Array<*> -> value.firstNotNullOfOrNull(::firstElement)
            else -> value
        }
    }
}
