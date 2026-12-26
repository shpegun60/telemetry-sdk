# A program of one's own as it lives: run.py puts a description beside it, changes it and takes
# it away, and builds it again each time. MIT.
cmake_minimum_required(VERSION 3.21)
project(Thermostat LANGUAGES CXX)
if(SDK_SOURCE)
    set(TELEMETRY_COMPONENTS qt_connection)
    add_subdirectory("${SDK_SOURCE}" sdk EXCLUDE_FROM_ALL)
else()
    find_package(Telemetry CONFIG REQUIRED COMPONENTS qt_connection)
endif()
add_executable(app main.cpp Heating.cpp Heating.hpp)
target_link_libraries(app PRIVATE Telemetry::qt_connection)
# What qt_add_qml_module() keeps; the check of the names reads it there.
set_property(TARGET app PROPERTY QT_QML_MODULE_QML_FILES "${CMAKE_CURRENT_SOURCE_DIR}/Main.qml")
telemetry_device_types(app)
# Files may join below the line.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Typed.cpp")
    target_sources(app PRIVATE Typed.cpp)
endif()
