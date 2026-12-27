# The serial transport and the list of the ports over ports of the check's own. MIT.
cmake_minimum_required(VERSION 3.25)
project(TelemetrySerialPort LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core SerialPort)
qt_standard_project_setup(REQUIRES 6.12)
get_filename_component(TELEMETRY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(BUILD_TESTING OFF CACHE BOOL "Only the serial port" FORCE)
set(TELEMETRY_COMPONENTS "qt_serial_transport;qt_connection;device_server;encoded_server;encoded_backend;core;resource_adapter;resource_protocol")
# A false alarm of GCC 15 in ConnectionSession.cpp, as in tests/device_files.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-Wno-error=maybe-uninitialized)
endif()
add_subdirectory("${TELEMETRY_ROOT}" telemetry)
qt_add_executable(serial_port
    main.cpp ProgramEnds.cpp FakePort.hpp Checks.hpp
    NamesCheck.cpp LookingCheck.cpp FramerCheck.cpp LinkCheck.cpp
    MeasuringDevice.cpp MeasuringDevice.hpp
    bench/SerialBench.cpp bench/SerialBench.hpp bench/SerialLine.cpp bench/SerialLine.hpp
    bench/SerialPeer.cpp bench/SerialPeer.hpp)
if(LINUX)
    target_sources(serial_port PRIVATE PseudoTerminalCheck.cpp)
    target_link_libraries(serial_port PRIVATE util)
endif()
target_compile_definitions(serial_port PRIVATE QT_NO_KEYWORDS)
target_link_libraries(serial_port PRIVATE Telemetry::qt_serial_transport Telemetry::qt_connection
    Telemetry::device_server Telemetry::encoded_server Telemetry::encoded_backend Telemetry::core
    Telemetry::resource_adapter Telemetry::resource_protocol Qt6::SerialPort)
target_include_directories(serial_port PRIVATE "${COBS_ROOT}/src" "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/delegate")
