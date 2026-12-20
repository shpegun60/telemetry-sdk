# Local native/encoded Telemetry and descriptor core. MIT.
isEmpty(TELEMETRY_STRUCTURED_PRI_INCLUDED) {
    TELEMETRY_STRUCTURED_PRI_INCLUDED = 1
    include($$PWD/codec/codec.pri)
    HEADERS += $$files($$PWD/*.hpp, true)
    SOURCES += $$PWD/abi/StructuredAbi.cpp \
        $$PWD/model/Adapter.cpp
}
# An application can enable the optional integration after including base core.
contains(CONFIG, telemetry_read_many_core)|contains(CONFIG, telemetry_read_many_server) {
    SOURCES *= $$PWD/encoded/ReadMany.cpp
}
