/* measure/ on the board's real server and COBS link, HAL and clock faked. MIT.
 *
 * Built twice, as its two images. Every value says its own place, whichever way it comes; each
 * meter counts what its name says and nothing else; the line changes its rate and its protocol
 * once the answer is out, and comes back by itself; and Modbus RTU gives the same values. */
#include "Harness.hpp"
#include "measure/Loop.hpp"
#include <wire/ReadManyWire.hpp>
#include <integration/encoded/ListSubscriber.hpp>
#include <algorithm>
#include <bit>

namespace {
namespace ts = telemetry;
using my_device::Speech;
using nucleo_demo::Action;
constexpr const auto& device = nucleo_demo::model;

// Stands still unless it is told to go on.
struct Clock {
	std::uint32_t cycles = 1'000'000;

	std::uint32_t now() const noexcept
	{
		return cycles;
	}

	std::uint32_t hz() const noexcept
	{
		return SystemCoreClock;
	}

	void passMicroseconds(std::uint32_t microseconds) noexcept
	{
		cycles += hz() / 1'000'000 * microseconds;
	}
};

struct Uart : Physical {
	std::uint32_t baud = 115200;
	std::uint16_t coming = 0; // bytes that came and are not handed over yet

	std::uint16_t rx_progress() const noexcept
	{
		return coming;
	}

	bool setBaudRate(std::uint32_t wanted) noexcept
	{
		CHECK(!busy); // never under a frame on its way
		baud = wanted;
		restarted = true;
		return true;
	}

	bool restarted = false; // the driver says so with a gap, in its next turn
};

struct Board {
	Link link, host;
	Uart uart{{false, false, {}, &host}};
	Clock clock;
	measure::Loop<Uart, Link, Clock> loop{uart, link, clock};
	std::uint32_t requestId = 0;

	// What the computer's end sends goes to the loop as the driver hands it over.
	struct ToBoard {
		Board& board;

		bool busy() const noexcept
		{
			return false;
		}

		bool send(std::span<const std::uint8_t> bytes) noexcept
		{
			board.came(bytes);
			return true;
		}
	} toBoard{*this};

	Board()
	{
		CHECK(link.bind(tiny::bind<&Physical::send>(uart), tiny::bind<&Physical::tx_busy>(uart)));
		CHECK(host.bind(tiny::bind<&ToBoard::send>(toBoard), tiny::bind<&ToBoard::busy>(toBoard)));
	}

	// The driver's turn: a receiver begun anew says so before it has a byte.
	void restart()
	{
		if (std::exchange(uart.restarted, false))
			loop.gap();
	}

	void came(std::span<const std::uint8_t> bytes)
	{
		restart();
		loop.bytes(bytes);
		loop.silent();
	}

	Action pass()
	{
		restart();
		link.poll(fake::tick);
		return loop.pass(fake::tick);
	}

	void request(Input bytes)
	{
		auto message = host.make_message(bytes.size());
		CHECK(message && message.append_bytes(
		                     {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()}));
		CHECK(host.send(message) == wire::SendResult::Sent);
		host.poll(0);
	}

	Link::Packet reply()
	{
		CHECK(pass() == Action::Dispatched);
		CHECK(pass() == Action::Sent);
		uart.complete();
		link.poll(fake::tick);
		auto result = host.pop_packet();
		CHECK(bool(result));
		return result;
	}

	// The session of a host that has just come.
	void open(std::uint32_t session)
	{
		std::array<std::byte, 32> request{};
		const auto list = rc::makeList(request, 0);
		this->request(Input{request}.first(list.written));
		CHECK(bool(rc::parseList(input(reply()))));
		const auto number = std::bit_cast<std::array<std::byte, 4>>(session);
		const auto write = rc::makeWrite(request, 1, 0, number, true);
		this->request(Input{request}.first(write.written));
		CHECK(rc::parseWrite(input(reply()), 4).response.status == resource::Status::Ok);
		session_ = session;
	}

	// One request of the session and the bytes of its answer, which has to be good.
	std::size_t ask(ew::Operation operation, std::uint32_t endpoint, Input payload,
	                std::span<std::byte> into)
	{
		std::array<std::byte, 256> frame{};
		ew::Header header{};
		header.operation = operation;
		header.session = session_;
		header.requestId = ++requestId;
		header.endpoint = endpoint;
		header.expectedResponseBytes = static_cast<std::uint32_t>(into.size());
		const auto built = ew::write(frame, header, payload);
		CHECK(bool(built));
		request(Input{frame}.first(built.written));
		const auto packet = reply();
		const auto parsed = ew::parse(input(packet));
		CHECK(parsed && parsed.header.reply && parsed.header.requestId == requestId &&
		      parsed.header.dispatch == 0 && parsed.payload.size() <= into.size());
		status = parsed.header.endpointStatus;
		std::ranges::copy(parsed.payload, into.begin());
		return parsed.payload.size();
	}

