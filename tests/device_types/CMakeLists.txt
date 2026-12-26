# Installed consumers for the types of a device: the refusal of another one, what is
# otherwise in its description. MIT.
cmake_minimum_required(VERSION 3.21)
project(InstalledDeviceTypes LANGUAGES CXX)
find_package(Telemetry CONFIG REQUIRED COMPONENTS qt_connection qt_device_server client)
add_executable(refusal Refusal.cpp Devices.hpp)
add_executable(changes Changes.cpp Devices.hpp)
foreach(target refusal changes)
    target_link_libraries(${target} PRIVATE Telemetry::qt_connection Telemetry::qt_device_server)
    target_compile_definitions(${target} PRIVATE QT_NO_KEYWORDS)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    # GCC's known false positives on std::optional inside the Workbench; see tests/device_files.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(${target} PRIVATE -Wno-error=maybe-uninitialized)
    endif()
endforeach()
