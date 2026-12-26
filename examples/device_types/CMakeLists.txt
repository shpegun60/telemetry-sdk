# A Qt program with the types of its device, and that device in two firmwares. MIT.
cmake_minimum_required(VERSION 3.21)
project(TelemetryDeviceTypes LANGUAGES CXX)
find_package(Telemetry REQUIRED COMPONENTS qt_connection qt_device_server)

# The program. The last line makes thermostat::Device from device/descriptor.bin.
add_executable(thermostat main.cpp Heating.hpp)
target_link_libraries(thermostat PRIVATE Telemetry::qt_connection)
telemetry_device_types(thermostat)

# What it talks to: a thermostat on this computer, in the firmware the program is for and in the next one.
foreach(firmware 1 2)
    add_executable(firmware_${firmware} device.cpp)
    target_link_libraries(firmware_${firmware} PRIVATE Telemetry::qt_device_server)
    target_compile_definitions(firmware_${firmware} PRIVATE FIRMWARE=${firmware} QT_NO_KEYWORDS)
endforeach()
