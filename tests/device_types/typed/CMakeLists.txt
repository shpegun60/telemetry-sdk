# The generated types in programs of three kinds, each made by telemetry_device_types(), and
# what must not compile. MIT.
cmake_minimum_required(VERSION 3.21)
project(TypedDevices LANGUAGES CXX)
find_package(Telemetry CONFIG REQUIRED COMPONENTS qt_connection qt_device_server)
set(CMAKE_COMPILE_WARNING_AS_ERROR ON)
add_compile_options(-Wall -Wextra)
# GCC's known false positives on std::optional inside the Workbench; see tests/device_files.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-Wno-error=maybe-uninitialized)
endif()

# Two sets, each called after its folder, with the devices in the same program.
add_executable(typed Typed.cpp ../Devices.hpp)
target_include_directories(typed PRIVATE ..)
target_link_libraries(typed PRIVATE Telemetry::qt_connection Telemetry::qt_device_server)
target_compile_definitions(typed PRIVATE QT_NO_KEYWORDS)
telemetry_device_types(typed FOLDER two)

# Qt's words as they are, moc beside the generated files, and a set with a name that was said.
add_executable(words Words.cpp)
set_target_properties(words PROPERTIES AUTOMOC ON)
target_link_libraries(words PRIVATE Telemetry::qt_connection)
telemetry_device_types(words FOLDER one NAME thermostat)

# A static library: the linker takes only what is called, and the description is not.
add_library(kit STATIC Kit.cpp)
telemetry_device_types(kit FOLDER one)
add_executable(kit_program KitProgram.cpp)
target_link_libraries(kit_program PRIVATE kit Telemetry::qt_connection)

# Each is built by itself, and has to fail at the line that says so.
file(GLOB _errors CONFIGURE_DEPENDS errors/*.cpp)
foreach(_error IN LISTS _errors)
    get_filename_component(_name "${_error}" NAME_WE)
    add_library(error_${_name} OBJECT EXCLUDE_FROM_ALL "${_error}")
    target_link_libraries(error_${_name} PRIVATE Telemetry::qt_connection)
    target_include_directories(error_${_name} PRIVATE $<TARGET_PROPERTY:words,INCLUDE_DIRECTORIES>)
    add_dependencies(error_${_name} words)
endforeach()
