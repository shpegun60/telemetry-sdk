/*
 * @file Device.hpp
 * @brief Everything a device includes to serve telemetry: the Model, its descriptor, the server and pushes.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Component `device` (CMake: find_package(Telemetry ... COMPONENTS device),
 * then link Telemetry::device). Without CMake - an STM32CubeIDE project -
 * add the include roots lib, lib/boost_pfr/include and lib/magic_enum, and
 * the one source lib/telemetry/DeviceSources.cpp, which compiles every SDK
 * source this needs. A device then types two namespaces: telemetry for its
 * Model and telemetry::integration::tcp for its DeviceServer, over a TCP
 * stream or over whole frames (COBS on a UART).
 */
#ifndef TELEMETRY_DEVICE_HPP
#define TELEMETRY_DEVICE_HPP
#pragma once

#include <integration/encoded/Subscription.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>

#endif // TELEMETRY_DEVICE_HPP
