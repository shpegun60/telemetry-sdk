/*
 * @file main.cpp
 * @brief Fields bound straight to variables: reads, writes, hooks, guards, paths and bytes.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * field(name, variable) reads the variable through a const reference and
 * assigns a write to it; a const variable or std::cref gives a read-only
 * Field; a check before and a notification after the assignment; guarded()
 * copies and assigns under the application's guard. The program checks the
 * native API, the runtime entries a Model dispatches through, a member read
 * by path, and that a Model of variable Fields writes the same descriptor
 * bytes as the same Model of getters and setters: a client never sees how a
 * Field is bound. It prints "Field variables: N checks, 0 failures".
 */

#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <type_traits>

namespace ts = telemetry;

namespace adc {
enum class Mode : std::uint8_t {
	Idle,
	Run
};

struct Config {
	std::uint32_t rateHz;
	Mode mode;
	bool enabled;
	std::array<float, 2> gains;
};

struct Samples {
	std::array<std::int16_t, 4> raw;
	std::uint32_t sequence;
};

// A guard that counts, and stands in for an interrupt: the moment it is let
// go the sequence moves on, so a copy that was not taken under it shows.
struct Guard {
	unsigned locks = 0;
	unsigned unlocks = 0;
	bool held = false;
	std::uint32_t* sequence = nullptr;

	void lock() noexcept
	{
		++locks;
		held = true;
	}

	void unlock() noexcept
	{
		++unlocks;
		held = false;
		if (sequence)
			++*sequence;
	}
};

inline Config config{1000, Mode::Idle, true, {1.0f, 2.0f}};
inline const std::uint32_t serial = 77;
inline std::int32_t offset = -5;
inline float status = 1.5f;
inline std::uint16_t limit = 10;
inline Samples samples{{1, 2, 3, 4}, 100};
inline Guard guard;

inline unsigned recomputed = 0;
inline std::uint32_t lastRate = 0;
inline unsigned limitsSeen = 0;

inline ts::WriteResult checkConfig(const Config& value) noexcept
{
	return value.rateHz != 0 && value.rateHz <= 10000 ? ts::WriteResult::Applied
	                                                  : ts::WriteResult::InvalidValue;
}

inline void recompute(const Config& value) noexcept
{
	++recomputed;
	lastRate = value.rateHz;
}

inline void limitApplied(std::uint16_t) noexcept
{
	++limitsSeen;
}

// The same Fields through getters and setters, for the descriptor comparison.
inline const Config& getConfig() noexcept
{
	return config;
}

inline ts::WriteResult setConfig(const Config& value) noexcept
{
	config = value;
	return ts::WriteResult::Applied;
}

inline const std::uint32_t& getSerial() noexcept
{
	return serial;
}

inline const std::int32_t& getOffset() noexcept
{
	return offset;
}

inline ts::WriteResult setOffset(std::int32_t value) noexcept
{
	offset = value;
	return ts::WriteResult::Applied;
}

inline const float& getStatus() noexcept
{
	return status;
}

inline const std::uint16_t& getLimit() noexcept
{
	return limit;
}

inline ts::WriteResult setLimit(std::uint16_t value) noexcept
{
	limit = value;
	return ts::WriteResult::Applied;
}

inline Samples getSamples() noexcept
{
	return samples;
}

inline ts::WriteResult setSamples(const Samples& value) noexcept
{
	samples = value;
	return ts::WriteResult::Applied;
}
} // namespace adc

inline constexpr ts::Model model{
    ts::group("adc", ts::field("Config", adc::config, &adc::checkConfig, &adc::recompute),
              ts::field("Serial", adc::serial), ts::field("Offset", adc::offset),
              ts::field("Status", std::cref(adc::status)),
              ts::field("Limit", std::ref(adc::limit), nullptr, &adc::limitApplied),
              ts::field("Samples", ts::guarded(adc::samples, adc::guard)))};

