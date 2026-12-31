/* bench/MyDevice.hpp on the board's real server and COBS link, HAL faked. MIT.
 *
 * Its figures against theory: the spectrum of a sine with known harmonics and of
 * a square, the waves, the motor from start to trip and back, and every value the
 * device has to refuse. */
#include "Client.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace {
namespace ts = telemetry;
using namespace my_device;
constexpr const auto& device = nucleo_demo::model;
using ts::CommandResult;
using ts::ServiceStatus;
using ts::WriteResult;
constexpr float nan = std::numeric_limits<float>::quiet_NaN();

// The loop of main.cpp for so many milliseconds, a pass each.
void run(std::uint32_t milliseconds)
{
	for (std::uint32_t i = 0; i < milliseconds; ++i) {
		++fake::tick;
		nucleo_demo::poll(fake::tick);
	}
}

// A value by its path; one that is bound to an object comes wrapped, and has to be there.
template<ts::EndpointPath Path>
auto get()
{
	const auto value = ts::read<device, Path>();
	if constexpr (requires { *value; }) {
		CHECK(bool(value));
		return *value;
	} else {
		return value;
	}
}

bool near(double value, double expected, double tolerance)
{
	return std::abs(value - expected) <= tolerance;
}

// A client finds it all: the names, what they declare, and an array read over the link.
void served(Client& client)
{
	client.connect(1);
	CHECK(client.schema.endpoints(ts::descriptor::Category::Field).size() >= 40);
	for (const auto* path : {"board/BlinkPeriod", "waves/Sine", "grid/PhaseA", "scope/Samples",
	                         "scope/spectrum/Lines", "motor/Speed", "types/Matrix"})
		(void)client.field(path);
	for (const auto* path :
	     {"board/ToggleLamp", "motor/Start", "motor/Stop", "motor/Trip", "motor/Reset"})
		(void)client.command(path);
	CHECK(client.schema.findEndpoint("motor/SpeedWindow"));
	const auto speed = client.schema.limits("motor/Speed");
	CHECK(speed && speed.value.unit == "rpm" && speed.value.hasRange());
	const auto setpoint = client.schema.limits("motor/Setpoint");
	CHECK(setpoint && !setpoint.value.defaultValue.empty());
	run(500);
	CHECK(client.read<decltype(my_device::samples)>("scope/Samples") == my_device::samples);
	CHECK(client.read<decltype(my_device::spectrum)>("scope/spectrum/Lines") ==
	      my_device::spectrum);
	CHECK(client.read<std::uint32_t>("scope/spectrum/Frames") == my_device::frames);
	CHECK(client.write("waves/Period", 61.0f) == WriteResult::InvalidValue);
	CHECK(client.write("waves/Period", 20.0f) == WriteResult::Applied);
	CHECK(client.write("waves/Period", 10.0f) == WriteResult::Applied);
	CHECK(client.write("scope/spectrum/Distortion", 1.0f) == WriteResult::ReadOnly);
	CHECK(client.call("motor/Stop") == CommandResult::Executed);
}

// The signal repeats every frameTurns lines: line 4 is the frequency itself, 12 the third harmonic.
float order(int harmonic)
{
	return my_device::spectrum[harmonic * frameTurns];
}

// The largest line that should hold nothing.
float between()
{
	float most = 0;
	for (int line = 0; line < spectrumLines; ++line)
		if (line == 0 || line % frameTurns != 0)
			most = std::max(most, my_device::spectrum[line]);
	return most;
}

