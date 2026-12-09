# A Model served over TCP, ready to use: DeviceServer. MIT.
isEmpty(TELEMETRY_DEVICE_SERVER_PRI_INCLUDED) {
    TELEMETRY_DEVICE_SERVER_PRI_INCLUDED = 1
    CONFIG += telemetry_tcp_encoded_profile resource_telemetry
    include($$PWD/tcp_encoded_profile.pri)
    include($$PWD/../integration.pri)
    HEADERS *= $$PWD/DeviceServer.hpp
}