// Numbers kept within a range that is written once. 0.1 is not a float: as an
// upper bound it lies below 0.1f, so the bound has to be compared as a float.
namespace kept {
inline float gain = 0.05f;
inline double fine = 0.05;
inline std::uint32_t period = 500;
inline std::uint64_t big = 1;
inline std::array<std::int16_t, 3> taps{};
inline std::uint16_t shared = 5;
inline adc::Guard guard;
inline int notified = 0;

inline void gainWritten(const float&) noexcept
{
	++notified;
}
} // namespace kept

inline constexpr ts::Model settings{ts::group(
    "kept",
    ts::setting<-0.1, 0.1>("Gain", kept::gain)
        .unit("V")
        .defaultValue(0)
        .onWrite(&kept::gainWritten),
    ts::setting<-0.1f, 0.1f>("GainF", kept::gain), ts::setting<0, 0.1>("Fine", kept::fine),
    ts::setting<100, 5000>("Period", kept::period).unit("ms").step(100),
    ts::setting<1, 0xffffffffffffffffu>("Big", kept::big),
    ts::setting<-512, 511>("Taps", kept::taps),
    ts::setting<1, 9>("Shared", ts::guarded(kept::shared, kept::guard)))};

// The same range in front of a setter of the application's: a class that knows
// nothing of it, functions, objects with a call operator and a slot.
namespace driven {
using Trims = std::array<std::int16_t, 2>;

class Motor {
public:
	int calls = 0;

	float speed() const noexcept
	{
		return speed_;
	}

	void setSpeed(float next) noexcept
	{
		++calls;
		speed_ = next;
	}

	// Refuses for a reason of its own, inside the range too.
	ts::WriteResult trySpeed(const float& next) noexcept
	{
		++calls;
		if (next == 7)
			return ts::WriteResult::Busy;
		speed_ = next;
		return ts::WriteResult::Applied;
	}

	const Trims& trims() const noexcept
	{
		return trims_;
	}

	void setTrims(const Trims& next) noexcept
	{
		++calls;
		trims_ = next;
	}

private:
	float speed_ = 5;
	Trims trims_{};
};

inline Motor motor;
inline Motor spare;
inline ts::OwnerSlot<Motor> late;
inline float level = 5;
inline int calls = 0;

inline float getLevel() noexcept
{
	return level;
}

inline void setLevel(float next) noexcept
{
	++calls;
	level = next;
}

inline ts::FunctionSlot<void(float) noexcept> slot;
inline auto writer = [target = &level](float next) noexcept {
	++calls;
	*target = next;
};
} // namespace driven

inline constexpr ts::Model setters{ts::group(
    "driven",
    ts::setting<0, 10, &driven::Motor::speed, &driven::Motor::setSpeed>("Speed", driven::motor)
        .unit("V")
        .defaultValue(5),
    ts::setting<0.f, 10.f, &driven::Motor::speed, &driven::Motor::trySpeed>("Tried", driven::motor),
    ts::setting<0, 10, &driven::Motor::speed, &driven::Motor::setSpeed>("Late", driven::late),
    ts::setting<0, 10, &driven::getLevel, &driven::setLevel>("Known"),
    ts::setting<0, 10>("Pointer", &driven::getLevel, &driven::setLevel),
    ts::setting<0, 10>("Slot", &driven::getLevel, driven::slot),
    ts::setting<0, 10>("Capturing", &driven::getLevel, driven::writer),
    ts::setting<0, 10>(
        "Lambda",
        []() noexcept {
	        return driven::level;
        },
        [](float next) noexcept {
	        driven::setLevel(next);
        }),
    ts::setting<-5, 5, &driven::Motor::trims, &driven::Motor::setTrims>("Trims", driven::motor),
    ts::field<&driven::Motor::speed, &driven::Motor::setSpeed>("Shown", driven::motor)
        .range(0, 10))};

inline constexpr ts::Model bound{ts::group(
    "adc", ts::field<&adc::getConfig, &adc::setConfig>("Config"),
    ts::field<&adc::getSerial>("Serial"), ts::field<&adc::getOffset, &adc::setOffset>("Offset"),
    ts::field<&adc::getStatus>("Status"), ts::field<&adc::getLimit, &adc::setLimit>("Limit"),
    ts::field<&adc::getSamples, &adc::setSamples>("Samples"))};

