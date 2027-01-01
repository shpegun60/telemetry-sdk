# What the protocol costs on the wire, counted: README.md. MIT.
cmake_minimum_required(VERSION 3.25)
project(TelemetryWireCost LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network SerialPort)
qt_standard_project_setup(REQUIRES 6.12)
get_filename_component(TELEMETRY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(BUILD_TESTING OFF CACHE BOOL "Only the table" FORCE)
set(TELEMETRY_COMPONENTS "qt_serial_transport;qt_connection;qt_device_server;device_server;modbus_server;encoded_server;encoded_backend;core;resource_adapter;resource_protocol")
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # A false alarm of GCC 15 in ConnectionSession.cpp, as in tests/device_files.
    add_compile_options(-Wno-error=maybe-uninitialized)
    # A Model of 1,000 Fields is worked out by the compiler.
    add_compile_options(-fconstexpr-ops-limit=1000000000)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-fconstexpr-steps=100000000)
endif()
add_subdirectory("${TELEMETRY_ROOT}" telemetry)
qt_add_executable(wire_cost
    main.cpp Counts.cpp Damage.cpp Times.cpp Times.hpp Program.cpp Program.hpp Table.cpp Table.hpp
    Board.hpp Tap.hpp SerialBoard.cpp TcpBoard.cpp
    Devices.hpp Watched.cpp Opened.hpp Hundred.cpp Thousand.cpp)
target_compile_definitions(wire_cost PRIVATE QT_NO_KEYWORDS)
target_link_libraries(wire_cost PRIVATE Telemetry::qt_serial_transport Telemetry::qt_connection
    Telemetry::qt_device_server Telemetry::device_server Telemetry::modbus_server Telemetry::encoded_server
    Telemetry::encoded_backend Telemetry::core Telemetry::resource_adapter
    Telemetry::resource_protocol Qt6::Network Qt6::SerialPort)
target_include_directories(wire_cost PRIVATE "${COBS_ROOT}/src" "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/delegate")
