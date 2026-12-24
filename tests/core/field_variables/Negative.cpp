/*
 * @file Negative.cpp
 * @brief What field(name, variable) refuses at compile time, one case per CASE.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * run.py compiles CASE=0 (every accepted form, which must compile) and each
 * refused case, which must fail with its own message.
 */

#include <telemetry/Telemetry.hpp>

#include <array>
#include <cstdint>
#include <functional>

namespace ts = telemetry;

namespace negative {
struct Config {
	std::uint32_t rateHz;
	std::array<float, 2> gains;
};

struct Guard {
	void lock() noexcept
	{}

	void unlock() noexcept
	{}
};

struct ThrowingGuard {
	void lock()
	{}

	void unlock()
	{}
};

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

	bool changeSpeed(float next) noexcept
	{
		speed_ = next;
		return true;
	}

	Config config() const noexcept
	{
		return {};
	}

	void setConfig(const Config&) noexcept
	{}

private:
	float speed_ = 0;
};

inline Motor motor;
inline Config config{};
inline float gain = 0;
inline bool enabled = false;
inline const std::uint32_t serial = 1;
inline volatile std::uint32_t dmaWord = 0;
inline Guard guard;
inline ThrowingGuard throwingGuard;

inline ts::WriteResult check(const Config&) noexcept
{
	return ts::WriteResult::Applied;
}

inline void notify(const Config&) noexcept
{}

inline ts::WriteResult checkSerial(std::uint32_t) noexcept
{
	return ts::WriteResult::Applied;
}

inline bool wrongResult(const Config&) noexcept
{
	return true;
}

inline ts::WriteResult wrongArgument(std::uint16_t) noexcept
{
	return ts::WriteResult::Applied;
}

inline int wrongNotification(const Config&) noexcept
{
	return 0;
}

inline ts::WriteResult throwingCheck(const Config&)
{
	return ts::WriteResult::Applied;
}
} // namespace negative

using namespace negative;

#if CASE == 0
// Every accepted form.
inline constexpr ts::Model model{
    ts::group("accepted", ts::field("Config", config), ts::field("Checked", config, &check),
              ts::field("Notified", config, &check, &notify),
              ts::field("NotifiedOnly", config, nullptr, &notify), ts::field("Serial", serial),
              ts::field("ReadOnly", std::cref(config)), ts::field("Ref", std::ref(config)),
              ts::field("Guarded", ts::guarded(config, guard)),
              ts::field("GuardedChecked", ts::guarded(config, guard), &check),
              ts::field("GuardedReadOnly", ts::guarded(std::cref(config), guard)),
              ts::setting<100, 5000>("Setting", config.rateHz).unit("Hz").defaultValue(100).step(5),
              ts::setting<0.1f, 0.5f>("Fraction", gain), ts::setting<0, 1>("Gains", config.gains),
              ts::setting<0, 9>("SettingRef", std::ref(config.rateHz)),
              ts::setting<0, 9>("SettingGuarded", ts::guarded(config.rateHz, guard)),
              ts::setting<0, 0.5f, &Motor::speed, &Motor::setSpeed>("SettingMethods", motor)
                  .unit("V")
                  .defaultValue(0.1f)
                  .step(0.1f))};
static_assert(sizeof(model) > 0);
#elif CASE == 1
// A temporary would not outlive the Field.
inline constexpr auto refused = ts::field("Config", Config{});
#elif CASE == 2
// A volatile variable can be neither borrowed nor copied as a whole.
inline const auto refused = ts::field("Word", dmaWord);
#elif CASE == 3
// A check on a variable that cannot be written.
inline constexpr auto refused = ts::field("Serial", serial, &checkSerial);
#elif CASE == 4
// A notification on std::cref.
inline constexpr auto refused = ts::field("Config", std::cref(config), nullptr, &notify);
#elif CASE == 5
// A check must return WriteResult.
inline constexpr auto refused = ts::field("Config", config, &wrongResult);
#elif CASE == 6
// A check must take the variable's own type.
inline constexpr auto refused = ts::field("Rate", config.rateHz, &wrongArgument);
#elif CASE == 7
// A notification returns nothing.
inline constexpr auto refused = ts::field("Config", config, &check, &wrongNotification);
#elif CASE == 8
// Hooks are noexcept, as every endpoint callback is.
inline constexpr auto refused = ts::field("Config", config, &throwingCheck);
#elif CASE == 9
// A guard's lock() and unlock() are noexcept.
inline constexpr auto refused = ts::guarded(config, throwingGuard);
#elif CASE == 10
// guarded() binds a variable, not a temporary.
inline constexpr auto refused = ts::guarded(Config{}, guard);
#elif CASE == 11
// A setting is written, so its variable can be.
inline constexpr auto refused = ts::setting<0, 9>("Serial", serial);
#elif CASE == 12
// The bounds the wrong way round, in a Model that need not be constexpr.
inline const auto refused = ts::setting<9, 0>("Rate", config.rateHz);
#elif CASE == 13
// A bound the variable cannot hold, the same.
inline const auto refused = ts::setting<-1, 9>("Rate", config.rateHz);
#elif CASE == 14
// A bool has no range.
inline constexpr auto refused = ts::setting<0, 1>("Enabled", enabled);
#elif CASE == 15
// A second range would show the client other limits than the device keeps.
inline constexpr auto refused = ts::setting<0, 9>("Rate", config.rateHz).range(0, 5);
#elif CASE == 16
// The range is the check.
inline constexpr auto refused = ts::setting<0, 9>("Rate", config.rateHz).check(&checkSerial);
#elif CASE == 17
// A temporary would not outlive the Field.
inline constexpr auto refused = ts::setting<0, 9>("Rate", std::uint32_t{5});
#elif CASE == 18
// The range is written first in every form.
inline constexpr auto refused = ts::setting<&Motor::speed, &Motor::setSpeed, 0, 9>("Speed", motor);
#elif CASE == 19
// A setter's answer is WriteResult or nothing, behind a range too.
inline constexpr auto refused =
    ts::setting<0, 9, &Motor::speed, &Motor::changeSpeed>("Speed", motor);
#elif CASE == 20
// A struct has no range.
inline constexpr auto refused =
    ts::setting<0, 9, &Motor::config, &Motor::setConfig>("Config", motor);
#elif CASE == 21
// A second range on a setter's setting.
inline constexpr auto refused =
    ts::setting<0, 9, &Motor::speed, &Motor::setSpeed>("Speed", motor).range(0, 5);
#elif CASE == 22
// Another check belongs in the setter.
inline constexpr auto refused =
    ts::setting<0, 9, &Motor::speed, &Motor::setSpeed>("Speed", motor).check(&checkSerial);
#elif CASE == 23
// The bounds the wrong way round.
inline const auto refused = ts::setting<9, 0, &Motor::speed, &Motor::setSpeed>("Speed", motor);
#else
#error "Unknown CASE"
#endif
