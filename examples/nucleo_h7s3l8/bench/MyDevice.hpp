/*
 * MyDevice.hpp - a device to try a client with: waves, a scope frame and its
 * spectrum, a motor that starts and stops, values of every type, settings with
 * units, ranges and defaults, Commands and a Service. Nothing has to be
 * connected to the board: all of it but the thermometer is made here.
 * README.md says what to try. The simple example to begin a device of your own
 * from is ../my_device/MyDevice.hpp.
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_BENCH_DEVICE_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_BENCH_DEVICE_HPP
#pragma once
#include "Helpers.hpp"
#if TELEMETRY_NUCLEO_DAMAGE_ONE_IN
#include "BadLine.hpp"
#endif
#include <algorithm>
#include <array>
#include <cmath>

namespace my_device {

enum class Shape : std::uint8_t {
	Sine,
	Triangle,
	Square,
	Sawtooth
};
enum class MotorState : std::uint8_t {
	Stopped,
	Starting,
	Running,
	Stopping,
	Tripped
};
enum class TripReason : std::uint8_t {
	None,
	Overload,
	Overheat,
	Operator
};

// What the scope draws. The members' initialisers are the declared defaults.
struct Signal {
	float Amplitude = 325;
	float Frequency = 50;
	float Noise = 2;
	Shape Form = Shape::Sine;
};

// Harmonics added to it, in percent of its amplitude.
struct Harmonics {
	float Third = 8;
	float Fifth = 5;
	float Seventh = 3;
	float Eleventh = 1;
};

struct Phase {
	float Voltage;
	float Current;
	float Angle;
};

struct Power {
	float Active;
	float Reactive;
	float Apparent;
	float Factor;
};

struct TripRequest {
	TripReason Reason = TripReason::Operator;
	std::uint16_t HoldSeconds = 3;
};

struct WindowRequest {
	std::uint16_t Seconds = 10;
};

struct WindowReply {
	float Lowest;
	float Highest;
	float Mean;
	std::uint32_t Readings;
};

struct Channel {
	std::uint8_t Number;
	bool Enabled;
	std::int16_t Raw;
	float Value;
};
} // namespace my_device

template<>
struct telemetry::reflection::TypeReflection<my_device::Signal> {
	static constexpr auto limits = telemetry::memberLimits(
	    telemetry::range("Amplitude", 0, 400), telemetry::unit("Amplitude", "V"),
	    telemetry::range("Frequency", 10, 400), telemetry::unit("Frequency", "Hz"),
	    telemetry::step("Frequency", 0.5), telemetry::range("Noise", 0, 50),
	    telemetry::unit("Noise", "V"), telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<my_device::Harmonics> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::range("Third", 0, 50), telemetry::unit("Third", "%"),
	                            telemetry::range("Fifth", 0, 50), telemetry::unit("Fifth", "%"),
	                            telemetry::range("Seventh", 0, 50), telemetry::unit("Seventh", "%"),
	                            telemetry::range("Eleventh", 0, 50),
	                            telemetry::unit("Eleventh", "%"), telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<my_device::Phase> {
	static constexpr auto limits = telemetry::memberLimits(
	    telemetry::unit("Voltage", "V"), telemetry::range("Voltage", 207, 253),
	    telemetry::unit("Current", "A"), telemetry::unit("Angle", "°"));
};

template<>
struct telemetry::reflection::TypeReflection<my_device::Power> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::unit("Active", "W"), telemetry::unit("Reactive", "var"),
	                            telemetry::unit("Apparent", "VA"));
};

template<>
struct telemetry::reflection::TypeReflection<my_device::TripRequest> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::range("HoldSeconds", 1, 60),
	                            telemetry::unit("HoldSeconds", "s"), telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<my_device::WindowRequest> {
	static constexpr auto limits = telemetry::memberLimits(
	    telemetry::range("Seconds", 1, 60), telemetry::unit("Seconds", "s"), telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<my_device::WindowReply> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::unit("Lowest", "rpm"), telemetry::unit("Highest", "rpm"),
	                            telemetry::unit("Mean", "rpm"));
};

namespace my_device {
inline constexpr float pi = 3.14159265358979f;

inline float seconds() noexcept
{
	return static_cast<float>(HAL_GetTick()) * 0.001f;
}

// -1 to 1. A repeatable xorshift, so two builds draw the same noise.
inline float noise() noexcept
{
	static std::uint32_t state = 0x2545f491;
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return static_cast<float>(static_cast<std::int32_t>(state)) * (1.0f / 2147483648.0f);
}

// One turn of a shape; turn is 0 to 1.
inline float shape(Shape form, float turn) noexcept
{
	switch (form) {
		case Shape::Triangle:
			return turn < 0.25f ? 4 * turn : turn < 0.75f ? 2 - 4 * turn : 4 * turn - 4;
		case Shape::Square:
			return turn < 0.5f ? 1.0f : -1.0f;
		case Shape::Sawtooth:
			return turn < 0.5f ? 2 * turn : 2 * turn - 2;
		default:
			return std::sin(2 * pi * turn);
	}
}

// ---- board: as in the simple example ----
inline AdcInput chip{ADC_CHANNEL_TEMPSENSOR};
inline std::uint32_t blinkPeriodMs = 500;
inline std::uint32_t blinkPeriodWrites = 0;
inline bool yellowLamp = false;
inline std::uint32_t toggleLampRuns = 0;

inline void blinkPeriodWritten(const std::uint32_t&) noexcept
{
	++blinkPeriodWrites;
	slowSetter();
}

inline void toggleLamp() noexcept
{
	yellowLamp = !yellowLamp;
	++toggleLampRuns;
}

// ---- waves: slow ones, for the Plot ----
inline float wavePeriod = 10;
inline float walk = 0;

// From whole milliseconds, so that a wave is as smooth after a week as at the start.
template<Shape Form>
inline float wave() noexcept
{
	const auto period = static_cast<std::uint32_t>(wavePeriod * 1000);
	return 100 *
	       shape(Form, static_cast<float>(HAL_GetTick() % period) / static_cast<float>(period));
}

inline float noisy() noexcept
{
	return wave<Shape::Sine>() + 8 * noise();
}

// ---- grid: three phases that drift a little ----
template<int Number>
inline Phase phase() noexcept
{
	const float at = seconds() * 0.1f + Number * 2.1f;
	return {230 + 6 * std::sin(at) + 0.3f * noise(), 5 + 2 * std::sin(at * 0.7f) + 0.05f * noise(),
	        Number * -120.0f + 1.5f * std::sin(at * 0.3f)};
}

inline float gridFrequency() noexcept
{
	return 50 + 0.05f * std::sin(seconds() * 0.05f) + 0.003f * noise();
}

inline Power power() noexcept
{
	const Phase a = phase<0>(), b = phase<1>(), c = phase<2>();
	const float apparent = a.Voltage * a.Current + b.Voltage * b.Current + c.Voltage * c.Current;
	const float factor = 0.9f + 0.05f * std::sin(seconds() * 0.03f);
	return {apparent * factor, apparent * std::sqrt(1 - factor * factor), apparent, factor};
}

// ---- scope and spectrum: four turns of the signal and its lines ----
inline constexpr int frameSamples = 256;
inline constexpr int frameTurns = 4;
inline constexpr int spectrumLines = 128;
inline Signal signal;
inline Harmonics harmonics;
inline std::array<float, frameSamples> samples{};
inline std::array<float, spectrumLines> spectrum{};
inline std::array<float, frameSamples> cosine{};
inline std::uint32_t frames = 0;
inline float distortion = 0;

inline float sampleRate() noexcept
{
	return signal.Frequency * frameSamples / frameTurns;
}

inline float lineSpacing() noexcept
{
	return signal.Frequency / frameTurns;
}

// A struct's declared ranges are only shown; the device refuses here.
inline ts::WriteResult takenIf(bool fits) noexcept
{
	return fits ? ts::WriteResult::Applied : ts::WriteResult::InvalidValue;
}

inline ts::WriteResult checkSignal(const Signal& next) noexcept
{
	return takenIf(next.Amplitude >= 0 && next.Amplitude <= 400 && next.Frequency >= 10 &&
	               next.Frequency <= 400 && next.Noise >= 0 && next.Noise <= 50 &&
	               next.Form <= Shape::Sawtooth);
}

inline ts::WriteResult checkHarmonics(const Harmonics& next) noexcept
{
	const auto fits = [](float percent) noexcept {
		return percent >= 0 && percent <= 50;
	};
	return takenIf(fits(next.Third) && fits(next.Fifth) && fits(next.Seventh) &&
	               fits(next.Eleventh));
}

// A frame and its spectrum are two passes of the loop, so that the port is served in between.
inline void makeFrame() noexcept
{
	for (int i = 0; i < frameSamples; ++i) {
		const float turn = static_cast<float>(i * frameTurns % frameSamples) / frameSamples;
		float value = shape(signal.Form, turn);
		const auto add = [&](int order, float percent) {
			value += percent * 0.01f *
			         cosine[(i * frameTurns * order + 3 * frameSamples / 4) % frameSamples];
		};
		add(3, harmonics.Third);
		add(5, harmonics.Fifth);
		add(7, harmonics.Seventh);
		add(11, harmonics.Eleventh);
		samples[i] = signal.Amplitude * value + signal.Noise * noise();
	}
}

// Amplitudes of the lines, 0 being the mean. A frame holds whole turns, so nothing leaks between lines.
inline void makeSpectrum() noexcept
{
	float others = 0;
	for (int line = 0; line < spectrumLines; ++line) {
		float re = 0, im = 0;
		for (int i = 0; i < frameSamples; ++i) {
			re += samples[i] * cosine[line * i % frameSamples];
			im += samples[i] * cosine[(line * i + frameSamples / 4) % frameSamples];
		}
		spectrum[line] = std::sqrt(re * re + im * im) * (line == 0 ? 1.0f : 2.0f) / frameSamples;
		if (line > frameTurns && line % frameTurns == 0)
			others += spectrum[line] * spectrum[line];
	}
	distortion = spectrum[frameTurns] > 0.001f ? 100 * std::sqrt(others) / spectrum[frameTurns] : 0;
	++frames;
}

// ---- motor: starts, runs, stops, trips ----
class Motor {
public:
	[[nodiscard]] float speed() const noexcept
	{
		return speed_;
	}

	[[nodiscard]] float load() const noexcept
	{
		return load_;
	}

	[[nodiscard]] std::int16_t temperature() const noexcept
	{
		return static_cast<std::int16_t>(temperature_);
	}

	[[nodiscard]] MotorState state() const noexcept
	{
		return state_;
	}

	[[nodiscard]] TripReason lastTrip() const noexcept
	{
		return reason_;
	}

	[[nodiscard]] bool running() const noexcept
	{
		return state_ == MotorState::Starting || state_ == MotorState::Running;
	}

	[[nodiscard]] std::uint64_t revolutions() const noexcept
	{
		return static_cast<std::uint64_t>(revolutions_);
	}

	telemetry::CommandResult start() noexcept
	{
		if (state_ == MotorState::Tripped)
			return telemetry::CommandResult::Busy; // Reset first
		if (!running())
			state_ = MotorState::Starting;
		return telemetry::CommandResult::Executed;
	}

	void stop() noexcept
	{
		if (running())
			state_ = MotorState::Stopping;
	}

	telemetry::CommandResult trip(const TripRequest& request) noexcept
	{
		if (request.HoldSeconds < 1 || request.HoldSeconds > 60 ||
		    request.Reason > TripReason::Operator)
			return telemetry::CommandResult::InvalidValue;
		state_ = MotorState::Tripped;
		reason_ = request.Reason;
		held_ = request.HoldSeconds;
		return telemetry::CommandResult::Executed;
	}

	void reset() noexcept
	{
		if (state_ == MotorState::Tripped && held_ <= 0) {
			state_ = MotorState::Stopped;
			reason_ = TripReason::None;
		}
	}

	telemetry::ServiceResult<WindowReply> window(const WindowRequest& request) const noexcept
	{
		using Result = telemetry::ServiceResult<WindowReply>;
		if (request.Seconds < 1 || request.Seconds > 60)
			return Result::failure(telemetry::ServiceStatus::InvalidArgument);
		const int wanted = std::min<int>(request.Seconds * 10, kept_);
		if (wanted == 0)
			return Result::failure(telemetry::ServiceStatus::Busy);
		WindowReply reply{1e9f, -1e9f, 0, static_cast<std::uint32_t>(wanted)};
		for (int back = 1; back <= wanted; ++back) {
			const float value = history_[(next_ + history_.size() - back) % history_.size()];
			reply.Lowest = std::min(reply.Lowest, value);
			reply.Highest = std::max(reply.Highest, value);
			reply.Mean += value / static_cast<float>(wanted);
		}
		return Result::success(reply);
	}

	// Every 100 ms.
	void step() noexcept
	{
		constexpr float dt = 0.1f;
		const float target = running() ? setpoint : 0;
		const float change = std::clamp(target - speed_, -ramp * dt, ramp * dt);
		speed_ = std::max(0.0f, state_ == MotorState::Tripped ? speed_ * 0.9f : speed_ + change);
		if (state_ == MotorState::Starting && std::fabs(target - speed_) < 1)
			state_ = MotorState::Running;
		if (state_ == MotorState::Stopping && speed_ < 1)
			state_ = MotorState::Stopped;
		// Past 100 % while it speeds up: what a client shows as beyond its range.
		load_ = speed_ < 1 ? 0 : 35 + 0.01f * speed_ + (change > 0 ? 75.0f : 0.0f) + 2 * noise();
		temperature_ += (25 + 0.6f * load_ - temperature_) * dt / 20;
		revolutions_ += speed_ * dt / 60;
		held_ = std::max(0.0f, held_ - dt);
		history_[next_] = speed_;
		next_ = (next_ + 1) % history_.size();
		kept_ = std::min<int>(kept_ + 1, static_cast<int>(history_.size()));
	}

	float setpoint = 1500;
	float ramp = 500;

private:
	std::array<float, 600> history_{};
	std::size_t next_ = 0;
	int kept_ = 0;
	float speed_ = 0, load_ = 0, temperature_ = 25, held_ = 0;
	double revolutions_ = 0;
	MotorState state_ = MotorState::Stopped;
	TripReason reason_ = TripReason::None;
};

inline Motor motor;

// ---- types: one of each kind, as a client has to show and take them ----
inline bool flag = true;
inline std::int8_t small = -7;
inline std::uint8_t byte = 0xa5;
inline std::uint16_t word = 0xbeef;
inline std::int64_t large = -9007199254740993; // past what a double holds exactly
inline double precise = 0.1234567890123456;
inline std::array<std::int16_t, 8> taps{1, -2, 4, -8, 16, -32, 64, -128};
inline std::array<std::array<float, 3>, 3> matrix{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

inline float notANumber() noexcept
{
	return std::numeric_limits<float>::quiet_NaN();
}

inline std::array<Channel, 4> channels() noexcept
{
	std::array<Channel, 4> all{};
	for (int i = 0; i < 4; ++i) {
		const float value = 10 * std::sin(seconds() * 0.5f + i);
		all[i] = {static_cast<std::uint8_t>(i + 1), i != 2, static_cast<std::int16_t>(value * 3276),
		          value};
	}
	return all;
}

// Runs once, at the start.
inline void begin() noexcept
{
	__HAL_RCC_GPIOD_CLK_ENABLE();
	GPIO_InitTypeDef lamps{};
	lamps.Pin = GPIO_PIN_10 | GPIO_PIN_13; // LD1 green, LD2 yellow
	lamps.Mode = GPIO_MODE_OUTPUT_PP;
	HAL_GPIO_Init(GPIOD, &lamps);
	// A sine a quarter of a turn on: std::cos() would take 400 bytes of flash more.
	for (int i = 0; i < frameSamples; ++i)
		cosine[i] = std::sin(2 * pi * static_cast<float>(i + frameSamples / 4) / frameSamples);
}

// Runs again and again; one piece of work each time.
inline void poll(std::uint32_t now) noexcept
{
	const bool greenLamp = now % blinkPeriodMs < blinkPeriodMs / 2;
	HAL_GPIO_WritePin(GPIOD, GPIO_PIN_10, greenLamp ? GPIO_PIN_SET : GPIO_PIN_RESET);
	HAL_GPIO_WritePin(GPIOD, GPIO_PIN_13, yellowLamp ? GPIO_PIN_SET : GPIO_PIN_RESET);
	static std::uint32_t stepped = 0, framed = 0;
	static bool transform = false;
	if (transform) {
		makeSpectrum();
		transform = false;
	} else if (now - framed >= 200) {
		framed = now;
		makeFrame();
		transform = true;
	} else if (now - stepped >= 100) {
		stepped = now;
		motor.step();
		walk = std::clamp(walk + 3 * noise(), -100.0f, 100.0f);
	}
}

#if TELEMETRY_NUCLEO_DAMAGE_ONE_IN
// ---- A line that damages its bytes: Build.ps1 -DamageOneIn ----

// How often this was read, this time included. A client that asks a lost reading again
// sees a number left out, and one that reads twice without need would, too.
inline std::uint32_t timesRead() noexcept
{
	static std::uint32_t times = 0;
	return ++times;
}
#endif

// ---- The list the client shows ----

// clang-format off
inline constexpr ts::Model model{
	ts::group("board",
		ts::field<&AdcInput::celsius>("ChipTemperature", chip).unit("°C"),
		setting<100, 5000>("BlinkPeriod", blinkPeriodMs).unit("ms").defaultValue(500).onWrite(&blinkPeriodWritten),
		ts::command<&toggleLamp>("ToggleLamp"),
		ts::field("BlinkPeriodWrites", std::cref(blinkPeriodWrites)),
		ts::field("ToggleLampRuns", std::cref(toggleLampRuns)),
		ts::field<&seconds>("Uptime").unit("s")),
#if TELEMETRY_NUCLEO_DAMAGE_ONE_IN
	ts::group("line",
		ts::field<&timesRead>("TimesRead"),
		ts::field("DamagedBytes", std::cref(nucleo_demo::damagedBytes))),
#endif
	ts::group("waves",
		ts::field<&wave<Shape::Sine>>("Sine").unit("V"),
		ts::field<&wave<Shape::Triangle>>("Triangle").unit("V"),
		ts::field<&wave<Shape::Square>>("Square").unit("V"),
		ts::field<&wave<Shape::Sawtooth>>("Sawtooth").unit("V"),
		ts::field<&noisy>("Noisy").unit("V"),
		ts::field("Walk", std::cref(walk)).unit("V"),
		setting<1, 60>("Period", wavePeriod).unit("s").defaultValue(10.0f)),
	ts::group("grid",
		ts::field<&phase<0>>("PhaseA"),
		ts::field<&phase<1>>("PhaseB"),
		ts::field<&phase<2>>("PhaseC"),
		ts::field<&power>("Power"),
		ts::field<&gridFrequency>("Frequency").unit("Hz").range(49.9f, 50.1f)),
	ts::group("scope",
		ts::field("Samples", std::cref(samples)).unit("V"),
		ts::field<&sampleRate>("SampleRate").unit("Hz"),
		ts::field("Signal", signal).check(&checkSignal),
		ts::field("Harmonics", harmonics).check(&checkHarmonics),
		ts::group("spectrum",
			ts::field("Lines", std::cref(spectrum)).unit("V"),
			ts::field<&lineSpacing>("LineSpacing").unit("Hz"),
			ts::field("Distortion", std::cref(distortion)).unit("%"),
			ts::field("Frames", std::cref(frames)))),
	ts::group("motor",
		ts::field<&Motor::state>("State", motor),
		ts::field<&Motor::running>("Running", motor),
		ts::field<&Motor::speed>("Speed", motor).unit("rpm").range(0, 3000),
		ts::field<&Motor::load>("Load", motor).unit("%").range(0, 100),
		ts::field<&Motor::temperature>("Temperature", motor).unit("°C").range(-40, 80),
		ts::field<&Motor::revolutions>("Revolutions", motor),
		ts::field<&Motor::lastTrip>("LastTrip", motor),
		setting<0, 3000>("Setpoint", motor.setpoint).unit("rpm").defaultValue(1500.0f),
		setting<10, 5000>("Ramp", motor.ramp).unit("rpm/s").defaultValue(500.0f),
		ts::command<&Motor::start>("Start", motor),
		ts::command<&Motor::stop>("Stop", motor),
		ts::command<&Motor::trip>("Trip", motor),
		ts::command<&Motor::reset>("Reset", motor),
		ts::service<&Motor::window>("SpeedWindow", motor)),
	ts::group("types",
		ts::field("Flag", flag),
		setting<-100, 100>("Small", small).defaultValue(-7),
		ts::field("Byte", byte),
		ts::field("Word", word),
		ts::field("Large", large),
		ts::field("Precise", precise),
		setting<-512, 511>("Taps", taps),
		ts::field("Matrix", matrix),
		ts::field<&channels>("Channels"),
		ts::field<&notANumber>("NotANumber"))};
// clang-format on
} // namespace my_device
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_BENCH_DEVICE_HPP
