/*
 * @file Bench.hpp
 * @brief The Model and the two Modbus maps the server checks and the TCP host share.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * Every kind of Field Modbus carries, with getters and setters that count
 * their calls and setters that answer Busy or InvalidValue; a plain map and
 * one with two scaled Fields, the low word first and unit 7.
 */
#ifndef TELEMETRY_TESTS_MODBUS_SERVER_BENCH_HPP
#define TELEMETRY_TESTS_MODBUS_SERVER_BENCH_HPP
#pragma once

#include <telemetry/Telemetry.hpp>
#include <integration/modbus/Server.hpp>
#include <array>
#include <cstdint>

namespace ts = telemetry;
namespace mb = telemetry::modbus;

namespace bench {
enum class State : std::uint16_t {
	Idle,
	Run,
	Fault
};

struct Inner {
	std::int16_t trim = -3;
	bool armed = false;
};

struct Config {
	float gain = 1.5f;
	std::uint16_t mode = 0x1234;
	bool enabled = true;
	std::int32_t offset = -2;
	Inner inner{};
};

} // namespace bench

// VL-1 ranges the server holds a written value to: a member's and a Field's.
template<>
struct telemetry::reflection::TypeReflection<bench::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("mode", 0, 100));
};

namespace bench {
struct Owner {
	Config config{};
	unsigned reads = 0, writes = 0;
	ts::WriteResult answer = ts::WriteResult::Applied;

	Config read() noexcept
	{
		++reads;
		return config;
	}

	ts::WriteResult write(const Config& value) noexcept
	{
		++writes;
		if (answer == ts::WriteResult::Applied)
			config = value;
		return answer;
	}
};

inline Owner owner{};
inline Owner busy{.answer = ts::WriteResult::Busy};
inline Owner refusing{.answer = ts::WriteResult::InvalidValue};
inline float voltage = 230.5f;
inline float current = 1.5f;
inline double energy = 1.0 / 3.0;
inline bool relay = false;
inline bool alarm = true;
inline std::array<std::int16_t, 4> taps{1, 3, -5, 7};
inline std::uint64_t counter = 0x0102030405060708ull;
inline State state = State::Run;
inline std::uint8_t level = 3;
inline std::int8_t trimByte = -1;

inline constexpr ts::Model model{
    ts::group("power",
              ts::group("metrology", ts::field("Voltage", std::cref(voltage)),
                        ts::field("Current", current), ts::field("Energy", std::cref(energy))),
              ts::field("Relay", relay), ts::field("Alarm", std::cref(alarm))),
    ts::group("adc", ts::field<&Owner::read, &Owner::write>("Config", owner),
              ts::field("Taps", taps), ts::field("Counter", counter), ts::field("State", state),
              ts::field("Level", level).range(0, 50), ts::field("Tiny", trimByte),
              ts::field<&Owner::read, &Owner::write>("Busy", busy),
              ts::field<&Owner::read, &Owner::write>("Refuse", refusing))};

// holding: Current 0x0000 (2), Config 0x0002 (8), Taps 0x000a (4), Counter 0x000e (4),
// State 0x0012, Level 0x0013, Tiny 0x0014, Busy 0x0015 (8), Refuse 0x001d (8);
// input: Voltage 0x0000 (2), Energy 0x0002 (4); coil: Relay; discrete: Alarm.
inline constexpr auto plain = mb::map<model>();
inline constexpr auto shaped = mb::map<model>(
    mb::scaled("power/metrology/Current", 0.01, mb::UInt16), mb::scaled("adc/Taps", 0.5, mb::Int16),
    mb::wordOrder(mb::LowWordFirst), mb::unit(7));
} // namespace bench

#endif // TELEMETRY_TESTS_MODBUS_SERVER_BENCH_HPP
