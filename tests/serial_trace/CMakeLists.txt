# The serial transport over PTYs: traced against a golden, and one host after
# another on a device that pushes. Linux only. MIT.
cmake_minimum_required(VERSION 3.25)
project(TelemetrySerialTrace LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core SerialPort)
qt_standard_project_setup(REQUIRES 6.12)
get_filename_component(TELEMETRY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(BUILD_TESTING OFF CACHE BOOL "Only the serial trace" FORCE)
set(TELEMETRY_COMPONENTS "encoded_backend;encoded_server;core;resource_adapter;resource_protocol;qt_serial_transport;qt_connection;device_server")
add_subdirectory("${TELEMETRY_ROOT}" telemetry)
qt_add_executable(serial_trace Trace.cpp)
qt_add_executable(next_host NextHost.cpp)
foreach(target serial_trace next_host)
    target_compile_definitions(${target} PRIVATE QT_NO_KEYWORDS)
    target_link_libraries(${target} PRIVATE Telemetry::qt_serial_transport Telemetry::device_server
        Telemetry::encoded_backend Telemetry::encoded_server Telemetry::core
        Telemetry::resource_adapter Telemetry::resource_protocol util)
    target_include_directories(${target} PRIVATE "${COBS_ROOT}/src" "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/delegate")
endforeach()
