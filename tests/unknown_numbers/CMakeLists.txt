# Numbers that this program does not know: README.md. MIT.
cmake_minimum_required(VERSION 3.25)
project(TelemetryUnknownNumbers LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network SerialPort)
qt_standard_project_setup(REQUIRES 6.12)
get_filename_component(repository "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
# Another version's sources, to see what a program built with it makes of the numbers.
set(TELEMETRY_ROOT "${repository}" CACHE PATH "The SDK that the program is built with")
set(BUILD_TESTING OFF CACHE BOOL "Only the numbers" FORCE)
set(TELEMETRY_COMPONENTS "qt_serial_transport;qt_connection;qt_device_server;device_server;encoded_server;encoded_backend;core;resource_adapter;resource_protocol")
# A false alarm of GCC 15 in ConnectionSession.cpp, as in tests/device_files.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-Wno-error=maybe-uninitialized)
endif()
add_subdirectory("${TELEMETRY_ROOT}" telemetry)
# The device and its two lines are those of tests/lost_answers.
set(lines "${repository}/tests/lost_answers")
qt_add_executable(unknown_numbers main.cpp ${lines}/SerialLine.cpp ${lines}/TcpLine.cpp ${lines}/Device.cpp)
target_compile_definitions(unknown_numbers PRIVATE QT_NO_KEYWORDS)
target_link_libraries(unknown_numbers PRIVATE Telemetry::qt_serial_transport Telemetry::qt_connection
    Telemetry::qt_device_server Telemetry::device_server Telemetry::encoded_server
    Telemetry::encoded_backend Telemetry::core Telemetry::resource_adapter
    Telemetry::resource_protocol Qt6::Network Qt6::SerialPort)
target_include_directories(unknown_numbers PRIVATE "${lines}" "${COBS_ROOT}/src" "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/delegate")