inline constexpr ts::descriptor::Descriptor variableDescriptor{model};
inline constexpr ts::descriptor::Descriptor getterDescriptor{bound};
inline constexpr auto configHandle = ts::endpoint<model, "adc/Config">;
inline constexpr auto rateHandle = ts::endpoint<model, "adc/Config.rateHz">;

// The kinds the factory makes, at compile time.
using ConfigField = decltype(ts::field("Config", adc::config));
using SerialField = decltype(ts::field("Serial", adc::serial));
using StatusField = decltype(ts::field("Status", std::cref(adc::status)));
using SamplesField = decltype(ts::field("Samples", ts::guarded(adc::samples, adc::guard)));
using ReadOnlySamples =
    decltype(ts::field("Samples", ts::guarded(std::cref(adc::samples), adc::guard)));
static_assert(ConfigField::borrowsValue && ConfigField::writable);
static_assert(std::is_same_v<ConfigField::Value, adc::Config>);
static_assert(SerialField::borrowsValue && !SerialField::writable);
static_assert(StatusField::borrowsValue && !StatusField::writable);
static_assert(!SamplesField::borrowsValue && SamplesField::writable);
static_assert(!ReadOnlySamples::borrowsValue && !ReadOnlySamples::writable);
static_assert(std::is_same_v<ConfigField::ReadResult, ts::BorrowedValue<adc::Config>>);
static_assert(std::is_same_v<SamplesField::ReadResult, std::optional<adc::Samples>>);
// A plain variable Field costs a pointer for its getter and one for its setter.
static_assert(sizeof(ConfigField) <= 3 * sizeof(void*));
// The check and the notification as options are the positional ones, in either
// order (API-2 (13)).
using PositionalConfig =
    decltype(ts::field("Config", adc::config, &adc::checkConfig, &adc::recompute));
static_assert(std::is_same_v<PositionalConfig, decltype(ts::field("Config", adc::config)
                                                            .check(&adc::checkConfig)
                                                            .onWrite(&adc::recompute))>);
static_assert(std::is_same_v<PositionalConfig, decltype(ts::field("Config", adc::config)
                                                            .onWrite(&adc::recompute)
                                                            .check(&adc::checkConfig))>);
static_assert(
    std::is_same_v<decltype(ts::field("Limit", std::ref(adc::limit), nullptr, &adc::limitApplied)),
                   decltype(ts::field("Limit", std::ref(adc::limit)).onWrite(&adc::limitApplied))>);
static_assert(std::is_same_v<decltype(ts::field("Config", adc::config, &adc::checkConfig)),
                             decltype(ts::field("Config", adc::config).check(&adc::checkConfig))>);

static int checks = 0;
static int failures = 0;

static void check(bool condition, const char* what)
{
	++checks;
	if (!condition) {
		++failures;
		std::printf("FAIL %s\n", what);
	}
}

static bool sameBytes(const adc::Samples& a, const adc::Samples& b)
{
	return a.raw == b.raw && a.sequence == b.sequence;
}

// One setting of 0 to 10 behind a setter that counts its calls: taken inside,
// refused outside before the setter is called, by path and through bytes.
template<const auto& model, ts::EndpointPath path>
bool keepsZeroToTen(const int& calls, ts::Workspace& workspace)
{
	constexpr auto endpoint = ts::endpoint<model, path>;
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float infinity = std::numeric_limits<float>::infinity();
	const auto view = model.view();
	const auto encoded = [&](float value) {
		std::array<std::byte, 4> bytes{};
		std::memcpy(bytes.data(), &value, sizeof value);
		const auto result = view.fields.writeEncoded(endpoint.id, bytes, workspace);
		return result.dispatch == ts::DispatchStatus::Ok ? result.endpointStatus
		                                                 : ts::WriteResult::NotFound;
	};
	bool ok = true;
	for (const float value : {0.0f, 9.0f, 10.0f}) {
		const int before = calls;
		ok = ok && endpoint.write(value) == ts::WriteResult::Applied && *endpoint.read() == value &&
		     encoded(value) == ts::WriteResult::Applied && calls == before + 2;
	}
	const int before = calls;
	for (const float value : {99.0f, -1.0f, std::nextafter(10.0f, 11.0f), nan, infinity, -infinity})
		ok = ok && endpoint.write(value) == ts::WriteResult::InvalidValue &&
		     encoded(value) == ts::WriteResult::InvalidValue;
	return ok && calls == before && *endpoint.read() == 10.0f;
}