void spectra()
{
	// A sine of 325 V with 8, 5, 3 and 1 % of the 3rd, 5th, 7th and 11th harmonic.
	Signal signal{};
	signal.Noise = 0;
	CHECK((ts::write<device, "scope/Signal">(signal)) == WriteResult::Applied);
	run(500);
	CHECK(near(order(1), 325, 0.05) && near(order(3), 26, 0.05) && near(order(5), 16.25, 0.05) &&
	      near(order(7), 9.75, 0.05) && near(order(11), 3.25, 0.05));
	CHECK(order(2) < 0.05f && order(9) < 0.05f && between() < 0.05f);
	CHECK(near(get<"scope/spectrum/Distortion">(), std::sqrt(64 + 25 + 9 + 1), 0.02));
	CHECK(get<"scope/SampleRate">() == 3200.0f && get<"scope/spectrum/LineSpacing">() == 12.5f);

	// A square of 64 samples a turn: odd harmonics only, 4 / (64 sin(pi k / 64)) of the
	// amplitude, which for the first ones is the 4 / (pi k) of a drawn square.
	CHECK((ts::write<device, "scope/Harmonics">(Harmonics{0, 0, 0, 0})) == WriteResult::Applied);
	signal.Form = Shape::Square;
	CHECK((ts::write<device, "scope/Signal">(signal)) == WriteResult::Applied);
	run(500);
	double others = 0;
	const auto odd = [](int k) {
		return 325 * 4 / (64 * std::sin(std::numbers::pi * k / 64));
	};
	for (int k = 1; k * frameTurns < spectrumLines; ++k) {
		CHECK(near(order(k), k % 2 ? odd(k) : 0, 0.1));
		others += k > 1 && k % 2 ? odd(k) * odd(k) : 0;
	}
	CHECK(near(odd(1), 325 * 4 / std::numbers::pi, 0.5) && between() < 0.05f);
	CHECK(near(get<"scope/spectrum/Distortion">(), 100 * std::sqrt(others) / odd(1), 0.1));

	// Another frequency moves the axis, not the lines.
	signal.Frequency = 400;
	CHECK((ts::write<device, "scope/Signal">(signal)) == WriteResult::Applied);
	run(500);
	CHECK(get<"scope/spectrum/LineSpacing">() == 100.0f && near(order(1), odd(1), 0.1));

	// Noise alone: small everywhere, and never past its limit in a sample.
	CHECK((ts::write<device, "scope/Signal">(Signal{0, 50, 50, Shape::Sine})) ==
	      WriteResult::Applied);
	run(500);
	const auto [low, high] = std::ranges::minmax(my_device::samples);
	CHECK(low >= -50 && high <= 50 && high > 25 && low < -25);
	CHECK(*std::ranges::max_element(my_device::spectrum) < 20);

	// No shape has a mean; a frame that is nothing else shows it in line 0, once.
	my_device::samples.fill(100);
	my_device::makeSpectrum();
	CHECK(near(my_device::spectrum[0], 100, 0.05) &&
	      *std::ranges::max_element(my_device::spectrum.begin() + 1, my_device::spectrum.end()) <
	          0.05f);

	const auto frames = my_device::frames;
	run(1000);
	CHECK(my_device::frames - frames >= 4 && my_device::frames - frames <= 6);
}

