# The serial transport over PTYs, traced against a golden. Linux only. MIT.
cmake_minimum_required(VERSION 3.25)
project(TelemetrySerialTrace LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core SerialPort)
qt_standard_project_setup(REQUIRES 6.12)
get_filename_component(TELEMETRY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(BUILD_TESTING OFF CACHE BOOL "Only the serial trace" FORCE)
set(TELEMETRY_COMPONENTS "encoded_backend;encoded_server;core;resource_adapter;resource_protocol;qt_serial_transport;qt_connection;device_server")
add_subdirectory("${TELEMETRY_ROOT}" telemetry)
qt_add_executable(serial_trace Trace.cpp)
target_compile_definitions(serial_trace PRIVATE QT_NO_KEYWORDS)
target_link_libraries(serial_trace PRIVATE Telemetry::qt_serial_transport Telemetry::device_server
    Telemetry::encoded_backend Telemetry::encoded_server Telemetry::core
    Telemetry::resource_adapter Telemetry::resource_protocol util)
target_include_directories(serial_trace PRIVATE "${COBS_ROOT}/src" "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/delegate")