int main()
{
	// Read: the variable itself, through a const reference - no copy.
	const auto configField = ts::field("Config", adc::config);
	const auto view = configField.read();
	check(view.hasValue() && view.valueOrNull() == &adc::config,
	      "a variable Field borrows the variable");
	adc::config.rateHz = 1200;
	check(view->rateHz == 1200, "a borrowed read sees the variable as it is now");
	check(configField.readAs<adc::Config>().value().rateHz == 1200, "readAs copies on request");

	// The chained Field checks, assigns and notifies as the positional one.
	{
		constexpr auto chained =
		    ts::field("Config", adc::config).check(&adc::checkConfig).onWrite(&adc::recompute);
		const auto saved = adc::config;
		const auto seen = adc::recomputed;
		check(chained.write(adc::Config{0, adc::Mode::Run, true, {1.0f, 1.0f}}) ==
		              ts::WriteResult::InvalidValue &&
		          adc::config.rateHz == saved.rateHz && adc::recomputed == seen,
		      "a chained check refuses and leaves the variable as it was");
		check(chained.write(adc::Config{750, adc::Mode::Run, true, {1.0f, 1.0f}}) ==
		              ts::WriteResult::Applied &&
		          adc::config.rateHz == 750 && adc::recomputed == seen + 1 && adc::lastRate == 750,
		      "a chained Field: checked, assigned, then notified with the value held");
		adc::config = saved;
		adc::recomputed = seen;
	}

	// Write: an assignment; with a check that refuses, nothing changes.
	check(configField.write(adc::Config{2000, adc::Mode::Run, false, {3.0f, 4.0f}}) ==
	              ts::WriteResult::Applied &&
	          adc::config.rateHz == 2000 && adc::config.mode == adc::Mode::Run &&
	          !adc::config.enabled && adc::config.gains[1] == 4.0f,
	      "a write assigns the variable");
	check(configHandle.write(adc::Config{3000, adc::Mode::Idle, true, {5.0f, 6.0f}}) ==
	              ts::WriteResult::Applied &&
	          adc::config.rateHz == 3000 && adc::recomputed == 1 && adc::lastRate == 3000,
	      "the Model's Config: checked, assigned, then notified with the value held");
	check(configHandle.write(adc::Config{20000, adc::Mode::Run, false, {0.0f, 0.0f}}) ==
	              ts::WriteResult::InvalidValue &&
	          adc::config.rateHz == 3000 && adc::config.mode == adc::Mode::Idle &&
	          adc::recomputed == 1,
	      "a value the check refuses leaves the variable as it was and notifies no one");
	check(ts::read<model, "adc/Config.rateHz">() == std::uint32_t{3000} &&
	          rateHandle.read() == std::uint32_t{3000},
	      "a member by path, from the variable");
	check(ts::read<model, "adc/Config.gains[1]">() == 6.0f,
	      "an element by path, from the variable");

	// Read-only: a const variable, and std::cref of a non-const one.
	check(ts::read<model, "adc/Serial">().valueOrNull() == &adc::serial,
	      "a const variable is read in place");
	const auto statusField = ts::field("Status", std::cref(adc::status));
	check(statusField.write(2.5f) == ts::WriteResult::ReadOnly && adc::status == 1.5f,
	      "std::cref gives a read-only Field");
	adc::status = 2.0f;
	check(*statusField.read() == 2.0f, "std::cref still reads the variable as it is now");

	// A notification without a check (nullptr), on std::ref.
	check(ts::write<model, "adc/Limit">(std::uint16_t{12}) == ts::WriteResult::Applied &&
	          adc::limit == 12 && adc::limitsSeen == 1,
	      "std::ref with nullptr for the check: assigned, then notified");
	check(ts::write<model, "adc/Offset">(std::int32_t{7}) == ts::WriteResult::Applied &&
	          adc::offset == 7,
	      "a plain writable variable");

	// Guarded: one coherent copy under the guard, and the assignment under it.
	adc::guard.sequence = &adc::samples.sequence;
	const auto copy = ts::read<model, "adc/Samples">();
	check(copy.has_value() && copy->sequence == 100 && adc::samples.sequence == 101,
	      "a guarded read copies before the guard is let go");
	check(adc::guard.locks == 1 && adc::guard.unlocks == 1 && !adc::guard.held,
	      "one lock and one unlock per read");
	check(ts::read<model, "adc/Samples.raw[2]">() == std::int16_t{3} && adc::guard.locks == 2,
	      "a member of a guarded Field: one copy under the guard");
	adc::guard.sequence = nullptr;
	const adc::Samples written{{9, 8, 7, 6}, 500};
	check(ts::write<model, "adc/Samples">(written) == ts::WriteResult::Applied &&
	          sameBytes(adc::samples, written) && adc::guard.locks == 3 && adc::guard.unlocks == 3,
	      "a guarded write assigns under the guard");
	const auto readOnlySamples =
	    ts::field("Samples", ts::guarded(std::cref(adc::samples), adc::guard));
	check(readOnlySamples.write(adc::Samples{}) == ts::WriteResult::ReadOnly &&
	          sameBytes(adc::samples, written),
	      "guarded(std::cref(...)) is read-only");

	// The runtime entries: what a server dispatches through.
	const auto modelView = model.view();
	std::array<std::byte, 256> scratch{};
	ts::Workspace workspace{scratch};
	std::array<std::byte, 64> out{};
	const auto rate = modelView.fields.readEncoded(ts::idOf<model, "adc/Config">(), out, workspace);
	std::uint32_t wireRate = 0;
	std::memcpy(&wireRate, out.data(), sizeof wireRate);
	check(rate.dispatch == ts::DispatchStatus::Ok && wireRate == 3000,
	      "the encoded read of a variable Field");
	std::array<std::byte, 4> offsetBytes{};
	const std::int32_t newOffset = -42;
	std::memcpy(offsetBytes.data(), &newOffset, sizeof newOffset);
	const auto offsetWrite =
	    modelView.fields.writeEncoded(ts::idOf<model, "adc/Offset">(), offsetBytes, workspace);
	check(offsetWrite.dispatch == ts::DispatchStatus::Ok &&
	          offsetWrite.endpointStatus == ts::WriteResult::Applied && adc::offset == -42,
	      "the encoded write of a variable Field");
	const auto serialWrite =
	    modelView.fields.writeEncoded(ts::idOf<model, "adc/Serial">(), offsetBytes, workspace);
	check(serialWrite.endpointStatus == ts::WriteResult::ReadOnly && adc::serial == 77,
	      "the encoded write of a const variable is ReadOnly");
	const auto guardedRead =
	    modelView.fields.readEncoded(ts::idOf<model, "adc/Samples">(), out, workspace);
	std::int16_t first = 0;
	std::memcpy(&first, out.data(), sizeof first);
	check(guardedRead.dispatch == ts::DispatchStatus::Ok && first == 9 && adc::guard.locks == 4,
	      "the encoded read of a guarded Field copies under the guard");
	std::array<std::byte, 64> badConfig{};
	const auto refused = modelView.fields.writeEncoded(
	    ts::idOf<model, "adc/Config">(), std::span{badConfig.data(), rate.written}, workspace);
	check(refused.dispatch == ts::DispatchStatus::Ok &&
	          refused.endpointStatus == ts::WriteResult::InvalidValue && adc::config.rateHz == 3000,
	      "the encoded write runs the check");

	// setting<low, high>(): the client is shown the range and the device keeps it.
	constexpr float up = 0.1f;
	const float above = std::nextafter(up, 1.0f);
	const float nan = std::numeric_limits<float>::quiet_NaN();
	check(ts::write<settings, "kept/Gain">(up) == ts::WriteResult::Applied && kept::gain == up &&
	          ts::write<settings, "kept/Gain">(-up) == ts::WriteResult::Applied &&
	          kept::gain == -up && kept::notified == 2,
	      "0.1 as a bound of a float takes 0.1f itself, at both ends");
	check(ts::write<settings, "kept/GainF">(up) == ts::WriteResult::Applied && kept::gain == up,
	      "0.1f as a bound of a float does the same");
	check(ts::write<settings, "kept/Gain">(above) == ts::WriteResult::InvalidValue &&
	          ts::write<settings, "kept/Gain">(-above) == ts::WriteResult::InvalidValue &&
	          ts::write<settings, "kept/GainF">(above) == ts::WriteResult::InvalidValue,
	      "the next float outside is refused, at both ends");
	check(ts::write<settings, "kept/Gain">(nan) == ts::WriteResult::InvalidValue &&
	          ts::write<settings, "kept/Gain">(std::numeric_limits<float>::infinity()) ==
	              ts::WriteResult::InvalidValue &&
	          kept::gain == up && kept::notified == 2,
	      "NaN and infinity are refused; the variable stays and no one is notified");
	check(ts::write<settings, "kept/Fine">(0.1) == ts::WriteResult::Applied &&
	          ts::write<settings, "kept/Fine">(std::nextafter(0.1, 1.0)) ==
	              ts::WriteResult::InvalidValue &&
	          kept::fine == 0.1,
	      "a double keeps its own 0.1");
	check(ts::write<settings, "kept/Period">(std::uint32_t{100}) == ts::WriteResult::Applied &&
	          ts::write<settings, "kept/Period">(std::uint32_t{5000}) == ts::WriteResult::Applied &&
	          ts::write<settings, "kept/Period">(std::uint32_t{99}) ==
	              ts::WriteResult::InvalidValue &&
	          ts::write<settings, "kept/Period">(std::uint32_t{5001}) ==
	              ts::WriteResult::InvalidValue &&
	          kept::period == 5000,
	      "an integer: both bounds are taken, one past either is not");
	check(ts::write<settings, "kept/Big">(std::numeric_limits<std::uint64_t>::max()) ==
	              ts::WriteResult::Applied &&
	          ts::write<settings, "kept/Big">(std::uint64_t{0}) == ts::WriteResult::InvalidValue &&
	          kept::big == std::numeric_limits<std::uint64_t>::max(),
	      "a 64-bit bound past the largest double");
	using Taps = std::array<std::int16_t, 3>;
	check(ts::write<settings, "kept/Taps">(Taps{-512, 0, 511}) == ts::WriteResult::Applied &&
	          ts::write<settings, "kept/Taps">(Taps{0, 0, 512}) == ts::WriteResult::InvalidValue &&
	          ts::write<settings, "kept/Taps">(Taps{-513, 0, 0}) == ts::WriteResult::InvalidValue &&
	          kept::taps == Taps{-512, 0, 511},
	      "one element outside refuses the whole array");
	check(ts::write<settings, "kept/Shared">(std::uint16_t{10}) == ts::WriteResult::InvalidValue &&
	          kept::guard.locks == 0 &&
	          ts::write<settings, "kept/Shared">(std::uint16_t{9}) == ts::WriteResult::Applied &&
	          kept::guard.locks == 1 && kept::shared == 9,
	      "a guarded setting is checked before the guard is taken");
	std::array<std::byte, 4> gainBytes{};
	std::memcpy(gainBytes.data(), &above, sizeof above);
	const auto settingsView = settings.view();
	const auto outside =
	    settingsView.fields.writeEncoded(ts::idOf<settings, "kept/Gain">(), gainBytes, workspace);
	check(outside.dispatch == ts::DispatchStatus::Ok &&
	          outside.endpointStatus == ts::WriteResult::InvalidValue && kept::gain == up,
	      "the encoded write is refused the same way");
	constexpr auto shown = ts::setting<-0.1, 0.1>("Gain", kept::gain).unit("V");
	constexpr auto ranged = ts::field("Gain", kept::gain).range(-0.1f, 0.1f).unit("V");
	check(std::ranges::equal(shown.limitArea(), ranged.limitArea()) &&
	          shown.limitArea().empty() == (TELEMETRY_VALUE_LIMITS == 0),
	      "the client is told the range as range() tells it");

	// The same in front of a setter: outside the range it is not called.
	check(keepsZeroToTen<setters, "driven/Speed">(driven::motor.calls, workspace),
	      "a void method behind a setting is not called outside the range");
	driven::slot.bind(&driven::setLevel);
	check(keepsZeroToTen<setters, "driven/Known">(driven::calls, workspace) &&
	          keepsZeroToTen<setters, "driven/Pointer">(driven::calls, workspace) &&
	          keepsZeroToTen<setters, "driven/Slot">(driven::calls, workspace) &&
	          keepsZeroToTen<setters, "driven/Capturing">(driven::calls, workspace) &&
	          keepsZeroToTen<setters, "driven/Lambda">(driven::calls, workspace),
	      "nor is a function, a slot or an object with a call operator");
	int before = driven::motor.calls;
	check(keepsZeroToTen<setters, "driven/Tried">(driven::motor.calls, workspace) &&
	          ts::write<setters, "driven/Tried">(7.0f) == ts::WriteResult::Busy &&
	          driven::motor.calls == before + 7 && driven::motor.speed() == 10.0f,
	      "a setter that answers still refuses for reasons of its own");
	check(ts::write<setters, "driven/Late">(5.0f) == ts::WriteResult::Unavailable &&
	          ts::write<setters, "driven/Late">(99.0f) == ts::WriteResult::Unavailable,
	      "an empty owner slot is Unavailable whatever the value");
	driven::late.bind(driven::spare);
	check(keepsZeroToTen<setters, "driven/Late">(driven::spare.calls, workspace) &&
	          driven::spare.calls == 6,
	      "and keeps the range once the owner is there");
	before = driven::motor.calls;
	check(ts::write<setters, "driven/Trims">(driven::Trims{-5, 5}) == ts::WriteResult::Applied &&
	          ts::write<setters, "driven/Trims">(driven::Trims{0, 6}) ==
	              ts::WriteResult::InvalidValue &&
	          driven::motor.calls == before + 1 && driven::motor.trims() == driven::Trims{-5, 5},
	      "one element outside keeps an array from its setter");
	check(ts::write<setters, "driven/Shown">(99.0f) == ts::WriteResult::Applied &&
	          driven::motor.speed() == 99.0f,
	      "range() alone keeps nothing: the setter gets 99 and the client is told Applied");
	constexpr auto keeps =
	    ts::setting<0, 10, &driven::Motor::speed, &driven::Motor::setSpeed>("S", driven::motor);
	constexpr auto shows =
	    ts::field<&driven::Motor::speed, &driven::Motor::setSpeed>("S", driven::motor).range(0, 10);
	check(std::ranges::equal(keeps.limitArea(), shows.limitArea()) &&
	          keeps.writeAs(99) == ts::WriteResult::InvalidValue &&
	          keeps.writeAs(9) == ts::WriteResult::Applied && driven::motor.speed() == 9.0f &&
	          sizeof(keeps) == sizeof(shows),
	      "a setter's range is told as range() tells it and costs no storage");

	// The client sees types, names and rw - never how a Field is bound.
	constexpr auto variableBytes = ts::descriptor::packDescriptor<variableDescriptor>();
	constexpr auto getterBytes = ts::descriptor::packDescriptor<getterDescriptor>();
	check(variableBytes.size() == getterBytes.size() &&
	          std::memcmp(variableBytes.data(), getterBytes.data(), variableBytes.size()) == 0,
	      "variables and getters write the same descriptor bytes");

	std::printf("Field variables: %d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
