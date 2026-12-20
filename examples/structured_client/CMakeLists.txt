# The Qt Core console smoke of the browser example's Model: a native Model read
# and written as bytes from Qt, no GUI. Built from the source tree, like codegen_cpp.
# Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
cmake_minimum_required(VERSION 3.20)
project(telemetry_structured_client_qt LANGUAGES CXX)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core)
get_filename_component(TELEMETRY_ROOT "../.." ABSOLUTE)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(structured_client_qt QtSmoke.cpp Device.hpp
    "${TELEMETRY_ROOT}/lib/telemetry/abi/StructuredAbi.cpp"
    "${TELEMETRY_ROOT}/lib/telemetry/model/Adapter.cpp"
    "${TELEMETRY_ROOT}/lib/integration/telemetry/v3/detail/Values.cpp"
    "${TELEMETRY_ROOT}/lib/resource/protocol/Protocol.cpp")
target_include_directories(structured_client_qt PRIVATE "${TELEMETRY_ROOT}/lib"
    "${TELEMETRY_ROOT}/lib/boost_pfr/include" "${TELEMETRY_ROOT}/lib/magic_enum")
target_link_libraries(structured_client_qt PRIVATE Qt6::Core)
target_compile_options(structured_client_qt PRIVATE -Wall -Wextra -Werror)
