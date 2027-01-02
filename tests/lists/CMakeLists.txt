# The list of device-pushed values: README.md. MIT.
cmake_minimum_required(VERSION 3.25)
project(TelemetryLists LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network SerialPort)
qt_standard_project_setup(REQUIRES 6.12)
get_filename_component(TELEMETRY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(BUILD_TESTING OFF CACHE BOOL "Only the lists" FORCE)
set(TELEMETRY_COMPONENTS "qt_serial_transport;qt_connection;qt_device_server;device_server;encoded_server;encoded_backend;core;resource_adapter;resource_protocol")
# A false alarm of GCC 15 in ConnectionSession.cpp, as in tests/device_files.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-Wno-error=maybe-uninitialized)
endif()
add_subdirectory("${TELEMETRY_ROOT}" telemetry)
# The line in memory is the one of tests/lost_answers.
set(LINE "${CMAKE_CURRENT_SOURCE_DIR}/../lost_answers")
qt_add_executable(lists_session Session.cpp Scope.hpp Device.cpp
    ${LINE}/Line.hpp ${LINE}/Device.hpp ${LINE}/SerialLine.cpp ${LINE}/TcpLine.cpp)
target_compile_definitions(lists_session PRIVATE QT_NO_KEYWORDS)
target_link_libraries(lists_session PRIVATE Telemetry::qt_serial_transport Telemetry::qt_connection
    Telemetry::qt_device_server Telemetry::device_server Telemetry::encoded_server
    Telemetry::encoded_backend Telemetry::core Telemetry::resource_adapter
    Telemetry::resource_protocol Qt6::Network Qt6::SerialPort)
target_include_directories(lists_session PRIVATE "${COBS_ROOT}/src" "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/delegate")
