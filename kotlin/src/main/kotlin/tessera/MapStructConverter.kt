package tessera

import io.github.octaviusframework.driver.converter.result.mapper.DeserializationContext
import io.github.octaviusframework.driver.converter.result.mapper.ResultConverter
import io.github.octaviusframework.driver.exception.MappingException
import io.github.octaviusframework.driver.exception.MappingExceptionReason
import io.github.octaviusframework.driver.type.PgType
import kotlin.reflect.KClass
import kotlin.reflect.KType
import kotlin.reflect.typeOf

/** Reads a struct as a map of its fields, each converted to the `Map`'s value type, or as `Any`. */
internal object MapStructConverter : ResultConverter<PgStruct, Map<String, Any?>> {

    override val supportedSourceClass = PgStruct::class

    override fun canConvert(
        sourceClass: KClass<*>, expectedType: KType, sourceType: PgType, context: DeserializationContext
    ): Boolean = expectedType.classifier == Map::class || expectedType.classifier == Any::class

    override fun convert(
        source: PgStruct, expectedType: KType, sourceType: PgType, context: DeserializationContext
    ): Map<String, Any?> {
        val asMap = expectedType.classifier == Map::class
        if (asMap) requireStringKeys(expectedType)
        val valueType = (if (asMap) expectedType.arguments[1].type else null) ?: typeOf<Any?>()

        val result = LinkedHashMap.newLinkedHashMap<String, Any?>(source.fields.size)
        for (field in source.fields) {
            result[field.name] = context.convert(field.value, valueType, field.oid, field.name)
        }
        return result
    }

    private fun requireStringKeys(mapType: KType) {
        val keyClass = mapType.arguments[0].type?.classifier as? KClass<*> ?: return
        if (keyClass.java.isAssignableFrom(String::class.java)) return

        throw MappingException(
            MappingExceptionReason.CONVERSION_ERROR,
            "A struct is keyed by its field names, so it reads into a Map with String keys, not $mapType"
        )
    }
}
