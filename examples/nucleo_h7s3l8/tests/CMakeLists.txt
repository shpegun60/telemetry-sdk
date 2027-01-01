# Host qualification of the actual board protocol and dequeue gate. MIT.
cmake_minimum_required(VERSION 3.21)
project(TelemetryNucleoH7SHost LANGUAGES CXX)
get_filename_component(TELEMETRY_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
file(TO_CMAKE_PATH "${COBS_ROOT}" COBS_ROOT)
if(NOT EXISTS "${COBS_ROOT}/src/cobs/Cobs.h")
  message(FATAL_ERROR "Set external COBS_ROOT")
endif()
set(BOARD_SOURCES
  "${COBS_ROOT}/src/cobs/Decoder.cpp" "${COBS_ROOT}/src/cobs/Encoder.cpp"
  "${TELEMETRY_ROOT}/lib/telemetry/abi/StructuredAbi.cpp"
  "${TELEMETRY_ROOT}/lib/telemetry/model/Adapter.cpp"
  "${TELEMETRY_ROOT}/lib/resource/protocol/Protocol.cpp"
  "${TELEMETRY_ROOT}/lib/integration/encoded/Dispatcher.cpp"
  "${TELEMETRY_ROOT}/lib/telemetry/encoded/ReadMany.cpp"
  "${TELEMETRY_ROOT}/lib/integration/encoded/ReadManyDispatcher.cpp"
  "${TELEMETRY_ROOT}/lib/telemetry/encoded/Batch.cpp"
  "${TELEMETRY_ROOT}/lib/integration/encoded/BatchDispatcher.cpp")
add_executable(nucleo_h7s_host Host.cpp ${BOARD_SOURCES})
add_executable(nucleo_h7s_read_many ReadMany.cpp ${BOARD_SOURCES})
target_compile_definitions(nucleo_h7s_read_many PRIVATE TELEMETRY_NUCLEO_READ_MANY=1)
# my_device/MyDevice.hpp with the HAL faked: as it is, with a slow setter, and
# with the lines of its README.md put in (README_DEVICE, written by run.py).
set(BOARD_TARGETS nucleo_h7s_host nucleo_h7s_read_many)
if(NOT EXISTS "${README_DEVICE}/MyDevice.hpp")
  message(FATAL_ERROR "Set README_DEVICE to a directory written by readme_lines.py")
endif()
foreach(variant my_device my_device_slow my_device_readme)
  set(target nucleo_h7s_${variant})
  list(APPEND BOARD_TARGETS ${target})
  add_executable(${target} MyDevice.cpp ${BOARD_SOURCES})
  target_compile_definitions(${target} PRIVATE TELEMETRY_NUCLEO_MY_DEVICE=1
    # The page's lines are written for the board, which has no exceptions.
    TELEMETRY_REQUIRE_NOEXCEPT=0
    TELEMETRY_NUCLEO_SLOW_SETTER_MS=$<IF:$<STREQUAL:${variant},my_device_slow>,1000,0>
    MY_DEVICE_README_LINES=$<STREQUAL:${variant},my_device_readme>)
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/fake_hal"
    "$<$<STREQUAL:${variant},my_device_readme>:${README_DEVICE}>" "${CMAKE_CURRENT_LIST_DIR}/../my_device")
endforeach()
# showcase/MyDevice.hpp: its spectrum, its motor, what it refuses, sends and takes as a file.
add_executable(nucleo_h7s_showcase Showcase.cpp ${BOARD_SOURCES})
list(APPEND BOARD_TARGETS nucleo_h7s_showcase)
target_compile_definitions(nucleo_h7s_showcase PRIVATE TELEMETRY_NUCLEO_MY_DEVICE=1
  TELEMETRY_REQUIRE_NOEXCEPT=0 TELEMETRY_NUCLEO_SLOW_SETTER_MS=0)
target_include_directories(nucleo_h7s_showcase PRIVATE "${CMAKE_CURRENT_LIST_DIR}/fake_hal"
  "${CMAKE_CURRENT_LIST_DIR}/../showcase" "${CMAKE_CURRENT_LIST_DIR}/../my_device")
# measure/, as its two images.
foreach(values scalars blocks)
  set(target nucleo_h7s_measure_${values})
  list(APPEND BOARD_TARGETS ${target})
  add_executable(${target} Measure.cpp ${BOARD_SOURCES})
  target_compile_definitions(${target} PRIVATE TELEMETRY_NUCLEO_MY_DEVICE=1 TELEMETRY_REQUIRE_NOEXCEPT=0
    TELEMETRY_NUCLEO_MEASURE_BLOCKS=$<STREQUAL:${values},blocks>)
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/fake_hal"
    "${CMAKE_CURRENT_LIST_DIR}/../measure")
endforeach()
foreach(target ${BOARD_TARGETS})
  target_compile_features(${target} PRIVATE cxx_std_20)
  target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -pedantic-errors)
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/.."
    "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/boost_pfr/include"
    "${TELEMETRY_ROOT}/lib/magic_enum" "${TELEMETRY_ROOT}/lib/delegate" "${COBS_ROOT}/src")
endforeach()
