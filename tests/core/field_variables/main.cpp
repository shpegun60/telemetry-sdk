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

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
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

	// The client sees types, names and rw - never how a Field is bound.
	constexpr auto variableBytes = ts::descriptor::packDescriptor<variableDescriptor>();
	constexpr auto getterBytes = ts::descriptor::packDescriptor<getterDescriptor>();
	check(variableBytes.size() == getterBytes.size() &&
	          std::memcmp(variableBytes.data(), getterBytes.data(), variableBytes.size()) == 0,
	      "variables and getters write the same descriptor bytes");

	std::printf("Field variables: %d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
