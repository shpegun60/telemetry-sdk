/*
 * @file Heating.hpp
 * @brief A class of a Qt program that uses its device with types.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * What stands between the `heating:begin` and `heating:end` markers is the
 * block of doc/user/DeviceTypes.md; tests/device_types/run.py fails when the
 * two differ.
 */
#ifndef TELEMETRY_EXAMPLES_DEVICE_TYPES_HEATING_HPP
#define TELEMETRY_EXAMPLES_DEVICE_TYPES_HEATING_HPP
#pragma once

#include <thermostat/Device.hpp>

#include <QtCore/QObject>
#include <QtCore/QString>

#include <functional>
#include <utility>

using telemetry::integration::qt::ConnectionSession;

// heating:begin
class Heating : public QObject {
public:
	Heating(ConnectionSession& session, std::function<void(QString)> say)
	    : device_(session), say_(std::move(say))
	{}

	// Says how warm it is.
	void look()
	{
		device_.room.Temperature.read(this, [this](const auto& now) {
			say_(now ? QString::number(now.value()) + " degC" : now.problem());
		});
	}

	// Reads the limit, adds half a degree and writes it back.
	void warmer()
	{
		device_.room.Limit.read(this, [this](const auto& now) {
			if (!now)
				return say_(now.problem());
			device_.room.Limit.write(this, now.value() + 0.5F, [this](const auto& answer) {
				say_(answer ? "done" : answer.problem());
			});
		});
	}

	// Asks the device to add two numbers: a Service, called with its struct.
	void add(int a, int b)
	{
		device_.system.Add.call(this, {a, b}, [this](const auto& sum) {
			say_(sum ? QString::number(sum.value().value) : sum.problem());
		});
	}

private:
	thermostat::Device device_;
	std::function<void(QString)> say_;
};

// heating:end
#endif
