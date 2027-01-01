# Answers that a serial line loses: README.md. MIT.
cmake_minimum_required(VERSION 3.25)
project(TelemetryLostAnswers LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network SerialPort)
qt_standard_project_setup(REQUIRES 6.12)
get_filename_component(TELEMETRY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(BUILD_TESTING OFF CACHE BOOL "Only the lost answers" FORCE)
set(TELEMETRY_COMPONENTS "qt_serial_transport;qt_connection;qt_device_server;device_server;encoded_server;encoded_backend;core;resource_adapter;resource_protocol")
# A false alarm of GCC 15 in ConnectionSession.cpp, as in tests/device_files.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-Wno-error=maybe-uninitialized)
endif()
add_subdirectory("${TELEMETRY_ROOT}" telemetry)
qt_add_executable(lost_answers
    main.cpp Bench.cpp Bench.hpp Readings.cpp Files.cpp Changes.cpp Retries.cpp Endure.cpp Endure.hpp board/Places.hpp
    Line.hpp SerialLine.cpp TcpLine.cpp Device.cpp Device.hpp)
target_compile_definitions(lost_answers PRIVATE QT_NO_KEYWORDS)
target_link_libraries(lost_answers PRIVATE Telemetry::qt_serial_transport Telemetry::qt_connection
    Telemetry::qt_device_server Telemetry::device_server Telemetry::encoded_server
    Telemetry::encoded_backend Telemetry::core Telemetry::resource_adapter
    Telemetry::resource_protocol Qt6::Network Qt6::SerialPort)
target_include_directories(lost_answers PRIVATE "${COBS_ROOT}/src" "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/delegate")
