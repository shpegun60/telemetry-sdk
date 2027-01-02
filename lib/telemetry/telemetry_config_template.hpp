/*
 * @file telemetry_config_template.hpp
 * @brief Every switch of the SDK with its default: copy it as telemetry_config.hpp.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * 1. Copy this file into your project under the name telemetry_config.hpp.
 * 2. Put its folder on the include path of the whole program, the SDK's own
 *    sources included. A unit that does not find it silently takes the defaults.
 * 3. Uncomment and change what you need. Set a switch here or with -D, not both.
 *
 * Every value below is the default, so a line left as a comment changes nothing.
 * Each switch in full: Config.hpp, in this folder. The SDK never includes the template.
 */
#ifndef TELEMETRY_PROJECT_CONFIG_HPP
#define TELEMETRY_PROJECT_CONFIG_HPP
#pragma once

// 1 asks every bound function to be noexcept, 0 takes it without. Exceptions off: 0 by default.
// #define TELEMETRY_REQUIRE_NOEXCEPT 1

// 1 sends the names of enums and structs in the descriptor, 0 leaves them out of the image.
// #define TELEMETRY_TYPE_NAMES 1

// 1 sends ranges, units, steps, decimals and defaults to the client, 0 leaves them out of the image.
// What is asked before a Command, .ask(), is sent either way.
// #define TELEMETRY_VALUE_LIMITS 1

// 1 builds the Modbus map a project declares, 0 builds none.
// #define TELEMETRY_MODBUS 1

// The largest value, request or result in bytes kept in a local object; a larger one uses Workspace.
// #define TELEMETRY_STRUCTURED_LOCAL_BYTES 32

// Runs where a call belongs to the owner loop: a place to check that it is not in an interrupt.
// #define TELEMETRY_ASSERT_OWNER() ((void)0)

#endif
