/*
 * A small device model: the pump that the device side serves and the generated
 * client is made from. Nothing here knows about sockets.
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
#ifndef TELEMETRY_EXAMPLES_STATIC_CLIENT_TCP_MODEL_HPP
#define TELEMETRY_EXAMPLES_STATIC_CLIENT_TCP_MODEL_HPP
#pragma once

#include <telemetry/Telemetry.hpp>

#include <array>
#include <cmath>
#include <cstdint>

namespace pump {
namespace ts = telemetry;

enum class Mode : std::uint8_t {
	Off,
	Manual,
	Auto
};

struct Settings {
	float setpointBar;
	std::uint16_t rampMs;
	Mode mode;
};

struct Status {
	float pressureBar;
	std::uint32_t runSeconds;
};

struct PrimeRequest {
	std::uint16_t durationMs;
};

struct SelfTestRequest {
	std::uint8_t level;
};

struct SelfTestReport {
	bool passed;
	std::uint16_t code;
	std::array<float, 3> phaseCurrentsA;
};

class Pump {
public:
	Settings settings() const noexcept
	{
		return settings_;
	}

	// The device refuses what it cannot run; the client sees InvalidValue.
	ts::WriteResult setSettings(const Settings& next) noexcept
	{
		if (!std::isfinite(next.setpointBar) || next.setpointBar < 0.0f || next.setpointBar > 16.0f)
			return ts::WriteResult::InvalidValue;
		settings_ = next;
		return ts::WriteResult::Applied;
	}

	Status status() const noexcept
	{
		return {settings_.setpointBar * 0.98f, runSeconds_};
	}

	ts::CommandResult prime(const PrimeRequest& request) noexcept
	{
		if (request.durationMs == 0 || request.durationMs > 10000)
			return ts::CommandResult::InvalidValue;
		primedMs_ = request.durationMs;
		return ts::CommandResult::Executed;
	}

	SelfTestReport selfTest(const SelfTestRequest& request) noexcept
	{
		return {request.level < 3,
		        static_cast<std::uint16_t>(0x100u + request.level),
		        {1.0f, 1.5f, 2.0f}};
	}

	std::uint16_t primedMs() const noexcept
	{
		return primedMs_;
	}

private:
	Settings settings_{4.0f, 500, Mode::Manual};
	std::uint32_t runSeconds_ = 42;
	std::uint16_t primedMs_ = 0;
};

inline Pump unit;
inline const std::uint32_t serial = 0x00C0FFEEu; // const: a read-only Field

inline constexpr auto branch = ts::group(
    "pump", ts::field<&Pump::settings, &Pump::setSettings>("Settings", unit),
    ts::field<&Pump::status>("Status", unit), ts::field("Serial", serial),
    ts::command<&Pump::prime>("Prime", unit), ts::service<&Pump::selfTest>("SelfTest", unit));

inline constexpr ts::Model model{branch};
} // namespace pump

#endif // TELEMETRY_EXAMPLES_STATIC_CLIENT_TCP_MODEL_HPP
