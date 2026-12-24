/**
 * @file telemetry_config.hpp
 * @brief The project's Telemetry switches for this firmware; every line is optional.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * lib/telemetry/Config.hpp includes this file when the compiler finds it on
 * the include path (CMakeLists.txt adds this directory for every source of
 * the image), then gives each switch not set here its default. Set a switch
 * here or with -D, not both: the compiler reports the redefinition. Every
 * translation unit of the image must see the same values; the structured ABI
 * tag turns a mismatch into a link error where compiled SDK sources are
 * linked, as they are here.
 *
 * This demonstration keeps every default, so all six switches below are
 * comments. A project of your own starts from
 * lib/telemetry/telemetry_config_template.hpp, which holds the same six.
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TELEMETRY_CONFIG_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TELEMETRY_CONFIG_HPP
#pragma once

// 1 asks every bound function to be noexcept. This firmware is built without
// exceptions, where the default is 0: a function is taken as it is written.
// #define TELEMETRY_REQUIRE_NOEXCEPT 0

// Type names in the descriptor (v3.1). With the default 1 the Inspector shows
// "enum nucleo_demo::Mode" and "struct nucleo_demo::Probe"; the names are the
// innermost namespace and the type's own name, taken from the code, and a
// TypeReflection<T> specialisation can replace or remove one. 0 leaves every
// name out: the descriptor is still v3.1, only without names, and the packed
// descriptor is 90 bytes smaller.
// #define TELEMETRY_TYPE_NAMES 1

// Ranges, units, steps and defaults for the client. 0 leaves them out of the
// image; setting<low, high>() still refuses what is outside its range.
// #define TELEMETRY_VALUE_LIMITS 1

// The Modbus map a project declares. This firmware declares none, so nothing
// is built with 1 either.
// #define TELEMETRY_MODBUS 1

// The payload-object budget in bytes: a value, request or result object up to
// this size may live locally, a larger one goes through the caller's
// Workspace; 0 sends every one through it.
// #define TELEMETRY_STRUCTURED_LOCAL_BYTES 32

// Runs at the start of each call that belongs to the main loop and never to an
// interrupt; empty by default. A project may put a check of its own here.
// #define TELEMETRY_ASSERT_OWNER() ((void)0)

#endif
