# Real serial CLI, board Protocol, COBS and PTYs; no QML runtime. MIT.
cmake_minimum_required(VERSION 3.25)
project(TelemetryReadManySerialChecks LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core SerialPort)
qt_standard_project_setup(REQUIRES 6.12)
get_filename_component(TELEMETRY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(BUILD_TESTING OFF CACHE BOOL "Only maintained serial checks" FORCE)
set(TELEMETRY_COMPONENTS "read_many_client;encoded_backend;encoded_server;core;resource_adapter;resource_protocol;qt_serial_transport;qt_connection;device_server")
add_subdirectory("${TELEMETRY_ROOT}" telemetry)
add_subdirectory("${TELEMETRY_ROOT}/examples/read_many_uart" example)
qt_add_executable(read_many_bootstrap_check Bootstrap.cpp)
# The serial profiles against a real DeviceServer fed whole frames.
target_link_libraries(read_many_bootstrap_check PRIVATE Telemetry::qt_serial_transport Telemetry::device_server)
# Qt's emit keyword would collide with the descriptor's own emit().
target_compile_definitions(read_many_bootstrap_check PRIVATE QT_NO_KEYWORDS)
qt_add_executable(read_many_serial_check main.cpp)
target_compile_definitions(read_many_serial_check PRIVATE TELEMETRY_NUCLEO_READ_MANY=1)
target_link_libraries(read_many_serial_check PRIVATE Telemetry::qt_serial_transport Telemetry::qt_connection Telemetry::read_many_client Telemetry::encoded_backend
    Telemetry::core Telemetry::encoded_server Telemetry::resource_adapter Telemetry::resource_protocol
    Telemetry::device_server)
target_include_directories(read_many_serial_check PRIVATE "${COBS_ROOT}/src" "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/delegate")
if(UNIX)
    target_link_libraries(read_many_serial_check PRIVATE util)
endif()
