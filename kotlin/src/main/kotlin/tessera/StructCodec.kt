package tessera

import io.github.octaviusframework.driver.codec.TypeCodec
import io.github.octaviusframework.driver.io.PgByteWriter
import io.github.octaviusframework.driver.io.getIntBE
import io.github.octaviusframework.driver.registry.CodecScope

/**
 * Reads and writes the binary form of a struct, each field through the codec of its own type.
 *
 * @param pgSchema The schema the extension is in.
 */
class StructCodec(override val pgSchema: String, private val scope: CodecScope) : TypeCodec<PgStruct> {
    override val pgTypeName = "struct"
    override val kotlinClass = PgStruct::class
    override val isDefaultForKotlinType = true

    override fun fromBinary(data: ByteArray, offset: Int, length: Int): PgStruct {
        var position = offset
        val count = data.getIntBE(position); position += 4
        val fields = ArrayList<PgStruct.Field>(count)

        repeat(count) {
            var nameEnd = position
            while (data[nameEnd] != 0.toByte()) nameEnd++
            val name = data.decodeToString(position, nameEnd); position = nameEnd + 1
            val oid = data.getIntBE(position); position += 4
            val size = data.getIntBE(position); position += 4

            if (size == -1) {
                fields += PgStruct.Field(name, oid, null)
            } else {
                fields += PgStruct.Field(name, oid, scope.decode(oid, data, position, size))
                position += size
            }
        }
        return PgStruct(scope.codecs.getOidForCodec(this)!!, fields)
    }

    override fun toBinary(value: PgStruct, writer: PgByteWriter) {
        writer.writeInt(value.fields.size)
        for (field in value.fields) {
            writer.writeBytes(field.name.encodeToByteArray())
            writer.writeByte(0)
            writer.writeInt(field.oid)

            if (field.value == null) {
                writer.writeInt(-1)
            } else {
                val length = writer.reserveLengthInt()
                scope.encode(field.oid, field.value, writer)
                writer.fillLengthInt(length)
            }
        }
    }
}
