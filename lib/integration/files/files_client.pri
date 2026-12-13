# The device's files over the client's one queue: list, stat, read and write in pieces, save. MIT.
isEmpty(TELEMETRY_FILES_CLIENT_PRI_INCLUDED) {
    TELEMETRY_FILES_CLIENT_PRI_INCLUDED = 1
    include($$PWD/../../client/client.pri)
    include($$PWD/../../wire/wire.pri)
    HEADERS *= $$PWD/Client.hpp $$PWD/../../resource/Types.hpp \
        $$PWD/../../resource/protocol/Wire.hpp $$PWD/../../resource/protocol/Packets.hpp \
        $$PWD/../encoded/Subscriber.hpp $$PWD/Discovery.hpp $$PWD/../../telemetry/type/WireTypes.hpp
}
