# Installed device-files consumers: the reader without a network, and the
# files of a live session over TCP. MIT.
cmake_minimum_required(VERSION 3.21)
project(InstalledDeviceFiles LANGUAGES CXX)
find_package(Telemetry 1.3.0 EXACT CONFIG REQUIRED COMPONENTS files_client resource_protocol qt_connection
    tcp_server tcp_encoded_profile resource_adapter values_reader device_server modbus_server qt_device_server)
add_executable(reader Reader.cpp)
# Writing whole files in pieces and saving them, without a network.
add_executable(writer Writer.cpp)
# values.bin written as the device serves it, read back on the host.
add_executable(values Values.cpp)
target_link_libraries(values PRIVATE Telemetry::values_reader Telemetry::resource_adapter)
target_link_libraries(reader PRIVATE Telemetry::files_client Telemetry::resource_protocol Telemetry::encoded_backend)
target_link_libraries(writer PRIVATE Telemetry::files_client Telemetry::resource_protocol Telemetry::encoded_backend)
add_executable(session Session.cpp)
target_link_libraries(session PRIVATE Telemetry::qt_connection Telemetry::qt_device_server)
add_executable(files_only FilesOnly.cpp)
target_link_libraries(files_only PRIVATE Telemetry::qt_connection Telemetry::qt_device_server)
# Device-pushed values through the session: subscribe.bin and watch().
add_executable(watch Watch.cpp)
target_link_libraries(watch PRIVATE Telemetry::qt_connection Telemetry::tcp_server
    Telemetry::tcp_encoded_profile Telemetry::resource_adapter)
# Endpoints by path: read, write and call by value, through the session.
add_executable(endpoint Endpoint.cpp)
target_link_libraries(endpoint PRIVATE Telemetry::qt_connection Telemetry::qt_device_server)
# The same with the asker first and one shape of answer.
add_executable(answer Answer.cpp)
target_link_libraries(answer PRIVATE Telemetry::qt_connection Telemetry::qt_device_server)
# The device's Modbus map read and checked by the session.
add_executable(modbus_map ModbusMap.cpp)
target_link_libraries(modbus_map PRIVATE Telemetry::qt_connection Telemetry::qt_device_server
    Telemetry::modbus_server)
# One DeviceServer made once, serving connection after connection.
add_executable(device_server DeviceServer.cpp)
target_link_libraries(device_server PRIVATE Telemetry::qt_connection Telemetry::qt_device_server)
# What a DeviceServer announces against what its buffers take, over TCP.
add_executable(limits Limits.cpp)
target_link_libraries(limits PRIVATE Telemetry::qt_connection Telemetry::qt_device_server Telemetry::files_client)
# What subscribe.bin offers and which names an identity has room for.
add_executable(offers Offers.cpp)
target_link_libraries(offers PRIVATE Telemetry::qt_connection Telemetry::qt_device_server)
# The port in front of it on a computer, and what a client may do to it.
add_executable(listener Listener.cpp)
target_link_libraries(listener PRIVATE Telemetry::qt_device_server)
# The same DeviceServer fed whole frames, as a COBS UART link delivers them.
add_executable(device_server_frames DeviceServerFrames.cpp)
target_link_libraries(device_server_frames PRIVATE Telemetry::device_server)
# One host after another on such a link, with pushes running.
add_executable(frame_hosts FrameHosts.cpp)
target_link_libraries(frame_hosts PRIVATE Telemetry::device_server)
foreach(target session files_only watch endpoint answer modbus_map device_server limits offers listener)
    target_compile_definitions(${target} PRIVATE QT_NO_KEYWORDS)
endforeach()
foreach(target reader writer values session files_only watch endpoint answer modbus_map device_server device_server_frames frame_hosts limits offers listener)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
endforeach()
# GCC 13 at -O3 reports the always-emplaced std::optional inside the ReadMany
# Workbench completion as maybe-uninitialized once this test inlines it; the
# same code builds clean in tests/qt_read_many. GCC's known false positives on
# std::optional (GCC bug 80635). Keep it visible, not fatal, and drop this once
# the CI compiler no longer reports it.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(session PRIVATE -Wno-error=maybe-uninitialized)
    target_compile_options(files_only PRIVATE -Wno-error=maybe-uninitialized)
    target_compile_options(watch PRIVATE -Wno-error=maybe-uninitialized)
    target_compile_options(endpoint PRIVATE -Wno-error=maybe-uninitialized)
    # For the one call of before that it makes; examples/qt_by_name makes none and is built with -Werror.
    target_compile_options(answer PRIVATE -Wno-error=maybe-uninitialized)
    target_compile_options(modbus_map PRIVATE -Wno-error=maybe-uninitialized)
    target_compile_options(device_server PRIVATE -Wno-error=maybe-uninitialized)
    target_compile_options(limits PRIVATE -Wno-error=maybe-uninitialized)
    target_compile_options(offers PRIVATE -Wno-error=maybe-uninitialized)
endif()
