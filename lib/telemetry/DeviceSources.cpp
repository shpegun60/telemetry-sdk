/*
 * @file DeviceSources.cpp
 * @brief Every SDK source a device on DeviceServer needs, as one file for builds without CMake.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Add this one file to an STM32CubeIDE (or any non-CMake) project beside
 * <telemetry/Device.hpp>, instead of listing the sources one by one and
 * finding a missing one by its link error. Section garbage collection
 * (-ffunction-sections -fdata-sections -Wl,--gc-sections) leaves out what the
 * device does not use. A CMake project links Telemetry::device and does not
 * compile this file.
 */
#include "abi/StructuredAbi.cpp"
#include "encoded/Batch.cpp"
#include "encoded/ReadMany.cpp"
#include "model/Adapter.cpp"
#include "../integration/encoded/BatchDispatcher.cpp"
#include "../integration/encoded/Dispatcher.cpp"
#include "../integration/encoded/ReadManyDispatcher.cpp"
#include "../integration/telemetry/v3/detail/Values.cpp"
#include "../resource/protocol/Protocol.cpp"
