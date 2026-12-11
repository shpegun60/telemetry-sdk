# The two component sets from an installed package: a device and a portable
# host, each from its one header and its one component. MIT.
cmake_minimum_required(VERSION 3.21)
project(InstalledComponentSets LANGUAGES CXX)
find_package(Telemetry 0.1.0 EXACT CONFIG REQUIRED COMPONENTS device host)
add_executable(device_set Device.cpp)
target_link_libraries(device_set PRIVATE Telemetry::device)
add_executable(host_set Host.cpp)
target_link_libraries(host_set PRIVATE Telemetry::host)
foreach(target device_set host_set)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
endforeach()
