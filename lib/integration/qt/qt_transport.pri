# Optional Qt Core transport contract, link transport and the Qt face of Resource discovery. MIT.
isEmpty(TELEMETRY_QT_TRANSPORT_PRI_INCLUDED) {
    TELEMETRY_QT_TRANSPORT_PRI_INCLUDED = 1
    QT += core
    include($$PWD/../../client/client.pri)
    include($$PWD/../../wire/wire.pri)
    include($$PWD/../files/files_client.pri)
    HEADERS *= $$PWD/DeviceTransport.hpp $$PWD/SessionTransport.hpp $$PWD/DescriptorBootstrap.hpp \
        $$PWD/Link.hpp $$PWD/LinkTransport.hpp $$PWD/../link/Framer.hpp \
        $$PWD/../../resource/Types.hpp $$PWD/../../resource/protocol/Wire.hpp \
        $$PWD/../../resource/protocol/Packets.hpp $$PWD/../../telemetry/type/WireTypes.hpp
    SOURCES *= $$PWD/LinkTransport.cpp
}