	template<class T>
	T read(std::uint32_t endpoint)
	{
		std::array<std::byte, sizeof(T)> bytes{};
		CHECK(ask(ew::Operation::FieldRead, endpoint, {}, bytes) == sizeof(T));
		return std::bit_cast<T>(bytes);
	}

	ts::CommandResult talk(Speech speech, std::uint32_t baud, std::uint16_t seconds)
	{
		std::array<std::byte, 16> payload{};
		payload[0] = static_cast<std::byte>(speech);
		std::memcpy(payload.data() + 1, &baud, 4);
		std::memcpy(payload.data() + 5, &seconds, 2);
		(void)ask(ew::Operation::Command, ts::idOf<device, "line/Talk">(), Input{payload}.first(7),
		          {});
		return static_cast<ts::CommandResult>(status);
	}

	std::uint32_t session() const noexcept
	{
		return session_;
	}

	unsigned status = 0;

private:
	std::uint32_t session_ = 0;
};

Board board; // no heap, and too large for a small stack

void meters()
{
	// They rest until they are told to begin.
	CHECK(measure::meters.take.cycles().Times == 0 && measure::meters.turn.cycles().Times == 0);
	measure::countAnew();
	CHECK(measure::meters.take.cycles().Times == 0 && measure::meters.take.cycles().Least == 0);
	// One reading: a frame taken, answered and sent, and no push.
	const auto clock = board.read<std::uint32_t>(ts::idOf<device, "meter/Clock">());
	CHECK(clock == SystemCoreClock);
	CHECK(measure::meters.take.cycles().Times == 1 && measure::meters.answer.cycles().Times == 1);
	CHECK(measure::meters.send.cycles().Times == 1 && measure::meters.push.cycles().Times == 0);
	CHECK(measure::meters.turnaround.cycles().Times == 1);
	// The line silent, then 20 microseconds of other work until the answer went: with the ten
	// bits in which the UART noticed the silence that is the time from the last byte in.
	std::array<std::byte, 64> frame{};
	ew::Header header{};
	header.operation = ew::Operation::FieldRead;
	header.session = 1;
	header.requestId = ++board.requestId;
	header.endpoint = ts::idOf<device, "meter/Milliseconds">();
	header.expectedResponseBytes = 4;
	const auto built = ew::write(frame, header, {});
	measure::countAnew();
	board.request(Input{frame}.first(built.written));
	board.clock.passMicroseconds(20);
	(void)board.reply();
	const auto around = measure::meters.turnaround.cycles();
	CHECK(around.Times == 1 && around.Least == around.Most && around.Mean == around.Most);
	CHECK(around.Most == SystemCoreClock / 1'000'000 * 20 + 10 * (SystemCoreClock / 115200));
	// A turn is as long as it was, whatever it did.
	(void)board.pass();
	board.clock.passMicroseconds(300);
	(void)board.pass();
	CHECK(measure::meters.turn.cycles().Most == SystemCoreClock / 1'000'000 * 300);
	// Least, mean and most of what came, and a sum past 32 bits.
	measure::Meter meter;
	for (const std::uint32_t took : {4'000'000'000u, 1'000'000'000u, 4'000'000'000u})
		meter.add(took);
	const auto cycles = meter.cycles();
	CHECK(cycles.Times == 3 && cycles.Least == 1'000'000'000u && cycles.Mean == 3'000'000'000u &&
	      cycles.Most == 4'000'000'000u);
	// Read over the line, and begun anew by the Command.
	const auto take = board.read<measure::Cycles>(ts::idOf<device, "meter/Take">());
	CHECK(take.Times == 2);
	(void)board.ask(ew::Operation::Command, ts::idOf<device, "meter/Reset">(), {}, {});
	CHECK(measure::meters.take.cycles().Times == 0 && measure::meters.send.cycles().Times == 1);
	// Held, they say the same however often they are read.
	(void)board.read<std::uint32_t>(ts::idOf<device, "meter/Clock">());
	(void)board.ask(ew::Operation::Command, ts::idOf<device, "meter/Hold">(), {}, {});
	for (int again = 0; again < 3; ++again) {
		const auto held = board.read<measure::Cycles>(ts::idOf<device, "meter/Take">());
		CHECK(held.Times == 2);
	}
}

void rates()
{
	using enum ts::CommandResult;
	CHECK(board.talk(Speech::Telemetry, 9599, 5) == InvalidValue);
	CHECK(board.talk(Speech::Telemetry, 3'000'001, 5) == InvalidValue);
	CHECK(board.talk(Speech::Telemetry, 921600, 0) == InvalidValue);
	CHECK(board.talk(Speech::Telemetry, 921600, 3601) == InvalidValue);
	CHECK(board.talk(static_cast<Speech>(2), 921600, 5) == InvalidValue);
	(void)board.pass();
	CHECK(board.uart.baud == 115200);
	// The answer goes at the old rate, whole; then the new one holds for its time.
	CHECK(board.talk(Speech::Telemetry, 921600, 5) == Executed);
	CHECK(board.uart.baud == 115200);
	(void)board.pass();
	CHECK(board.uart.baud == 921600 && board.loop.baud() == 921600);
	CHECK(board.read<std::uint32_t>(ts::idOf<device, "meter/Clock">()) == SystemCoreClock);
	fake::tick += 4999;
	(void)board.pass();
	CHECK(board.uart.baud == 921600);
	fake::tick += 1;
	(void)board.pass();
	CHECK(board.uart.baud == 115200 && board.loop.speech() == Speech::Telemetry);
	CHECK(board.read<std::uint32_t>(ts::idOf<device, "meter/Clock">()) == SystemCoreClock);

	// An answer that the UART did not take is given up, and the way back is open all the same.
	CHECK(board.talk(Speech::Telemetry, 921600, 5) == Executed);
	(void)board.pass();
	CHECK(board.uart.baud == 921600);
	const auto around = measure::meters.turnaround.cycles().Times;
	std::array<std::byte, 64> frame{};
	ew::Header header{};
	header.operation = ew::Operation::FieldRead;
	header.session = board.session();
	header.requestId = ++board.requestId;
	header.endpoint = ts::idOf<device, "meter/Clock">();
	header.expectedResponseBytes = 4;
	board.request(Input{frame}.first(ew::write(frame, header, {}).written));
	CHECK(board.pass() == Action::Dispatched);
	board.uart.failNext = true;
	CHECK(board.pass() == Action::TxFailed);
	fake::tick += 5000;
	(void)board.pass();
	CHECK(board.uart.baud == 115200 && board.loop.baud() == 115200);
	CHECK(measure::meters.turnaround.cycles().Times == around);
	CHECK(board.read<std::uint32_t>(ts::idOf<device, "meter/Clock">()) == SystemCoreClock);
}

#if TELEMETRY_NUCLEO_MEASURE_BLOCKS
std::uint16_t crc(Input bytes)
{
	std::uint16_t sum = 0xffff;
	for (const auto byte : bytes) {
		sum ^= std::to_integer<std::uint16_t>(byte);
		for (int bit = 0; bit < 8; ++bit)
			sum = static_cast<std::uint16_t>(sum & 1 ? (sum >> 1) ^ 0xa001 : sum >> 1);
	}
	return sum;
}

// Function 4, so many input registers from this one on.
std::array<std::byte, 8> ask(std::uint16_t from, std::uint16_t count)
{
	std::array<std::byte, 8> frame{std::byte{1},          std::byte{4},
	                               std::byte(from >> 8),  std::byte(from & 0xff),
	                               std::byte(count >> 8), std::byte(count & 0xff)};
	const auto sum = crc(Input{frame}.first(6));
	frame[6] = std::byte(sum & 0xff);
	frame[7] = std::byte(sum >> 8);
	return frame;
}

void came(Input bytes)
{
	board.came({reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()});
}

void values()
{
	for (std::uint32_t block = 0; block < my_device::blockCount; ++block) {
		const auto members = board.read<std::array<float, my_device::blockMembers>>(
		    ts::idOf<device, "blocks/B00">() + block);
		for (std::size_t member = 0; member < members.size(); ++member)
			CHECK(members[member] == my_device::valueAt(block * members.size() + member));
	}
	static std::array<std::byte, 2000> bytes;
	CHECK(board.ask(ew::Operation::FieldRead, ts::idOf<device, "arrays/Part">(), {}, bytes) ==
	      bytes.size());
	CHECK(std::memcmp(bytes.data(), my_device::part.data(), bytes.size()) == 0);
	CHECK(my_device::part[499] == my_device::valueAt(499) &&
	      my_device::wave[1023] == my_device::valueAt(1023));
}

void modbus()
{
	CHECK(board.talk(Speech::ModbusRtu, 115200, 3) == ts::CommandResult::Executed);
	(void)board.pass();
	CHECK(board.loop.speech() == Speech::ModbusRtu && board.uart.baud == 115200);
	CHECK(measure::meters.counting && measure::meters.answer.cycles().Times == 0);
	// 62 values in a row of the blocks. Nothing is said before 3.5 characters of silence: 1,750
	// microseconds at this rate, of which the UART has waited the ten bits of one byte.
	const auto request = ask(0, 124);
	came(request);
	CHECK(board.pass() == Action::Idle);
	board.clock.passMicroseconds(1660);
	CHECK(board.pass() == Action::Idle);
	board.clock.passMicroseconds(4);
	CHECK(board.pass() == Action::Sent);
	const auto answer = std::as_bytes(board.uart.borrowed);
	CHECK(answer.size() == 3 + 248 + 2 && answer[0] == std::byte{1} && answer[1] == std::byte{4} &&
	      answer[2] == std::byte{248});
	const auto sum = crc(answer.first(251));
	CHECK(answer[251] == std::byte(sum & 0xff) && answer[252] == std::byte(sum >> 8));
	for (std::size_t place = 0; place < 62; ++place) {
		std::uint32_t raw = 0; // the high word first, and its high byte
		for (std::size_t i = 0; i < 4; ++i)
			raw = raw << 8 | std::to_integer<std::uint32_t>(answer[3 + 4 * place + i]);
		CHECK(std::bit_cast<float>(raw) == my_device::valueAt(place));
	}
	CHECK(measure::meters.take.cycles().Times == 1 && measure::meters.answer.cycles().Times == 1 &&
	      measure::meters.send.cycles().Times == 1);
	const auto around = measure::meters.turnaround.cycles();
	CHECK(around.Most >= SystemCoreClock / 1'000'000 * 1750 &&
	      around.Most <= SystemCoreClock / 1'000'000 * 1752);
	CHECK(board.pass() == Action::Busy);
	board.uart.busy = false;

	// Three damaged frames have no answer: a check sum, one that is too long, and half of one.
	auto wrong = request;
	wrong[7] ^= std::byte{1};
	came(wrong);
	board.clock.passMicroseconds(1700);
	CHECK(board.pass() == Action::Refused);
	static std::array<std::byte, 300> noise{};
	came(noise);
	board.clock.passMicroseconds(1700);
	CHECK(board.pass() == Action::Refused);
	came(Input{request}.first(4));
	board.loop.gap();
	board.clock.passMicroseconds(1700);
	CHECK(board.pass() == Action::Idle);
	// In two pieces it is one frame.
	came(Input{request}.first(3));
	board.clock.passMicroseconds(700);
	CHECK(board.pass() == Action::Idle);
	came(Input{request}.subspan(3));
	board.clock.passMicroseconds(1700);
	CHECK(board.pass() == Action::Sent);
	board.uart.busy = false;
	// Also when the second is so long in coming that the silence before it would have been one: the
	// line is not silent while bytes come, though the UART says so only behind them.
	came(Input{request}.first(3));
	board.clock.passMicroseconds(700);
	board.uart.coming = 2;
	board.clock.passMicroseconds(1700);
	CHECK(board.pass() == Action::Idle);
	board.uart.coming = 0;
	came(Input{request}.subspan(3));
	CHECK(board.pass() == Action::Idle);
	board.clock.passMicroseconds(1700);
	CHECK(board.pass() == Action::Sent);
	board.uart.busy = false;

	// And by itself it is telemetry again.
	fake::tick += 3000;
	(void)board.pass();
	CHECK(board.loop.speech() == Speech::Telemetry && !measure::meters.counting);
	const auto served = measure::meters.answer.cycles().Times;
	CHECK(served == 3);
	board.open(3);
	CHECK(measure::meters.answer.cycles().Times == served);
	CHECK(board.read<std::uint32_t>(ts::idOf<device, "meter/Clock">()) == SystemCoreClock);
}
#else
void values()
{
	static_assert(ts::idOf<device, "s1/V00">() - ts::idOf<device, "s0/V00">() == 0x10000);
	for (std::size_t place = 0; place < my_device::scalarFields; ++place) {
		const auto group = static_cast<std::uint32_t>(place / my_device::groupFields);
		const auto entry = static_cast<std::uint32_t>(place % my_device::groupFields);
		CHECK(board.read<float>(group << 16 | entry) == my_device::valueAt(place));
	}
	CHECK(board.talk(Speech::ModbusRtu, 115200, 3) == ts::CommandResult::InvalidValue);
}
#endif

// Three hundred values in one push, each at its place, and the meter of it: Fields of their own in
// one image, members of structs and elements of the array of 4 KiB in the other.
void pushes()
{
	namespace lists = ew::lists;
	static std::array<lists::Item, 300> items;
#if TELEMETRY_NUCLEO_MEASURE_BLOCKS
	constexpr auto wave = ts::idOf<device, "arrays/Wave">();
	constexpr auto placeOf = [](std::size_t at) {
		return at < 200 ? at : at * 3;
	};
	for (std::size_t at = 0; at < items.size(); ++at) {
		const auto place = static_cast<std::uint32_t>(placeOf(at));
		items[at] =
		    at < 200 ? lists::Item{place / 16, place % 16 * 4, 4} : lists::Item{wave, place * 4, 4};
	}
#else
	constexpr auto placeOf = [](std::size_t at) {
		return at;
	};
	for (std::size_t at = 0; at < items.size(); ++at)
		items[at] = {static_cast<std::uint32_t>(at / my_device::groupFields << 16 |
		                                        at % my_device::groupFields),
		             0, 4};
#endif
	std::array<std::byte, resource::protocol::wire::readRequestSize> ask{};
	(void)rc::makeRead(ask, 4, 0);
	board.request(ask);
	const auto said = board.reply();
	lists::Capability offered{};
	CHECK(lists::readCapability(rc::parseRead(input(said)).response.data, offered));
	CHECK(offered.maxItems == items.size());
	static telemetry::integration::encoded::BasicListSubscriber<items.size()> host;
	CHECK(host.start({.mode = lists::Mode::Every, .periodMs = 200, .leaseMs = 60'000}, items,
	                 board.session(), 4, offered));
	const auto write = [] {
		const auto packet = host.due(0);
		if (packet.empty())
			return false;
		const auto bytes = packet.size() - resource::protocol::wire::writeRequestHeaderSize;
		board.request(packet);
		host.sent(0);
		CHECK(rc::parseWrite(input(board.reply()), bytes).response.status == resource::Status::Ok);
		host.accepted();
		return true;
	};
	while (write()) {
	}
	CHECK(host.agreed());
	measure::countAnew();
	for (std::uint32_t sequence = 1; sequence <= 3; ++sequence) {
		CHECK(board.pass() == Action::Pushed);
		CHECK(board.pass() == Action::Sent);
		board.uart.complete();
		const auto packet = board.host.pop_packet();
		CHECK(bool(packet));
		const auto event = host.onPush(input(packet));
		CHECK(event.status == telemetry::integration::encoded::PushStatus::Ok &&
		      event.push.there == items.size() && event.push.sequence == sequence &&
		      event.push.deviceMs == fake::tick);
		for (const auto item : lists::PushItems(event.push, host.held())) {
			float value = 0;
			std::memcpy(&value, item.bytes.data(), sizeof value);
			CHECK(item.state == lists::State::Ok &&
			      value == my_device::valueAt(placeOf(item.index)));
		}
		CHECK(board.pass() == Action::Idle);
		fake::tick += 200;
	}
	// Sent like an answer, but not one: nobody waited for it.
	CHECK(measure::meters.push.cycles().Times == 3 && measure::meters.send.cycles().Times == 3);
	CHECK(measure::meters.answer.cycles().Times == 0 &&
	      measure::meters.turnaround.cycles().Times == 0);
	host.stop();
	CHECK(write() && board.pass() == Action::Idle);
}
} // namespace

int main()
{
	nucleo_demo::begin();
	board.open(1);
	values();
	meters();
	pushes();
	rates();
#if TELEMETRY_NUCLEO_MEASURE_BLOCKS
	modbus();
	std::printf("NUCLEO measure blocks checks=%u passed, hardware=0\n", checks);
#else
	std::printf("NUCLEO measure scalars checks=%u passed, hardware=0\n", checks);
#endif
}
