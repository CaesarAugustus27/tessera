package tessera

import io.github.octaviusframework.driver.registry.TypeManager

/**
 * Teaches the driver the type `struct`, for the whole database [typeManager] belongs to. Call it once, at startup.
 *
 * A struct then reads into any data class, a `Map<String, ...>` or [PgStruct], and a data class or a map goes out as
 * one with `withPgType("struct")`.
 *
 * @param schema The schema the extension is in. Empty for the search path.
 * @throws io.github.octaviusframework.driver.exception.TypeException `TYPE_NOT_FOUND` if the type is not there.
 */
fun registerStruct(typeManager: TypeManager, schema: String = "") {
    val type = typeManager.dictionary.getPgType(typeManager.resolveOid("struct", schema))
    typeManager.registerCodec { scope -> StructCodec(type.schema, scope) }
    typeManager.registerResultConverter(ReflectionStructConverter)
    typeManager.registerResultConverter(MapStructConverter)
    typeManager.registerParameterConverter(StructParameterConverter)
}