void waves()
{
	// A quarter of the ten seconds: the sine and the triangle at the top.
	const auto at = [](std::uint32_t milliseconds) {
		fake::tick = 1'000'000 + milliseconds;
	};
	at(2500);
	CHECK(near(wave<Shape::Sine>(), 100, 0.01) && near(wave<Shape::Triangle>(), 100, 0.01) &&
	      wave<Shape::Square>() == 100 && near(wave<Shape::Sawtooth>(), 50, 0.01));
	at(7500);
	CHECK(near(wave<Shape::Sine>(), -100, 0.01) && near(wave<Shape::Triangle>(), -100, 0.01) &&
	      wave<Shape::Square>() == -100 && near(wave<Shape::Sawtooth>(), -50, 0.01));
	// After 40 days a step of a millisecond is still a step.
	fake::tick = 3'456'000'000u;
	const float before = wave<Shape::Sawtooth>();
	++fake::tick;
	CHECK(near(wave<Shape::Sawtooth>() - before, 0.02, 0.001));
	fake::tick = 1'000'000;
	for (int i = 0; i < 1000; ++i) {
		++fake::tick;
		CHECK(std::abs(noisy() - wave<Shape::Sine>()) <= 8.01f);
		const auto power = my_device::power();
		CHECK(power.Factor > 0.8f && power.Factor < 1 && power.Active < power.Apparent);
	}
	run(60'000);
	CHECK(get<"waves/Walk">() >= -100 && get<"waves/Walk">() <= 100);
}

MotorState state()
{
	return get<"motor/State">();
}

float speed()
{
	return get<"motor/Speed">();
}

void motorStates()
{
	CHECK(state() == MotorState::Stopped && speed() == 0);
	CHECK((ts::write<device, "motor/Setpoint">(1500.0f)) == WriteResult::Applied);
	CHECK((ts::write<device, "motor/Ramp">(500.0f)) == WriteResult::Applied);
	CHECK((ts::call<device, "motor/Start">()) == CommandResult::Executed);
	run(1000);
	// Half a second of slack: the motor steps ten times a second.
	CHECK(state() == MotorState::Starting && near(speed(), 500, 51));
	CHECK(get<"motor/Load">() > 100); // beyond its declared range while it speeds up
	run(3000);
	CHECK(state() == MotorState::Running && near(speed(), 1500, 1));
	CHECK(get<"motor/Load">() < 60);
	const auto turns = get<"motor/Revolutions">();
	run(4000);
	CHECK(near(double(get<"motor/Revolutions">() - turns), 100, 3));

	const auto window = ts::call<device, "motor/SpeedWindow">(WindowRequest{2});
	CHECK(window.hasValue() && window.value().Readings == 20 &&
	      near(window.value().Mean, 1500, 1) && window.value().Lowest <= window.value().Highest);
	CHECK((ts::call<device, "motor/SpeedWindow">(WindowRequest{0})).status() ==
	      ServiceStatus::InvalidArgument);
	CHECK((ts::call<device, "motor/SpeedWindow">(WindowRequest{61})).status() ==
	      ServiceStatus::InvalidArgument);

	// A trip holds: Start and an early Reset do nothing, a later Reset clears it.
	CHECK((ts::call<device, "motor/Trip">(TripRequest{TripReason::Overload, 0})) ==
	      CommandResult::InvalidValue);
	CHECK((ts::call<device, "motor/Trip">(TripRequest{TripReason::Overload, 61})) ==
	      CommandResult::InvalidValue);
	CHECK((ts::call<device, "motor/Trip">(TripRequest{static_cast<TripReason>(9), 2})) ==
	      CommandResult::InvalidValue);
	CHECK(state() == MotorState::Running);
	CHECK((ts::call<device, "motor/Trip">(TripRequest{TripReason::Overload, 2})) ==
	      CommandResult::Executed);
	CHECK(state() == MotorState::Tripped && !get<"motor/Running">() &&
	      get<"motor/LastTrip">() == TripReason::Overload);
	CHECK((ts::call<device, "motor/Start">()) == CommandResult::Busy);
	run(1000);
	CHECK((ts::call<device, "motor/Reset">()) == CommandResult::Executed);
	CHECK(state() == MotorState::Tripped);
	run(1500);
	CHECK((ts::call<device, "motor/Reset">()) == CommandResult::Executed);
	CHECK(state() == MotorState::Stopped && get<"motor/LastTrip">() == TripReason::None);

	CHECK((ts::call<device, "motor/Start">()) == CommandResult::Executed);
	run(6000);
	CHECK(state() == MotorState::Running);
	CHECK((ts::call<device, "motor/Stop">()) == CommandResult::Executed);
	CHECK(state() == MotorState::Stopping);
	run(4000);
	CHECK(state() == MotorState::Stopped && speed() < 1);
}

// What a client may try to write and the device has to refuse; the value stays.
void refusals()
{
	const auto refused = [](WriteResult result) {
		CHECK(result == WriteResult::InvalidValue);
	};
	const Signal good{100, 60, 1, Shape::Triangle};
	CHECK((ts::write<device, "scope/Signal">(good)) == WriteResult::Applied);
	for (const Signal bad :
	     {Signal{400.5f, 50, 1, Shape::Sine}, Signal{-1, 50, 1, Shape::Sine},
	      Signal{100, 9, 1, Shape::Sine}, Signal{100, 401, 1, Shape::Sine},
	      Signal{100, 50, 51, Shape::Sine}, Signal{nan, 50, 1, Shape::Sine},
	      Signal{100, nan, 1, Shape::Sine}, Signal{100, 50, 1, static_cast<Shape>(4)}})
		refused(ts::write<device, "scope/Signal">(bad));
	CHECK(get<"scope/Signal.Frequency">() == 60.0f);
	refused(ts::write<device, "scope/Harmonics">(Harmonics{0, 0, 0, nan}));
	refused(ts::write<device, "scope/Harmonics">(Harmonics{51, 0, 0, 0}));
	refused(ts::write<device, "motor/Setpoint">(3000.5f));
	refused(ts::write<device, "motor/Setpoint">(nan));
	refused(ts::write<device, "motor/Ramp">(9.0f));
	refused(ts::write<device, "waves/Period">(0.5f));
	refused(ts::write<device, "types/Small">(std::int8_t{-101}));
	refused(ts::write<device, "types/Taps">(std::array<std::int16_t, 8>{0, 0, 0, 512}));
	CHECK(motor.setpoint == 1500.0f && small == -7 && taps[7] == -128);
	CHECK(std::isnan(notANumber()) && large == -9007199254740993);
}

Client client; // no heap, and too large for a small stack
} // namespace

int main()
{
	nucleo_demo::readCalibration();
	nucleo_demo::begin();
	CHECK((ts::call<device, "motor/SpeedWindow">(WindowRequest{1})).status() ==
	      ServiceStatus::Busy);
	served(client);
	spectra();
	waves();
	motorStates();
	refusals();
	std::printf("NUCLEO bench checks=%u passed, hardware=0\n", checks);
}
