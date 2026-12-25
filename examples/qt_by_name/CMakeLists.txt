# A Qt program that reads, writes and calls by name, over the installed SDK. MIT.
cmake_minimum_required(VERSION 3.21)
project(TelemetryQtByName LANGUAGES CXX)
find_package(Telemetry REQUIRED COMPONENTS qt_connection qt_device_server)
add_executable(qt_by_name main.cpp Heating.hpp)
target_link_libraries(qt_by_name PRIVATE Telemetry::qt_connection Telemetry::qt_device_server)
# For the thermostat it brings along: the device's headers have a function called emit, which is a
# keyword of Qt otherwise. A program that only talks to a device does without this line.
target_compile_definitions(qt_by_name PRIVATE QT_NO_KEYWORDS)
