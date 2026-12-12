/*
 * @file Bench.hpp
 * @brief The Model and the two Modbus maps the server checks and the TCP host share.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * Every kind of Field Modbus carries, with getters and setters that count
 * their calls and setters that answer Busy or InvalidValue; a plain map and
 * one with two scaled Fields, the low word first, unit 7 and a vendor.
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
    mb::wordOrder(mb::LowWordFirst), mb::unit(7), mb::vendor("Bench Vendor"));

// Commands and Services on the map (MB-1d): a Command without a request, one
// whose request has a range, and a Service whose answer the request decides.
struct MoveRequest {
	std::uint16_t speed = 0;
	std::int16_t steps = 0;
};

struct MulRequest {
	std::int32_t value = 0;
	std::uint16_t factor = 1;
};

struct MulReply {
	std::int32_t result = 0;
	bool overflow = false;
};
} // namespace bench

template<>
struct telemetry::reflection::TypeReflection<bench::MoveRequest> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("speed", 0, 1000));
};

namespace bench {
struct Calls {
	unsigned resets = 0, moves = 0, muls = 0;
	MoveRequest lastMove{};
	ts::CommandResult moveAnswer = ts::CommandResult::Executed;

	ts::CommandResult reset() noexcept
	{
		++resets;
		return ts::CommandResult::Executed;
	}

	ts::CommandResult move(const MoveRequest& request) noexcept
	{
		++moves;
		lastMove = request;
		return moveAnswer;
	}

	// factor 0 is an invalid argument, 99 busy, 98 a failure.
	ts::ServiceResult<MulReply> mul(const MulRequest& request) noexcept
	{
		++muls;
		if (request.factor == 0)
			return ts::ServiceResult<MulReply>::failure(ts::ServiceStatus::InvalidArgument);
		if (request.factor == 99)
			return ts::ServiceResult<MulReply>::failure(ts::ServiceStatus::Busy);
		if (request.factor == 98)
			return ts::ServiceResult<MulReply>::failure(ts::ServiceStatus::Failed);
		return ts::ServiceResult<MulReply>::success({request.value * request.factor, false});
	}
};

inline Calls calls{};
inline std::uint16_t limit = 500;

inline constexpr ts::Model callModel{
    ts::group("drive", ts::field("Limit", limit)),
    ts::group("control", ts::command<&Calls::reset>("Reset", calls),
              ts::command<&Calls::move>("Move", calls), ts::service<&Calls::mul>("Mul", calls))};

// holding: Limit 0x0000, Reset's call 0x0001, Move's request 0x0002 (2) and
// call 0x0004, Mul's request 0x0005 (3) and call 0x0008; input: Reset's
// status 0x0000 (2), Move's 0x0002 (2), Mul's response 0x0004 (3) and status 0x0007 (2).
inline constexpr auto callMap = mb::map<callModel>();
// Mul pinned at 0x4000 with read-only values as holding registers: its
// request, call number, response and status one after another from the pin.
inline constexpr auto callHolding =
    mb::map<callModel>(mb::pin("control/Mul", 0x4000), mb::readOnlyAsHolding());
inline constexpr auto callReadOnly = mb::map<callModel>(mb::readOnly());
inline constexpr auto callScoped = mb::map<callModel>(mb::except("control/Move"));
// The lock keeps Mul's four parts; Move's request and call number are not
// adjacent in it, so Move takes new addresses and both its lines stay holes.
inline constexpr mb::LockEntry callLock[] = {
    {"control/Mul#request", mb::Holding, 0x0100, 3},  {"control/Mul#call", mb::Holding, 0x0103, 1},
    {"control/Mul#response", mb::Input, 0x0100, 3},   {"control/Mul#status", mb::Input, 0x0103, 2},
    {"control/Move#request", mb::Holding, 0x0200, 2}, {"control/Move#call", mb::Holding, 0x0210, 1},
};
inline constexpr auto callLocked = mb::map<callModel>(mb::lock(callLock));
} // namespace bench

#endif // TELEMETRY_TESTS_MODBUS_SERVER_BENCH_HPP
