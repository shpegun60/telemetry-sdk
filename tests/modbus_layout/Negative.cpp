/*
 * @file Negative.cpp
 * @brief Modbus maps that must not build, one per CASE, each with its own message.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * CASE=0 holds accepted forms and must build. Every other CASE is one wrong
 * map; run.py compiles it and expects the refusal named in its table.
 */
#include <telemetry/Telemetry.hpp>
#include <telemetry/modbus/Map.hpp>
#include <array>
#include <cstdint>

namespace ts = telemetry;
namespace mb = telemetry::modbus;

namespace bench {
struct Config {
	float gain = 1.0f;
	bool enabled = true;
};

inline Config config{};
inline float voltage = 0.0f;
inline float current = 0.0f;
inline bool relay = false;
inline std::array<std::int16_t, 4> taps{};

struct ScaleRequest {
	float value = 0.0f;
};

struct ScaleReply {
	float result = 0.0f;
};

struct Calls {
	ts::CommandResult reset() noexcept
	{
		return ts::CommandResult::Executed;
	}

	ts::ServiceResult<ScaleReply> scale(const ScaleRequest& request) noexcept
	{
		return ts::ServiceResult<ScaleReply>::success({request.value});
	}
};

inline Calls calls{};

inline constexpr ts::Model model{
    ts::group("power",
              ts::group("metrology", ts::field("Voltage", std::cref(voltage)),
                        ts::field("Current", current)),
              ts::field("Relay", relay)),
    ts::group("adc", ts::field("Config", config), ts::field("Taps", taps)),
    ts::group("control", ts::command<&Calls::reset>("Reset", calls),
              ts::service<&Calls::scale>("Scale", calls))};
} // namespace bench

#ifndef CASE
#define CASE 0
#endif

#if CASE == 0
inline constexpr auto accepted =
    mb::map<bench::model>(mb::only("power", "adc/Config"), mb::except("power/Relay"),
                          mb::pin("power/metrology/Voltage", 0xfffe),
                          mb::scaled("power/metrology/Current", 0.5, mb::Int32),
                          mb::wordOrder(mb::LowWordFirst), mb::unit(247));
inline constexpr auto taps = mb::map<bench::model>(mb::scaled("adc/Taps", 0.1, mb::Int16),
                                                   mb::readOnly(), mb::readOnlyAsHolding());
static_assert(accepted.count == 3 && taps.count == 5);
// A lock with a hole and a retired line, and none at all.
inline constexpr mb::LockEntry lines[] = {{"adc/Config", mb::Holding, 0x0040, 4},
                                          {"adc/Old", mb::Input, 0x0000, 2, mb::retired}};
inline constexpr auto lockedMap = mb::map<bench::model>(mb::lock(lines));
inline constexpr auto noLockMap = mb::map<bench::model>(mb::noLock());
static_assert(lockedMap.count == noLockMap.count);
// The calls alone (MB-1d), one pinned, one left out by its path.
inline constexpr auto callsMap =
    mb::map<bench::model>(mb::only("control"), mb::pin("control/Scale", 0x0100));
inline constexpr auto scaleOnly = mb::map<bench::model>(mb::only("control/Scale"));
static_assert(callsMap.count == 6 && callsMap.callCount == 2 && scaleOnly.callCount == 1 &&
              scaleOnly.count == 4);
// The vendor function code 43/14 names (MB-1e): printable ASCII, up to 64 characters.
inline constexpr auto vendorMap = mb::map<bench::model>(
    mb::vendor("example Corp. ~ 01234567890123456789012345678901234567890123456789"));
static_assert(vendorMap.vendor.size() == 64 && mb::map<bench::model>().vendor.empty());
#elif CASE == 1
inline constexpr auto refused = mb::map<bench::model>(mb::pin("power/metrology/Volts", 0x10));
#elif CASE == 2
inline constexpr auto refused = mb::map<bench::model>(mb::pin("adc/Config.gain", 0x10));
#elif CASE == 3
inline constexpr auto refused = mb::map<bench::model>(mb::scaled("adc/Taps[1]", 0.1, mb::Int16));
#elif CASE == 4
inline constexpr auto refused = mb::map<bench::model>(mb::pin("power/metrology/Voltage", 0x10),
                                                      mb::pin("adc/Taps", 0x11), mb::readOnly());
