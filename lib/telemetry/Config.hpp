/*
 * @file Config.hpp
 * @brief Every project-wide SDK switch with its default, in one file.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A project sets a switch in its own telemetry_config.hpp, found on the
 * include path like lwipopts.h or FreeRTOSConfig.h; copy it from
 * telemetry_config_template.hpp beside this file, which shows every switch.
 * The file is optional: without it every default below applies. Each default is #ifndef-guarded,
 * so a compile definition (-D, CMake or CubeIDE symbols) still works; setting
 * one switch both ways is the project's error and the compiler reports the
 * redefinition. Every value joins the structured ABI tag, unless its comment
 * says otherwise, so translation units built with different settings fail to
 * link where compiled SDK code is linked. A unit whose include path misses
 * telemetry_config.hpp silently takes the defaults.
 */
// Not TELEMETRY_CONFIG_HPP: an editor gives that guard to a new telemetry_config.hpp,
// and with the same one here the project's file would be skipped without a word.
#ifndef TELEMETRY_LIB_CONFIG_HPP
#define TELEMETRY_LIB_CONFIG_HPP
#pragma once

#if __has_include(<telemetry_config.hpp>)
#include <telemetry_config.hpp>
#endif

// One setting for every translation unit in an executable. Zero forces all
// value/request/result payload objects through caller-owned Workspace.
// This is a payload-object budget, not the total call-chain stack bound.
#ifndef TELEMETRY_STRUCTURED_LOCAL_BYTES
#define TELEMETRY_STRUCTURED_LOCAL_BYTES 32
#endif

// 1 emits the optional name of every enum and struct; 0 compiles no name
// into the image, and the descriptor is still v3.1, without names. Hosts
// always read names; this switch only decides what a device emits.
#ifndef TELEMETRY_TYPE_NAMES
#define TELEMETRY_TYPE_NAMES 1
#endif

// 1 emits the ranges, units, defaults, steps and decimals an application writes
// (the attributes of a value); 0 compiles none of them into the image. Nothing
// is emitted that the application did not write. What a person is asked before a
// Command, .ask(), is no limit of a value: it is emitted whatever this is.
#ifndef TELEMETRY_VALUE_LIMITS
#define TELEMETRY_VALUE_LIMITS 1
#endif

// 1 builds the Modbus map a project declares (telemetry::modbus::map, the
// Server, /telemetry/modbus.bin); 0 makes every map empty and the Server a
// stub that answers nothing, and DeviceServer lists no modbus.bin, so the
// application can skip port 502 (telemetry::modbus::enabled). Nothing is
// built unless a map is declared (doc/ModbusMap.md).
#ifndef TELEMETRY_MODBUS
#define TELEMETRY_MODBUS 1
#endif

// Run at the start of each call that belongs to the one owner loop and never
// to an interrupt: a Server's receive() and receiveFrame() (and so a
// DeviceServer's) and a SubscriptionEndpoint's pump(). They run getters and
// encode replies - unbounded work, and a deadlock with a guard's mutex, in an
// interrupt. Empty by default: no code and no bytes. A project may check
// where it runs, for example with FreeRTOS:
//   #define TELEMETRY_ASSERT_OWNER() configASSERT(xPortIsInsideInterrupt() == pdFALSE)
// Define it in telemetry_config.hpp, so every translation unit sees the same
// one. It is code at the call, not a setting of compiled data: no ABI tag.
#ifndef TELEMETRY_ASSERT_OWNER
#define TELEMETRY_ASSERT_OWNER() ((void)0)
#endif

// 1 asks every function the application binds to be noexcept: a getter, a
// setter, a check, a notification, a Command, a Service, a guard's lock() and
// unlock(). 0 takes each as it is written. The SDK calls them from noexcept
// code either way, so an exception that leaves one ends the program
// (std::terminate). Asked for where exceptions are on, because there the word
// is the only sign that somebody thought of it; not where they are off, where
// nothing can be thrown and the word would only have to be typed. A Model
// built for the board and for a host test sets 0 for the test, or says
// noexcept. It decides what compiles and no compiled data: no ABI tag.
#ifndef TELEMETRY_REQUIRE_NOEXCEPT
#ifdef __cpp_exceptions
#define TELEMETRY_REQUIRE_NOEXCEPT 1
#else
#define TELEMETRY_REQUIRE_NOEXCEPT 0
#endif
#endif

#if TELEMETRY_REQUIRE_NOEXCEPT != 0 && TELEMETRY_REQUIRE_NOEXCEPT != 1
#error "TELEMETRY_REQUIRE_NOEXCEPT must be 0 or 1"
#endif

#if TELEMETRY_TYPE_NAMES != 0 && TELEMETRY_TYPE_NAMES != 1
#error "TELEMETRY_TYPE_NAMES must be 0 or 1"
#endif

#if TELEMETRY_VALUE_LIMITS != 0 && TELEMETRY_VALUE_LIMITS != 1
#error "TELEMETRY_VALUE_LIMITS must be 0 or 1"
#endif

#if TELEMETRY_MODBUS != 0 && TELEMETRY_MODBUS != 1
#error "TELEMETRY_MODBUS must be 0 or 1"
#endif

#endif
