/*
 * @file Arm.cpp
 * @brief Cortex-M7 roots: a member read by path from a variable Field is a plain load.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Compiled, never run. run.py disassembles each pair and requires the same
 * instructions and the same relocations: reading one member of a 1 KiB
 * struct by path - from a Field bound to the variable, and from a const T&
 * getter - is the member's own load, no copy of the struct; a write through
 * a plain variable Field is the assignment itself. A control pair that
 * differs must be told apart, so the comparison is not vacuous.
 */

#include <telemetry/Telemetry.hpp>

#include <array>
#include <cstdint>

namespace ts = telemetry;

namespace arm {
struct Config {
	std::uint32_t rateHz;
	std::array<float, 250> gains;
	std::uint32_t sequence;
};

inline Config config{};
inline std::int32_t offset = 0;
inline float gain = 0;

inline const Config& getConfig() noexcept
{
	return config;
}

class Motor {
public:
	float speed() const noexcept
	{
		return speed_;
	}

	void setSpeed(float next) noexcept
	{
		speed_ = next;
	}

private:
	float speed_ = 0;
};

inline Motor motor;

inline constexpr ts::Model variables{
    ts::group("adc", ts::field("Config", config), ts::field("Offset", offset),
              ts::setting<0.1f, 5.0f>("Gain", gain),
              ts::setting<0.0f, 10.0f, &Motor::speed, &Motor::setSpeed>("Speed", motor))};
inline constexpr ts::Model getters{ts::group("adc", ts::field<&getConfig>("Config"))};
} // namespace arm

#define ROOT extern "C" __attribute__((noinline, used))

ROOT std::uint32_t rate_direct() noexcept
{
	return arm::config.rateHz;
}

ROOT std::uint32_t rate_variable() noexcept
{
	return *ts::read<arm::variables, "adc/Config.rateHz">();
}

ROOT std::uint32_t rate_getter() noexcept
{
	return *ts::read<arm::getters, "adc/Config.rateHz">();
}

ROOT float gain_direct() noexcept
{
	return arm::config.gains[200];
}

ROOT float gain_variable() noexcept
{
	return *ts::read<arm::variables, "adc/Config.gains[200]">();
}

ROOT std::uint32_t sequence_direct() noexcept
{
	return arm::config.sequence;
}

ROOT std::uint32_t sequence_variable() noexcept
{
	return *ts::read<arm::variables, "adc/Config.sequence">();
}

ROOT ts::WriteResult offset_direct(std::int32_t value) noexcept
{
	arm::offset = value;
	return ts::WriteResult::Applied;
}

ROOT ts::WriteResult offset_variable(std::int32_t value) noexcept
{
	return ts::write<arm::variables, "adc/Offset">(value);
}

ROOT ts::WriteResult gain_by_hand(float value) noexcept
{
	if (!(value >= 0.1f && value <= 5.0f))
		return ts::WriteResult::InvalidValue;
	arm::gain = value;
	return ts::WriteResult::Applied;
}

ROOT ts::WriteResult speed_by_hand(float value) noexcept
{
	if (!(value >= 0.0f && value <= 10.0f))
		return ts::WriteResult::InvalidValue;
	arm::motor.setSpeed(value);
	return ts::WriteResult::Applied;
}

ROOT ts::WriteResult speed_setting(float value) noexcept
{
	return ts::write<arm::variables, "adc/Speed">(value);
}

ROOT ts::WriteResult gain_setting(float value) noexcept
{
	return ts::write<arm::variables, "adc/Gain">(value);
}
