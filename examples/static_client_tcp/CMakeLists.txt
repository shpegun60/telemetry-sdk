# The pump served on this computer and its generated Static client over TCP.
# Built against an installed SDK; PUMP_API_DIR is the generator's cpp/ output.
# Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
cmake_minimum_required(VERSION 3.21)
project(StaticClientTcp LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Telemetry CONFIG REQUIRED COMPONENTS device host qt_device_server qt_tcp_transport)
find_package(Qt6 REQUIRED COMPONENTS Core Network)
if(NOT PUMP_API_DIR)
    message(FATAL_ERROR "Set PUMP_API_DIR to the generator's cpp/ directory (see README.md)")
endif()

add_executable(emulator Emulator.cpp)
target_link_libraries(emulator PRIVATE Telemetry::device Telemetry::qt_device_server Qt6::Core)

add_executable(static_client StaticClient.cpp)
target_include_directories(static_client PRIVATE "${PUMP_API_DIR}")
target_link_libraries(static_client PRIVATE Telemetry::host Telemetry::qt_tcp_transport Qt6::Core)
foreach(target IN ITEMS emulator static_client)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
endforeach()
