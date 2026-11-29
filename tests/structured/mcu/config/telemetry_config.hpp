/*
 * @file telemetry_config.hpp
 * @brief Keeps the MCU qualification fixture's type names off.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * The H7S fixture image and its host/ARM qualification builds publish the
 * fixture's descriptor v3.1 without type names, as the historical receipts
 * recorded it without them. This project file keeps names off while the SDK
 * default emits them;
 * mcu/run.py and mcu/h7s/run.py put this directory on the include path.
 */
#ifndef TELEMETRY_TESTS_MCU_CONFIG_HPP
#define TELEMETRY_TESTS_MCU_CONFIG_HPP
#pragma once

#define TELEMETRY_TYPE_NAMES 0

#endif
