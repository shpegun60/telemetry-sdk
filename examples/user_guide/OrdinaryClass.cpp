/*
 * An ordinary class, bound as it is.
 *
 * Motor knows nothing of telemetry: no base class, no result type, no noexcept.
 * One group beside it names what a client may reach.
 *
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */

// Firmware is built without exceptions and needs no such line. A build with
// them asks for noexcept on every bound function; 0 takes a class as it is, and
// an exception that leaves it then ends the program.
#define TELEMETRY_REQUIRE_NOEXCEPT 0
#include <telemetry/Telemetry.hpp>
#include <algorithm>
#include <cassert>

class Motor {
public:
	float speed() const
	{
		return speed_;
	}

	void setSpeed(float next)
	{
		speed_ = std::clamp(next, 0.0f, 3000.0f);
	}

	void stop()
	{
		speed_ = 0.0f;
	}

private:
	float speed_ = 0.0f;
};

inline Motor motor;

namespace ts = telemetry;
inline constexpr ts::Model model{
    ts::group("motor", ts::field<&Motor::speed, &Motor::setSpeed>("Speed", motor),
              ts::command<&Motor::stop>("Stop", motor))};
inline constexpr auto speed = ts::endpoint<model, "motor/Speed">;
inline constexpr auto stop = ts::endpoint<model, "motor/Stop">;

int main()
{
	// setSpeed() returns nothing, so a write is Applied; a read shows what it kept.
	assert(speed.write(5000.0f) == ts::WriteResult::Applied);
	assert(speed.read() == 3000.0f);
	assert(stop.call() == ts::CommandResult::Executed);
	assert(motor.speed() == 0.0f);
}
