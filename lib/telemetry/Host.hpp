/*
 * @file Host.hpp
 * @brief Everything a portable C++ host includes to talk to a device, without Qt.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Component `host` (CMake: find_package(Telemetry ... COMPONENTS host), then
 * link Telemetry::host): the async DeviceClient over the Encoded backend, the
 * DynamicClient with its ReadMany and Mixed Batch, the device's files, and
 * device-pushed values - the BasicListSubscriber, the Subscriber for a device
 * built before SDK 1.8.0, and a watch by paths. A Qt program
 * takes component qt_connection instead, whose ConnectionSession does all of
 * it on a Qt event loop.
 */
#ifndef TELEMETRY_HOST_HPP
#define TELEMETRY_HOST_HPP
#pragma once

#include <client/DeviceClient.hpp>
#include <integration/batch/Client.hpp>
#include <integration/dynamic/DynamicClient.hpp>
#include <integration/encoded/Backend.hpp>
#include <integration/encoded/ListSubscriber.hpp>
#include <integration/encoded/Subscriber.hpp>
#include <integration/files/Client.hpp>
#include <integration/read_many/Client.hpp>
#include <integration/read_many/Watch.hpp>

#endif // TELEMETRY_HOST_HPP
