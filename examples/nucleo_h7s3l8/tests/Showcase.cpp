/* showcase/MyDevice.hpp on the board's real server and COBS link, HAL faked. MIT.
 *
 * Its figures against theory: the spectrum of a sine with known harmonics and of
 * a square, the waves, the motor from start to trip and back, and every value the
 * device has to refuse. Then what it has beside its list: the values that go out by
 * themselves, also past a line that is taken, and the settings as a file, taken whole
 * or not at all. */
#include "Client.hpp"
#include <wire/SubscribeWire.hpp>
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
	CHECK(client.schema.endpoints(ts::descriptor::Category::Field).size() == 39);
	for (const auto* path : {"board/BlinkPeriod", "waves/Sine", "grid/PhaseA", "scope/Frame",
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
	// How many decimals are to be shown, and what a person is to be asked first. The value is whole.
	CHECK(client.schema.limits("board/ChipTemperature").value.decimals == 1 &&
	      client.schema.limits("grid/PhaseA.Voltage").value.decimals == 1 &&
	      client.schema.limits("grid/PhaseC.Voltage").value.decimals == 1 &&
	      !speed.value.hasDecimals());
	CHECK(client.schema.askBefore("motor/Trip").value.text ==
	      "The motor stops. It starts again only after a reset.");
	CHECK(!client.schema.askBefore("motor/Reset").value &&
	      !client.schema.askBefore("motor/Stop").value);
	run(500);
	const auto seen = client.read<Frame>("scope/Frame");
	CHECK(seen.Number == my_device::frame.Number && seen.Number > 0);
	CHECK(seen.SampleRate == 3200.0f && seen.Samples == my_device::frame.Samples);
	const auto lines = client.read<Spectrum>("scope/spectrum/Lines");
	CHECK(lines.Number == seen.Number && lines.Spacing == 12.5f);
	CHECK(lines.Amplitudes == my_device::spectrum.Amplitudes);
	CHECK(client.write("waves/Period", 61.0f) == WriteResult::InvalidValue);
	CHECK(client.write("waves/Period", 20.0f) == WriteResult::Applied);
	CHECK(client.write("waves/Period", 10.0f) == WriteResult::Applied);
	CHECK(client.write("scope/spectrum/Distortion", 1.0f) == WriteResult::ReadOnly);
	CHECK(client.call("motor/Stop") == CommandResult::Executed);
}

// The signal repeats every frameTurns lines: line 4 is the frequency itself, 12 the third harmonic.
float order(int harmonic)
{
	return my_device::spectrum.Amplitudes[harmonic * frameTurns];
}

// The largest line that should hold nothing.
float between()
{
	float most = 0;
	for (int line = 0; line < spectrumLines; ++line)
		if (line == 0 || line % frameTurns != 0)
			most = std::max(most, my_device::spectrum.Amplitudes[line]);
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
	CHECK(get<"scope/Frame.SampleRate">() == 3200.0f &&
	      get<"scope/spectrum/Lines.Spacing">() == 12.5f);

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
	CHECK(get<"scope/spectrum/Lines.Spacing">() == 100.0f && near(order(1), odd(1), 0.1));

	// Noise alone: small everywhere, and never past its limit in a sample.
	CHECK((ts::write<device, "scope/Signal">(Signal{0, 50, 50, Shape::Sine})) ==
	      WriteResult::Applied);
	run(500);
	auto& samples = my_device::frame.Samples;
	const auto& lines = my_device::spectrum.Amplitudes;
	const auto [low, high] = std::ranges::minmax(samples);
	CHECK(low >= -50 && high <= 50 && high > 25 && low < -25);
	CHECK(*std::ranges::max_element(lines) < 20);

	// No shape has a mean; a frame that is nothing else shows it in line 0, once.
	samples.fill(100);
	my_device::makeSpectrum();
	CHECK(near(lines[0], 100, 0.05) &&
	      *std::ranges::max_element(lines.begin() + 1, lines.end()) < 0.05f);

	const auto frames = my_device::frame.Number;
	run(1000);
	CHECK(my_device::frame.Number - frames >= 4 && my_device::frame.Number - frames <= 6);
}

// The steps and the straight lines between them, against the library's sine.
void sines()
{
	double most = 0;
	for (int i = -3000; i < 3000; ++i) {
		const float turns = static_cast<float>(i) / 1000;
		most = std::max(most, std::abs(sine(turns) - std::sin(2 * std::numbers::pi * turns)));
	}
	CHECK(most < 0.0001 && most > 0.00005);
	for (int i = 0; i < turnSteps; ++i)
		CHECK(sineSteps[i] == static_cast<float>(std::sin(2 * std::numbers::pi * i / turnSteps)) ||
		      near(sineSteps[i], std::sin(2 * std::numbers::pi * i / turnSteps), 1e-7));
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

// ---- What the device has beside its list ----

resource::Status writePiece(Client& client, resource::FileIndex index, std::size_t at, Input piece,
                            bool last)
{
	std::array<std::byte, 512> request{};
	const auto built = rc::makeWrite(request, index, at, piece, last);
	CHECK(built.written != 0);
	client.h.request(Input{request}.first(built.written));
	const auto packet = client.h.reply();
	const auto reply = rc::parseWrite(input(packet), piece.size());
	CHECK(bool(reply));
	return reply.response.status;
}

// Where a file stands in the list, asked from its first entry on.
resource::FileIndex fileIndex(Client& client, std::string_view wanted)
{
	std::array<std::byte, 32> request{};
	const auto list = rc::makeList(request, 0);
	client.h.request(Input{request}.first(list.written));
	const auto packet = client.h.reply();
	const auto reply = rc::parseList(input(packet));
	CHECK(reply && reply.response.eof);
	resource::FileIndex index = 0;
	for (const auto path : reply.response.paths) {
		if (path == wanted)
			return index;
		++index;
	}
	CHECK(!"the file is listed");
	return index;
}

// The board's loop, a pass each millisecond, and what comes to the computer meanwhile. A
// frame takes the line for busyFor milliseconds.
struct Passes {
	struct Push {
		std::uint32_t at, sequence;
		float sine, speed;
	};

	Client& client;
	std::array<std::uint32_t, 2> ids;
	std::uint32_t busyFor = 5;
	std::uint32_t taken = 0;
	std::array<Push, 64> pushes{};
	std::size_t count = 0;
	unsigned replies = 0;

	void pass(std::uint32_t milliseconds)
	{
		for (std::uint32_t i = 0; i < milliseconds; ++i) {
			run(1);
			if (client.h.uart.tx_busy() && ++taken >= busyFor) {
				client.h.uart.complete();
				client.h.board.poll(fake::tick);
				taken = 0;
			}
			const auto action = client.h.loop.step(fake::tick);
			CHECK(action != nucleo_demo::Action::Capacity &&
			      action != nucleo_demo::Action::TxFailed);
			while (auto packet = client.h.host.pop_packet())
				came(input(packet));
		}
	}

	void came(Input frame)
	{
		namespace sw = ew::subscribe;
		if (!sw::isPush(frame)) {
			++replies;
			return;
		}
		const auto push = sw::parsePush(frame);
		CHECK(push && push.push.session == client.session && count < pushes.size());
		const auto items = sw::parseItems(push.push.body, ids, sw::Mode::Every);
		CHECK(bool(items));
		// Two records of a float: an id, a status, a length and the value.
		const auto number = [&](std::size_t item) {
			float value = 0;
			std::memcpy(&value, push.push.body.data() + 2 + item * 12 + 8, sizeof value);
			return value;
		};
		pushes[count++] = {fake::tick, push.push.sequence, number(0), number(1)};
	}
};

void values(Client& client)
{
	namespace sw = ew::subscribe;
	Passes line{client, {client.field("waves/Sine").id, client.field("motor/Speed").id}};
	const auto subscribe = fileIndex(client, sw::path);
	std::array<std::byte, 64> body{};
	const auto wanted = sw::writeSubscription(
	    body, {.mode = sw::Mode::Every, .periodMs = 100, .leaseMs = 10'000}, line.ids);
	CHECK(bool(wanted));
	CHECK(writePiece(client, subscribe, 0, Input{body}.first(wanted.written), true) ==
	      resource::Status::Ok);

	// At once, then every 100 ms, with the values of that moment.
	line.pass(950);
	CHECK(line.count == 10);
	for (std::size_t i = 0; i < line.count; ++i) {
		const auto& push = line.pushes[i];
		CHECK(push.sequence == i + 1 && std::abs(push.sine) <= 100 && push.speed == speed());
		CHECK(i == 0 || push.at - line.pushes[i - 1].at == 100);
	}

	// A request between two of them has its answer, and none of them is left out.
	std::array<std::byte, 64> request{};
	client.h.request(client.frame(request, ew::Operation::FieldRead, client.field("scope/Frame").id,
	                              {}, sizeof(Frame)));
	line.pass(40);
	CHECK(line.replies == 1 && line.count == 10);

	// The same answer on a slow line, 90 ms of it, just before the next one is due. That one
	// waits until the line is free and is not lost: the numbers go on without a gap.
	line.pass(50);
	line.busyFor = 90;
	const auto before = line.count;
	client.h.request(client.frame(request, ew::Operation::FieldRead, client.field("scope/Frame").id,
	                              {}, sizeof(Frame)));
	line.pass(95);
	CHECK(line.replies == 2 && line.count == before);
	line.busyFor = 5;
	line.pass(10);
	CHECK(line.count == before + 1);
	CHECK(line.pushes[before].sequence == line.pushes[before - 1].sequence + 1);

	// Taken for more than two periods: one goes out after it, and its number says what is missing.
	line.busyFor = 250;
	client.h.request(client.frame(request, ew::Operation::FieldRead, client.field("scope/Frame").id,
	                              {}, sizeof(Frame)));
	const auto last = line.count;
	line.pass(255);
	line.busyFor = 5;
	line.pass(10);
	CHECK(line.replies == 3 && line.count == last + 1);
	const auto apart = line.pushes[last].at - line.pushes[last - 1].at;
	CHECK(apart >= 200);
	CHECK(line.pushes[last].sequence - line.pushes[last - 1].sequence == apart / 100);

	// No more once they are no longer wanted.
	line.pass(20);
	CHECK(!client.h.uart.tx_busy());
	const auto off = sw::writeSubscription(body, sw::Subscription{}, {});
	CHECK(bool(off));
	CHECK(writePiece(client, subscribe, 0, Input{body}.first(off.written), true) ==
	      resource::Status::Ok);
	const auto all = line.count;
	line.pass(500);
	CHECK(line.count == all);
}

// The settings as a text: read, changed in two places, and written back in pieces.
void settings(Client& client)
{
	const auto index = fileIndex(client, "/cfg/settings.csv");
	CHECK((ts::write<device, "motor/Setpoint">(1500.0f)) == WriteResult::Applied);
	CHECK((ts::write<device, "scope/Signal">(Signal{325, 50, 2, Shape::Triangle})) ==
	      WriteResult::Applied);
	std::array<std::byte, 512> bytes{};
	const auto file = client.readFile(index, bytes);
	char* const text = reinterpret_cast<char*>(bytes.data());
	const auto& scope = my_device::signal; // not the one of <csignal>
	const auto words = [&] {
		return std::string_view{text, file.size()};
	};
	CHECK(words().starts_with("setting,value\nwaves/Period,0010.00\n") && words().ends_with('\n'));
	CHECK(words().find("\nscope/Signal.Amplitude,0325.00\n") != std::string_view::npos);
	CHECK(words().find("\nmotor/Setpoint,1500.00\n") != std::string_view::npos);
	// The same length with any values, for a write cannot change it.
	CHECK(settingsFile.size() == file.size());

	const auto put = [&](std::string_view name, std::string_view value) {
		const auto at = words().find(name);
		CHECK(at != std::string_view::npos && value.size() == 7);
		std::memcpy(text + at + name.size() + 1, value.data(), value.size());
	};
	const auto send = [&](std::size_t upTo) {
		constexpr std::size_t piece = 100;
		for (std::size_t at = 0;; at += piece) {
			const auto size = std::min(piece, file.size() - at);
			if (at + size > upTo)
				return resource::Status::Ok; // the cable was pulled here
			const auto status = writePiece(client, index, at, Input{file}.subspan(at, size),
			                               at + size == file.size());
			if (status != resource::Status::Ok || at + size == file.size())
				return status;
		}
	};
	const auto unchanged = [&] {
		return motor.setpoint == 1500 && scope.Amplitude == 325 && harmonics.Third == 8 &&
		       wavePeriod == 10 && motor.ramp == 500;
	};
	CHECK((ts::write<device, "scope/Harmonics">(Harmonics{})) == WriteResult::Applied);
	CHECK((ts::write<device, "motor/Ramp">(500.0f)) == WriteResult::Applied);
	CHECK(client.readFile(index, bytes).size() == file.size());

	// Cut in the middle: nothing of it counts, and the next reading says what is so.
	const auto untouched = bytes;
	put("motor/Setpoint", "0900.00");
	put("scope/Signal.Amplitude", "0100.50");
	CHECK(send(200) == resource::Status::Ok && unchanged());
	// A piece counts only where the one before it ended. Of two writings nothing is put together: not
	// the last piece alone after one that was cut, nor one that leaves out its middle.
	const auto piece = [&](const std::array<std::byte, 512>& of, std::size_t at) {
		const auto size = std::min<std::size_t>(100, file.size() - at);
		return writePiece(client, index, at, Input{of}.subspan(at, size), at + size == file.size());
	};
	constexpr auto refused = resource::Status::InvalidCursor;
	CHECK(send(200) == resource::Status::Ok && piece(untouched, 100) == refused);
	CHECK(piece(bytes, 200) == resource::Status::Ok);
	CHECK(motor.setpoint == 900 && scope.Amplitude == 100.5f);
	CHECK(piece(bytes, 200) == refused); // it was the last one
	CHECK(piece(untouched, 0) == resource::Status::Ok && piece(untouched, 200) == refused);
	CHECK(motor.setpoint == 900 && scope.Amplitude == 100.5f);
	// One that was left is forgotten with the first piece of another.
	CHECK(piece(bytes, 0) == resource::Status::Ok && piece(bytes, 100) == resource::Status::Ok);
	CHECK(piece(untouched, 0) == resource::Status::Ok && piece(untouched, 200) == refused);
	CHECK(piece(untouched, 100) == resource::Status::Ok &&
	      piece(untouched, 200) == resource::Status::Ok && unchanged());
	// One number outside its range, one that is none, another name: none of it is taken.
	for (const auto& [name, value] :
	     {std::pair{"motor/Setpoint", "3000.01"}, std::pair{"motor/Ramp", "0009.99"},
	      std::pair{"waves/Period", "0060.01"}, std::pair{"scope/Harmonics.Third", "0050.01"},
	      std::pair{"scope/Signal.Frequency", "0009.99"}, std::pair{"motor/Setpoint", " 900.00"},
	      std::pair{"motor/Setpoint", "0900,00"}, std::pair{"motor/Setpoint", "09x0.00"}}) {
		std::array<char, 7> was{};
		const auto at = words().find(name) + std::string_view(name).size() + 1;
		std::memcpy(was.data(), text + at, was.size());
		put(name, value);
		CHECK(send(file.size()) == resource::Status::InvalidData && unchanged());
		std::memcpy(text + at, was.data(), was.size());
	}
	text[0] = 'S';
	CHECK(send(file.size()) == resource::Status::InvalidData && unchanged());
	text[0] = 's';
	// Whole and right: all of it at once. What is no number of the file stays as it was.
	CHECK(send(file.size()) == resource::Status::Ok);
	CHECK(motor.setpoint == 900 && scope.Amplitude == 100.5f && harmonics.Third == 8);
	CHECK(scope.Form == Shape::Triangle && scope.Noise == 2);
	std::array<std::byte, 512> again{};
	CHECK(std::ranges::equal(client.readFile(index, again), file));
	// Written back as it was read it changes nothing, also where a value has more digits than it
	// says; and beside one that is changed the others stay to the last bit.
	CHECK((ts::write<device, "waves/Period">(2.2504f)) == WriteResult::Applied);
	CHECK((ts::write<device, "scope/Signal">(Signal{325.123f, 50, 0.004f, Shape::Triangle})) ==
	      WriteResult::Applied);
	CHECK(client.readFile(index, bytes).size() == file.size() &&
	      send(file.size()) == resource::Status::Ok);
	CHECK(wavePeriod == 2.2504f && scope.Amplitude == 325.123f && scope.Noise == 0.004f);
	put("motor/Ramp", "0123.45");
	CHECK(send(file.size()) == resource::Status::Ok && motor.ramp == 123.45f);
	CHECK(wavePeriod == 2.2504f && scope.Amplitude == 325.123f && scope.Noise == 0.004f);
	put("waves/Period", "0002.26");
	CHECK(send(file.size()) == resource::Status::Ok && wavePeriod == 2.26f);
	// Every hundredth from one end to the other comes back as it went.
	for (std::uint32_t hundredths = 1000; hundredths <= 500'000; hundredths += 101) {
		motor.ramp = static_cast<float>(hundredths) / 100;
		std::array<std::byte, 512> said{};
		CHECK(settingsFile.read(0, said).written == file.size());
		motor.ramp = 10;
		CHECK(settingsFile.write(0, Input{said}.first(file.size()), true).complete);
		CHECK(motor.ramp == static_cast<float>(hundredths) / 100);
	}
	// Shorter or longer than the file is.
	CHECK(writePiece(client, index, 0, Input{file}.first(20), true) ==
	      resource::Status::InvalidData);
	CHECK(writePiece(client, index, file.size() - 1, Input{file}.first(2), true) ==
	      resource::Status::InvalidCursor);
	// The ends of every range can be said.
	CHECK((ts::write<device, "motor/Setpoint">(3000.0f)) == WriteResult::Applied);
	CHECK((ts::write<device, "motor/Ramp">(5000.0f)) == WriteResult::Applied);
	CHECK((ts::write<device, "scope/Harmonics">(Harmonics{50, 0, 0, 0})) == WriteResult::Applied);
	CHECK(client.readFile(index, bytes).size() == file.size());
	CHECK(words().find("motor/Ramp,5000.00\n") != std::string_view::npos);
	CHECK(send(file.size()) == resource::Status::Ok && motor.ramp == 5000 && harmonics.Third == 50);
}

Client client; // no heap, and too large for a small stack
} // namespace

int main()
{
	nucleo_demo::readCalibration();
	nucleo_demo::begin();
	CHECK((ts::call<device, "motor/SpeedWindow">(WindowRequest{1})).status() ==
	      ServiceStatus::Busy);
	sines();
	served(client);
	values(client);
	settings(client);
	CHECK((ts::write<device, "scope/Harmonics">(Harmonics{})) == WriteResult::Applied);
	CHECK((ts::write<device, "waves/Period">(10.0f)) == WriteResult::Applied);
	spectra();
	waves();
	motorStates();
	refusals();
	std::printf("NUCLEO showcase checks=%u passed, hardware=0\n", checks);
}
