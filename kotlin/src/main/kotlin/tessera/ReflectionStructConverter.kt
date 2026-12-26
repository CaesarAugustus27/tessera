package tessera

import io.github.octaviusframework.driver.converter.result.mapper.DeserializationContext
import io.github.octaviusframework.driver.converter.result.mapper.ResultConverter
import io.github.octaviusframework.driver.type.PgType
import io.github.octaviusframework.driver.util.reflection.MissingToken
import io.github.octaviusframework.driver.util.reflection.ReflectionCache
import io.github.octaviusframework.driver.util.reflection.instantiateDataObject
import kotlin.reflect.KClass
import kotlin.reflect.KType

/**
 * Builds the data class asked for from a struct, each property from the field of its name, as the driver does from a
 * composite. A field with no property is ignored.
 */
internal object ReflectionStructConverter : ResultConverter<PgStruct, Any> {

    override val supportedSourceClass = PgStruct::class

    override fun canConvert(
        sourceClass: KClass<*>, expectedType: KType, sourceType: PgType, context: DeserializationContext
    ): Boolean = (expectedType.classifier as? KClass<*>)?.isData == true

    override fun convert(
        source: PgStruct, expectedType: KType, sourceType: PgType, context: DeserializationContext
    ): Any {
        @Suppress("UNCHECKED_CAST")
        val kClass = expectedType.classifier as KClass<Any>

        return instantiateDataObject(kClass, ReflectionCache.getOrCreateDataObjectMetadata(kClass)) { property ->
            val field = source[property.keyName] ?: return@instantiateDataObject MissingToken
            context.convert<Any?>(field.value, property.type, field.oid, field.name)
        }
    }
}
