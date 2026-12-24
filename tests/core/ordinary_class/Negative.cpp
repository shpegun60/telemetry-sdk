// What stays refused, one case per CASE, and what is refused only where noexcept
// is asked for (CASE 20 and on). run.py holds the message of each. MIT.
#include <telemetry/Telemetry.hpp>
#include <cstdint>

namespace ts = telemetry;

namespace refused {
struct Limits {
	float low;
	float high;
};

struct Motor {
	float speed() const noexcept
	{
		return value;
	}

	const float* place() const noexcept
	{
		return &value;
	}

	float speedOf(int) const noexcept
	{
		return value;
	}

	void setSpeed(float next) noexcept
	{
		value = next;
	}

	bool trySpeed(float next) noexcept
	{
		value = next;
		return true;
	}

	void setRpm(int next) noexcept
	{
		value = float(next);
	}

	void setBoth(float next, bool) noexcept
	{
		value = next;
	}

	bool stop() noexcept
	{
		return true;
	}

	void stopAt(float next) noexcept
	{
		value = next;
	}

	void finish() && noexcept
	{}

	void watched() volatile noexcept
	{}

	// The same without the word.
	float plainSpeed() const
	{
		return value;
	}

	void setPlain(float next)
	{
		value = next;
	}

	void plainStop()
	{
		value = 0;
	}

	Limits plainLimits() const
	{
		return {0, value};
	}

	float value = 0;
};

inline Motor motor;
inline const Motor frozen{};
inline ts::OwnerSlot<Motor> late;
inline float level = 0;

inline float readLevel()
{
	return level;
}

inline void setLevel(float next)
{
	level = next;
}

inline ts::WriteResult checkLevel(float)
{
	return ts::WriteResult::Applied;
}

inline void silentCheck(float) noexcept
{}

struct Reader {
	Motor* target;

	float operator()() const
	{
		return target->value;
	}
};

inline Reader reader{&motor};

struct Mutex {
	void take() noexcept
	{}

	void give() noexcept
	{}
};

inline Mutex mutex;

struct PlainGuard {
	void lock()
	{}

	void unlock()
	{}
};

inline PlainGuard plainGuard;
} // namespace refused

using namespace refused;

#if CASE == 0
auto accepted = ts::group("m", ts::field<&Motor::speed, &Motor::setSpeed>("Speed", motor),
                          ts::field("Level", level).onWrite(&silentCheck));
#elif CASE == 1
auto bad = ts::field<&Motor::speed, &Motor::trySpeed>("Speed", motor);
#elif CASE == 2
auto bad = ts::field<&Motor::speed, &Motor::setRpm>("Speed", motor);
#elif CASE == 3
auto bad = ts::field("Level", level).check(&silentCheck);
#elif CASE == 4
auto bad = ts::command<&Motor::stop>("Stop", motor);
#elif CASE == 5
auto bad = ts::field<&Motor::speed, &Motor::setSpeed>("Speed", frozen);
#elif CASE == 6
auto bad = ts::field<&Motor::place>("Speed", motor);
#elif CASE == 7
auto bad = ts::field<&Motor::speed, &Motor::setBoth>("Speed", motor);
#elif CASE == 8
auto bad = ts::command<&Motor::stopAt>("Stop", motor);
#elif CASE == 9
auto bad = ts::field("Level", ts::guarded(level, mutex));
#elif CASE == 10
auto bad = ts::field<&Motor::speedOf>("Speed", motor);
#elif CASE == 11
auto bad = ts::command<&Motor::finish>("Finish", motor);
#elif CASE == 12
auto bad = ts::command<&Motor::watched>("Watched", motor);
#elif CASE == 13
auto bad = ts::service<&Motor::speed>("Speed", motor);

#elif CASE == 20
auto bad = ts::field<&Motor::plainSpeed>("Speed", motor);
#elif CASE == 21
auto bad = ts::field<&Motor::speed, &Motor::setPlain>("Speed", motor);
#elif CASE == 22
auto bad = ts::field<&readLevel, &setLevel>("Level");
#elif CASE == 23
auto bad = ts::field("Level", &readLevel, &setLevel);
#elif CASE == 24
auto bad = ts::command("Reset", [] {
	level = 0;
});
#elif CASE == 25
auto bad = ts::field("Speed", reader);
#elif CASE == 26
auto bad = ts::field<&Motor::plainSpeed, &Motor::setPlain>("Speed", late);
#elif CASE == 27
auto bad = ts::field("Level", level).check(&checkLevel);
#elif CASE == 28
auto bad = ts::field("Level", level).onWrite(&setLevel);
#elif CASE == 29
auto bad = ts::command<&Motor::plainStop>("Stop", motor);
#elif CASE == 30
auto bad = ts::service<&Motor::plainLimits>("Limits", motor);
#elif CASE == 31
auto bad = ts::field("Level", ts::guarded(level, plainGuard));
#elif CASE == 32
auto bad = ts::setting<0, 9, &Motor::speed, &Motor::setPlain>("Speed", motor);
#else
#error "No such case"
#endif