#elif CASE == 5
inline constexpr auto refused = mb::map<bench::model>(mb::pin("adc/Taps", 0xfffd));
#elif CASE == 6
inline constexpr auto refused = mb::map<bench::model>(mb::scaled("adc/Config", 0.1, mb::Int16));
#elif CASE == 7
inline constexpr auto refused = mb::map<bench::model>(mb::scaled("power/Relay", 1.0, mb::UInt16));
#elif CASE == 8
inline constexpr auto refused =
    mb::map<bench::model>(mb::scaled("power/metrology/Voltage", 0.0, mb::Int16));
#elif CASE == 9
inline constexpr auto refused =
    mb::map<bench::model>(mb::scaled("power/metrology/Voltage", -0.1, mb::Int16));
#elif CASE == 10
inline constexpr auto refused = mb::map<bench::model>(mb::pin("power/metrology/Voltage", 0x10),
                                                      mb::pin("power/metrology/Voltage", 0x20));
#elif CASE == 11
inline constexpr auto refused =
    mb::map<bench::model>(mb::wordOrder(mb::LowWordFirst), mb::wordOrder(mb::HighWordFirst));
#elif CASE == 12
inline constexpr auto refused =
    mb::map<bench::model>(mb::only("adc"), mb::pin("power/metrology/Voltage", 0x10));
#elif CASE == 13
inline constexpr auto refused = mb::map<bench::model>(mb::pin("power/metrology/Voltage", 0x10000));
#elif CASE == 14
inline constexpr auto refused = mb::map<bench::model>(mb::only("power/metro"));
#elif CASE == 15
inline constexpr auto refused = mb::map<bench::model>(mb::except("adc/Config.gain"));
#elif CASE == 16
inline constexpr auto refused = mb::map<bench::model>(mb::readOnly(), mb::readOnly());
#elif CASE == 17
// Two lines of the lock share an address.
inline constexpr mb::LockEntry lines[] = {{"adc/Config", mb::Holding, 0x0010, 4},
                                          {"adc/Taps", mb::Holding, 0x0012, 4}};
inline constexpr auto refused = mb::map<bench::model>(mb::lock(lines));
#elif CASE == 18
// A locked Field over a pinned one.
inline constexpr mb::LockEntry lines[] = {{"adc/Taps", mb::Holding, 0x0010, 4}};
inline constexpr auto refused =
    mb::map<bench::model>(mb::lock(lines), mb::pin("adc/Config", 0x0011));
#elif CASE == 19
// A line of no width.
inline constexpr mb::LockEntry lines[] = {{"adc/Taps", mb::Holding, 0x0010, 0}};
inline constexpr auto refused = mb::map<bench::model>(mb::lock(lines));
#elif CASE == 20
// A line past address 65535.
inline constexpr mb::LockEntry lines[] = {{"adc/Taps", mb::Holding, 0xfffe, 4}};
inline constexpr auto refused = mb::map<bench::model>(mb::lock(lines));
#elif CASE == 21
inline constexpr auto refused = mb::map<bench::model>(mb::noLock(), mb::noLock());
#elif CASE == 22
// A call has no value to scale.
inline constexpr auto refused = mb::map<bench::model>(mb::scaled("control/Scale", 0.1, mb::Int16));
#elif CASE == 23
// readOnly() leaves every call out, so a pin on one is outside the scope.
inline constexpr auto refused =
    mb::map<bench::model>(mb::readOnly(), mb::pin("control/Reset", 0x0010));
#elif CASE == 24
// Reset's call number fits at 0xffff, its status (two registers) does not.
inline constexpr auto refused = mb::map<bench::model>(mb::pin("control/Reset", 0xffff));
#elif CASE == 25
// Reset's call number over a pinned Field.
inline constexpr auto refused =
    mb::map<bench::model>(mb::pin("control/Reset", 0x0011), mb::pin("adc/Taps", 0x0010));
#elif CASE == 26
inline constexpr auto refused = mb::map<bench::model>(mb::only("control/Nope"));
#elif CASE == 27
// 65 characters.
inline constexpr auto refused = mb::map<bench::model>(
    mb::vendor("01234567890123456789012345678901234567890123456789012345678901234"));
#elif CASE == 28
// A tab is not printable.
inline constexpr auto refused = mb::map<bench::model>(mb::vendor("example\tCorp."));
#elif CASE == 29
inline constexpr auto refused = mb::map<bench::model>(mb::vendor(""), mb::vendor("example"));
#endif

int main()
{
	return 0;
}
