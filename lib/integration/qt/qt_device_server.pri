# A device served from a computer: DeviceServer behind a TCP port, on Qt Network. MIT.
isEmpty(TELEMETRY_QT_DEVICE_SERVER_PRI_INCLUDED) {
    TELEMETRY_QT_DEVICE_SERVER_PRI_INCLUDED = 1
    include($$PWD/../tcp/device_server.pri)
    QT += network
    HEADERS *= $$PWD/DeviceListener.hpp
    SOURCES *= $$PWD/DeviceListener.cpp
}
