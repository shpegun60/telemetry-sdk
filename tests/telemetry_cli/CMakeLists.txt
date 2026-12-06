# telemetry-cli and the device its checks talk to, over an installed SDK. MIT.
cmake_minimum_required(VERSION 3.21)
project(TelemetryCliChecks LANGUAGES CXX)
find_package(Telemetry 0.1.0 EXACT CONFIG REQUIRED COMPONENTS qt_connection tcp_server)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network)
add_executable(telemetry-cli main.cpp)
target_link_libraries(telemetry-cli PRIVATE Telemetry::qt_connection Qt6::Core)
add_executable(cli-peer Peer.cpp)
target_link_libraries(cli-peer PRIVATE Telemetry::tcp_server Qt6::Core Qt6::Network)
foreach(target telemetry-cli cli-peer)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE QT_NO_KEYWORDS)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    # GCC 15's maybe-uninitialized false positive inside libstdc++, as in
    # tests/qt_read_many.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 15)
        target_compile_options(${target} PRIVATE -Wno-maybe-uninitialized)
    endif()
endforeach()
