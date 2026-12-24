// A class that knows nothing of telemetry, and every way to bind it. SHAPE is
// what follows the parameters of each function: nothing, as such a class is
// written, or noexcept where a build asks for it. MIT.
#ifndef TELEMETRY_TESTS_ORDINARY_CLASS_SHAPES_HPP
#define TELEMETRY_TESTS_ORDINARY_CLASS_SHAPES_HPP
#pragma once

#include <telemetry/Telemetry.hpp>
#include <cstdint>
#include <functional>

#ifndef SHAPE
#define SHAPE
#endif

namespace shapes {
namespace ts = telemetry;

struct Limits {
	float low;
	float high;
};

struct Status {
	float speed;
	std::uint32_t starts;
};

struct Query {
	std::uint32_t from;
};

class Motor {
public:
	float speed() const SHAPE
	{
		return speed_;
	}

	// Clamps what it is given, and tells nobody.
	void setSpeed(float next) SHAPE
	{
		speed_ = next < limits_.low ? limits_.low : next > limits_.high ? limits_.high : next;
		++starts_;
	}

	const Limits& limits() const SHAPE
	{
		return limits_;
	}

	void setLimits(const Limits& next) SHAPE
	{
		limits_ = next;
	}

	void stop() SHAPE
	{
		speed_ = 0;
	}

	void configure(const Limits& next) SHAPE
	{
		limits_ = next;
	}

	Status status() const SHAPE
	{
		return {speed_, starts_};
	}

	Status since(const Query& query) const SHAPE
	{
		return {speed_, starts_ - query.from};
	}

	void clear() SHAPE
	{
		starts_ = 0;
	}

private:
	float speed_ = 0;
	std::uint32_t starts_ = 0;
	Limits limits_{0, 3000};
};

inline Motor motor;
inline Motor other;
inline ts::OwnerSlot<Motor> late;

// Functions beside no class.
inline float level = 1;

inline float readLevel() SHAPE
{
	return level;
}

inline void setLevel(float next) SHAPE
{
	level = next;
}

inline ts::WriteResult tryLevel(float next) SHAPE
{
	if (next < 0)
		return ts::WriteResult::InvalidValue;
	level = next;
	return ts::WriteResult::Applied;
}

// A slot's signature is written with it, so it keeps its noexcept.
inline void setLater(float next) noexcept
{
	level = next;
}

inline ts::FunctionSlot<void(float) noexcept> laterSetter;

inline void resetLevel() SHAPE
{
	level = 1;
}

inline Status levelStatus() SHAPE
{
	return {level, 0};
}

// Objects with a call operator, borrowed.
inline auto readOther = [target = &other]() SHAPE -> float {
	return target->speed();
};
inline auto setOther = [target = &other](float next) SHAPE {
	target->setSpeed(next);
};
inline auto stopOther = [target = &other]() SHAPE {
	target->stop();
};
inline auto otherStatus = [target = &other]() SHAPE -> Status {
	return target->status();
};

// Variables with their hooks, and one under a guard.
inline float gain = 1;
inline float trim = 1;
inline unsigned recomputed = 0;

inline ts::WriteResult checkGain(const float& next) SHAPE
{
	return next > 0 ? ts::WriteResult::Applied : ts::WriteResult::InvalidValue;
}

inline void recompute(const float&) SHAPE
{
	++recomputed;
}

struct Guard {
	int depth = 0;
	unsigned taken = 0;

	void lock() SHAPE
	{
		++depth;
		++taken;
	}

	void unlock() SHAPE
	{
		--depth;
	}
};

inline Guard guard;
inline std::uint32_t samples = 5;

inline constexpr ts::Model model{
    ts::group("motor", ts::field<&Motor::speed, &Motor::setSpeed>("Speed", motor),
              ts::field<&Motor::limits, &Motor::setLimits>("Limits", motor),
              ts::command<&Motor::stop>("Stop", motor),
              ts::command<&Motor::configure>("Configure", motor),
              ts::service<&Motor::status>("Status", motor),
              ts::service<&Motor::since>("Since", motor),
              ts::service<&Motor::clear>("Clear", motor)),
    ts::group("kept", ts::setting<0, 100, &Motor::speed, &Motor::setSpeed>("Speed", other)),
    ts::group("late", ts::field<&Motor::speed, &Motor::setSpeed>("Speed", late),
              ts::command<&Motor::stop>("Stop", late), ts::service<&Motor::status>("Status", late)),
    ts::group("functions", ts::field<&readLevel, &setLevel>("Known"),
              ts::field("Pointer", &readLevel, &setLevel),
              ts::field("Checked", &readLevel, &tryLevel),
              ts::field("Slot", &readLevel, laterSetter), ts::command<&resetLevel>("Reset"),
              ts::command("ResetPointer", &resetLevel), ts::service<&levelStatus>("Status"),
              ts::service("StatusPointer", &levelStatus)),
    ts::group("callables",
              ts::field(
                  "Plain",
                  []() SHAPE -> float {
	                  return level;
                  },
                  [](float next) SHAPE {
	                  level = next;
                  }),
              ts::field("Capturing", readOther, setOther),
              ts::field("Wrapped", std::ref(readOther), std::ref(setOther)),
              ts::command("Reset",
                          []() SHAPE {
	                          level = 1;
                          }),
              ts::command("Stop", stopOther),
              ts::service("PlainStatus",
                          []() SHAPE -> Status {
	                          return {level, 1};
                          }),
              ts::service("CapturingStatus", otherStatus)),
    ts::group("variables", ts::field("Gain", gain).check(&checkGain).onWrite(&recompute),
              ts::field("Trim", trim, &checkGain, &recompute),
              ts::field("Samples", ts::guarded(samples, guard)))};
} // namespace shapes
#endif
