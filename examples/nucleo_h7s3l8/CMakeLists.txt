# Standalone internal-Flash NUCLEO-H7S3L8 image; no RTOS/Qt/vendor copy. MIT.
cmake_minimum_required(VERSION 3.21)
project(TelemetryNucleoH7S3 LANGUAGES C CXX ASM)
option(NUCLEO_ENABLE_READ_MANY "Serve the larger scalar fixture Model for ReadMany and Batch checks" OFF)
option(NUCLEO_MY_DEVICE "Serve the Fields, settings and Commands of my_device/MyDevice.hpp" OFF)
set(NUCLEO_SLOW_SETTER_MS 0 CACHE STRING "With NUCLEO_MY_DEVICE: how long a setter that calls slowSetter() waits")
set(NUCLEO_BAUD 115200 CACHE STRING "The baud rate of USART3")
set(NUCLEO_DAMAGE_ONE_IN 0 CACHE STRING "One byte in so many is damaged, each way; 0 damages none")
set(NUCLEO_MY_DEVICE_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/my_device" CACHE PATH "Where MyDevice.hpp is")
set(NUCLEO_MEASURE "" CACHE STRING "Serve measure/MyDevice.hpp with its own loop: scalars, or blocks with Modbus RTU")
set(MAIN main.cpp)
if(NUCLEO_MEASURE)
  if(NOT NUCLEO_MEASURE MATCHES "^(scalars|blocks)$")
    message(FATAL_ERROR "NUCLEO_MEASURE is scalars or blocks")
  endif()
  set(NUCLEO_MY_DEVICE ON)
  set(NUCLEO_MY_DEVICE_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/measure")
  set(MAIN measure/main.cpp)
  # Its main.cpp takes the UART's interrupt first and hands it on.
  set_source_files_properties(board.c PROPERTIES COMPILE_DEFINITIONS USART3_IRQHandler=boardUsart3Handler)
endif()
if(NUCLEO_MY_DEVICE AND NUCLEO_ENABLE_READ_MANY)
  message(FATAL_ERROR "Choose NUCLEO_MY_DEVICE or NUCLEO_ENABLE_READ_MANY, not both")
endif()
foreach(required COBS_ROOT STM32_CUBE_ROOT)
  file(TO_CMAKE_PATH "${${required}}" normalized)
  set(${required} "${normalized}")
  if(NOT IS_DIRECTORY "${${required}}")
    message(FATAL_ERROR "${required} must name an external checkout/SDK")
  endif()
endforeach()
get_filename_component(TELEMETRY_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(HAL "${STM32_CUBE_ROOT}/Drivers/STM32H7RSxx_HAL_Driver")
set(CMSIS "${STM32_CUBE_ROOT}/Drivers/CMSIS")
set(DEVICE "${CMSIS}/Device/ST/STM32H7RSxx")
set(HAL_NAMES cortex dma dma_ex exti flash flash_ex gpio pwr pwr_ex rcc rcc_ex uart uart_ex)
if(NUCLEO_MY_DEVICE)
  list(APPEND HAL_NAMES adc adc_ex)
endif()
set(HAL_SOURCES "${HAL}/Src/stm32h7rsxx_hal.c")
foreach(name IN LISTS HAL_NAMES)
  list(APPEND HAL_SOURCES "${HAL}/Src/stm32h7rsxx_hal_${name}.c")
endforeach()
add_executable(telemetry-nucleo-h7s3 ${MAIN} board.c runtime.cpp ${HAL_SOURCES}
  "${DEVICE}/Source/Templates/system_stm32h7rsxx.c"
  "${DEVICE}/Source/Templates/gcc/startup_stm32h7s3xx.s"
  "${COBS_ROOT}/src/cobs/Decoder.cpp"
  "${COBS_ROOT}/src/cobs/Encoder.cpp"
  "${TELEMETRY_ROOT}/lib/telemetry/abi/StructuredAbi.cpp"
  "${TELEMETRY_ROOT}/lib/telemetry/model/Adapter.cpp"
  "${TELEMETRY_ROOT}/lib/resource/protocol/Protocol.cpp"
  "${TELEMETRY_ROOT}/lib/integration/encoded/Dispatcher.cpp"
  # The DeviceServer profile always serves read-many.bin and batch.bin.
  "${TELEMETRY_ROOT}/lib/telemetry/encoded/ReadMany.cpp"
  "${TELEMETRY_ROOT}/lib/integration/encoded/ReadManyDispatcher.cpp"
  "${TELEMETRY_ROOT}/lib/telemetry/encoded/Batch.cpp"
  "${TELEMETRY_ROOT}/lib/integration/encoded/BatchDispatcher.cpp")
if(NUCLEO_ENABLE_READ_MANY)
  target_compile_definitions(telemetry-nucleo-h7s3 PRIVATE TELEMETRY_NUCLEO_READ_MANY=1)
endif()
if(NUCLEO_MY_DEVICE)
  target_compile_definitions(telemetry-nucleo-h7s3 PRIVATE TELEMETRY_NUCLEO_MY_DEVICE=1
    TELEMETRY_NUCLEO_SLOW_SETTER_MS=${NUCLEO_SLOW_SETTER_MS})
  target_include_directories(telemetry-nucleo-h7s3 PRIVATE
    "${NUCLEO_MY_DEVICE_DIRECTORY}" "${CMAKE_CURRENT_LIST_DIR}/my_device")
endif()
if(NUCLEO_MEASURE STREQUAL "blocks")
  target_compile_definitions(telemetry-nucleo-h7s3 PRIVATE TELEMETRY_NUCLEO_MEASURE_BLOCKS=1)
endif()
set_target_properties(telemetry-nucleo-h7s3 PROPERTIES SUFFIX ".elf" C_STANDARD 11 CXX_STANDARD 20)
target_compile_definitions(telemetry-nucleo-h7s3 PRIVATE USE_HAL_DRIVER STM32H7S3xx
  TINY_DELEGATE_ENABLE_HEAP_FALLBACK=0 UART_ENGINE_MAX_INSTANCES=1
  TELEMETRY_NUCLEO_BAUD=${NUCLEO_BAUD} TELEMETRY_NUCLEO_DAMAGE_ONE_IN=${NUCLEO_DAMAGE_ONE_IN})
target_include_directories(telemetry-nucleo-h7s3 PRIVATE "${CMAKE_CURRENT_LIST_DIR}"
  "${TELEMETRY_ROOT}/lib" "${TELEMETRY_ROOT}/lib/boost_pfr/include"
  "${TELEMETRY_ROOT}/lib/magic_enum" "${COBS_ROOT}/src"
  "${TELEMETRY_ROOT}/lib/delegate" "${COBS_ROOT}/libs/spsc" "${COBS_ROOT}/libs/spsc/src")
target_include_directories(telemetry-nucleo-h7s3 SYSTEM PRIVATE "${HAL}/Inc"
  "${HAL}/Inc/Legacy" "${CMSIS}/Include" "${DEVICE}/Include")
set(MCU -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard)
target_compile_options(telemetry-nucleo-h7s3 PRIVATE ${MCU} -Os -flto -g3
  -ffunction-sections -fdata-sections -fstack-usage -Wall -Wextra -Werror
  "$<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti;-fno-use-cxa-atexit;-fno-threadsafe-statics>")
target_link_options(telemetry-nucleo-h7s3 PRIVATE ${MCU} -flto -Os -static -nostartfiles -fstack-usage -save-temps=obj
  --specs=nano.specs --specs=nosys.specs "-T${CMAKE_CURRENT_LIST_DIR}/flash.ld"
  "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/telemetry-nucleo-h7s3.map"
  -Wl,--gc-sections -Wl,--print-memory-usage -Wl,--fatal-warnings)
set_property(TARGET telemetry-nucleo-h7s3 APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/flash.ld")
