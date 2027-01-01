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
# The program's side, and the runs against a board with an image of examples/nucleo_h7s3l8/measure.
add_library(wire_cost_program OBJECT Program.cpp Program.hpp Table.cpp Table.hpp Measured.hpp
    Runs.cpp Runs.hpp Rtu.cpp Rtu.hpp)
target_link_libraries(wire_cost_program PUBLIC Telemetry::qt_serial_transport Telemetry::qt_connection
    Telemetry::qt_device_server Telemetry::device_server Telemetry::modbus_server Telemetry::encoded_server
    Telemetry::encoded_backend Telemetry::core Telemetry::resource_adapter
    Telemetry::resource_protocol Qt6::Network Qt6::SerialPort)
target_compile_definitions(wire_cost_program PUBLIC QT_NO_KEYWORDS)
target_include_directories(wire_cost_program PUBLIC "${COBS_ROOT}/src" "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/delegate")
qt_add_executable(wire_cost
    main.cpp Counts.cpp Damage.cpp Times.cpp Times.hpp
    Board.hpp Tap.hpp SerialBoard.cpp TcpBoard.cpp
    Devices.hpp Watched.cpp Opened.hpp Hundred.cpp Thousand.cpp)
target_link_libraries(wire_cost PRIVATE wire_cost_program)
# The same runs against each of the two images in a thread of the program.
set(NUCLEO "${TELEMETRY_ROOT}/examples/nucleo_h7s3l8")
set(LINE "${TELEMETRY_ROOT}/tests/serial_port")
foreach(image scalars blocks)
    qt_add_executable(soft_${image} SoftBoard.cpp "${LINE}/bench/SerialLine.cpp" "${LINE}/bench/SerialLine.hpp")
    target_link_libraries(soft_${image} PRIVATE wire_cost_program)
    target_compile_definitions(soft_${image} PRIVATE TELEMETRY_NUCLEO_MY_DEVICE=1
        TELEMETRY_NUCLEO_MEASURE_BLOCKS=$<STREQUAL:${image},blocks>)
    target_include_directories(soft_${image} PRIVATE "${NUCLEO}/tests/fake_hal" "${NUCLEO}/measure" "${NUCLEO}" "${LINE}")
endforeach()
