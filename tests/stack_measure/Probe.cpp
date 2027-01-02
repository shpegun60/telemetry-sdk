/*
 * @file Probe.cpp
 * @brief The stack a DeviceServer uses on a Cortex-M7, measured by painting it.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * Bare-metal image for QEMU's mps2-an500 (a Cortex-M7), no OS, no board. The
 * stack is painted, one request is handed to the README's owner loop
 * (received() -> DeviceServer::receive() -> the dispatcher -> the application's
 * getter), and the deepest word that changed is the high-water mark. The
 * figure is measured from the owner loop's call and includes it; it does not
 * include an interrupt's exception frame or the transport's own frames.
 * Results go to the semihosting console as `STACK <name> <bytes>`.
 */
#include <telemetry/Device.hpp>

#include <integration/encoded/ListSubscriber.hpp>
#include <resource/protocol/Packets.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace ts = telemetry;
namespace tcp = telemetry::integration::tcp;
namespace ew = telemetry::protocol::encoded;
namespace rc = resource::protocol::client;
namespace en = telemetry::integration::encoded;
namespace lists = telemetry::protocol::encoded::lists;

// Semihosting: the only output.
namespace {
std::uint32_t semihost(std::uint32_t operation, const void* argument)
{
	register std::uint32_t r0 asm("r0") = operation;
	register const void* r1 asm("r1") = argument;
	asm volatile("bkpt 0xAB" : "+r"(r0) : "r"(r1) : "memory");
	return r0;
}

void print(const char* text)
{
	(void)semihost(0x04, text);
}

void printNumber(std::uint32_t value)
{
	char digits[12];
	char* end = digits + sizeof(digits) - 1;
	*end = 0;
	do {
		*--end = static_cast<char>('0' + value % 10);
		value /= 10;
	} while (value != 0);
	print(end);
}

[[noreturn]] void finish(std::uint32_t code)
{
	const std::uint32_t block[2] = {0x20026, code};
	(void)semihost(0x20, block);
	for (;;) {
	}
}
} // namespace

// The model: a struct Field with a Command and a Service over the same struct,
// and eight scalar Fields for ReadMany.
namespace {
struct Config {
	std::uint32_t value;
	bool enabled;
	std::array<bool, 2> flags;
};

struct Owner {
	Config current{7, true, {false, true}};

	Config read() noexcept
	{
		return current;
	}

	ts::WriteResult write(const Config& next) noexcept
	{
		current = next;
		return ts::WriteResult::Applied;
	}

	ts::CommandResult accept(const Config&) noexcept
	{
		return ts::CommandResult::Accepted;
	}

	ts::ServiceResult<Config> echo(const Config& value) noexcept
	{
		return ts::ServiceResult<Config>::success(value);
	}
};

Owner owner;
std::uint32_t r[8]{1, 2, 3, 4, 5, 6, 7, 8};

constexpr ts::Model model{ts::group(
    "dev", ts::field<&Owner::read, &Owner::write>("Config", owner),
    ts::command<&Owner::accept>("Accept", owner), ts::service<&Owner::echo>("Echo", owner),
    ts::field("R0", r[0]), ts::field("R1", r[1]), ts::field("R2", r[2]), ts::field("R3", r[3]),
    ts::field("R4", r[4]), ts::field("R5", r[5]), ts::field("R6", r[6]), ts::field("R7", r[7]))};

constexpr std::uint32_t session = 7;
} // namespace

// The README's owner loop (examples/device_server_loop/Loop.cpp) around the server.
namespace {
std::uint32_t clockMs = 0;
tcp::DeviceServer<model, {.pushFields = 8}> server;
std::span<const std::byte> held;
std::array<std::byte, 2048> lastReply{};
std::size_t lastReplySize = 0;
unsigned replies = 0;

void flush()
{
	for (auto out = server.outgoing(clockMs, true); !out.empty();
	     out = server.outgoing(clockMs, true)) {
		lastReplySize = out.size() < lastReply.size() ? out.size() : lastReply.size();
		std::memcpy(lastReply.data(), out.data(), lastReplySize);
		++replies;
		server.sent();
	}
}

void received(std::span<const std::byte> chunk)
{
	held = chunk;
	flush();
	while (!held.empty()) {
		const auto fed = server.receive(held);
		held = held.subspan(fed.consumed);
		flush();
		if (fed.status != tcp::Status::Ready)
			break;
	}
}
} // namespace

// Painting.
extern "C" std::uint32_t _stack_bottom[];

namespace {
constexpr std::uint32_t pattern = 0xA5C3A5C3u;

__attribute__((noinline)) std::uint32_t measured(void (*run)())
{
	std::uint32_t sp;
	asm volatile("mov %0, sp" : "=r"(sp));
	std::uint32_t* const limit = reinterpret_cast<std::uint32_t*>(sp & ~7u);
	for (std::uint32_t* p = _stack_bottom; p < limit; ++p)
		*p = pattern;
	run();
	std::uint32_t* low = _stack_bottom;
	while (low < limit && *low == pattern)
		++low;
	return sp - reinterpret_cast<std::uint32_t>(low);
}

std::array<std::byte, 600> frame{};
std::size_t frameSize = 0;
std::uint32_t requestId = 0;
ew::Operation lastOperation{};
unsigned failures = 0;

void expect(bool ok, const char* what)
{
	if (!ok) {
		++failures;
		print("FAILED ");
		print(what);
		print("\n");
	}
}

std::array<std::byte, 7> configBytes()
{
	std::array<std::byte, 7> bytes{};
	bytes[0] = std::byte{9};
	bytes[4] = std::byte{1};
	bytes[6] = std::byte{1};
	return bytes;
}

void encodedFrame(ew::Operation operation, std::uint32_t endpoint, std::span<const std::byte> body,
                  std::uint32_t expected)
{
	for (std::size_t i = 0; i < body.size(); ++i)
		frame[ew::headerBytes + i] = body[i];
	ew::Header header{};
	header.operation = operation;
	header.session = session;
	header.requestId = ++requestId;
	header.endpoint = endpoint;
	header.payloadBytes = static_cast<std::uint32_t>(body.size());
	header.expectedResponseBytes = expected;
	expect(ew::writeHeader(std::span<std::byte>(frame).first(ew::headerBytes + body.size()),
	                       header) == ew::Status::Ok,
	       "header");
	frameSize = ew::headerBytes + body.size();
	lastOperation = operation;
}

void deliver()
{
	received(std::span<const std::byte>(frame).first(frameSize));
}

// Every scenario checks that the reply is the real thing, so a path that was
// refused early cannot pass for a shallow measurement.
void checkEncodedReply(const char* what, std::size_t minimumPayload)
{
	const auto parsed = ew::parse(std::span<const std::byte>(lastReply).first(lastReplySize));
	expect(parsed && parsed.header.reply && parsed.header.dispatch == 0 &&
	           parsed.payload.size() >= minimumPayload,
	       what);
	if (!parsed) {
		print("  parse status ");
		printNumber(static_cast<std::uint32_t>(parsed.status));
		print(" size ");
		printNumber(static_cast<std::uint32_t>(lastReplySize));
		print("\n");
	} else {
		print("  dispatch ");
		printNumber(parsed.header.dispatch);
		print(" payload ");
		printNumber(static_cast<std::uint32_t>(parsed.payload.size()));
		print("\n");
	}
}

void run(const char* name, void (*scenario)(), void (*check)() = nullptr)
{
	replies = 0;
	const auto bytes = measured(scenario);
	expect(replies >= 1, name);
	if (check)
		check();
	print("STACK ");
	print(name);
	print(" ");
	printNumber(bytes);
	print("\n");
}

// The method's own check: a function that touches exactly 1024 bytes of stack must read as a little more.
__attribute__((noinline)) void thousand()
{
	volatile std::uint8_t buffer[1024];
	for (std::size_t i = 0; i < sizeof(buffer); ++i)
		buffer[i] = static_cast<std::uint8_t>(i);
}

void list()
{
	std::array<std::byte, 16> request{};
	expect(rc::makeList(request, 0).status == rc::BuildStatus::Ok, "list");
	frameSize = 9;
	for (std::size_t i = 0; i < frameSize; ++i)
		frame[i] = request[i];
	deliver();
}

void readDescriptor()
{
	std::array<std::byte, 16> request{};
	expect(rc::makeRead(request, 0, 0).status == rc::BuildStatus::Ok, "read");
	frameSize = 13;
	for (std::size_t i = 0; i < frameSize; ++i)
		frame[i] = request[i];
	deliver();
}

void bindSession()
{
	const std::array<std::byte, 4> id{std::byte{7}, std::byte{0}, std::byte{0}, std::byte{0}};
	const auto built = rc::makeWrite(frame, 1, 0, id, true);
	expect(built.status == rc::BuildStatus::Ok, "bind");
	frameSize = built.written;
	deliver();
}

void fieldRead()
{
	deliver();
}

constexpr auto configId = ts::idOf<model, "dev/Config">();
constexpr auto acceptId = ts::idOf<model, "dev/Accept">();
constexpr auto echoId = ts::idOf<model, "dev/Echo">();

void prepareFieldRead()
{
	encodedFrame(ew::Operation::FieldRead, configId, {}, 7);
}

void prepareFieldWrite()
{
	encodedFrame(ew::Operation::FieldWrite, configId, configBytes(), 0);
}

void prepareCommand()
{
	encodedFrame(ew::Operation::Command, acceptId, configBytes(), 0);
}

void prepareService()
{
	encodedFrame(ew::Operation::Service, echoId, configBytes(), 7);
}

void prepareReadMany()
{
	std::array<std::uint32_t, 8> ids{};
	ids[0] = ts::idOf<model, "dev/R0">();
	ids[1] = ts::idOf<model, "dev/R1">();
	ids[2] = ts::idOf<model, "dev/R2">();
	ids[3] = ts::idOf<model, "dev/R3">();
	ids[4] = ts::idOf<model, "dev/R4">();
	ids[5] = ts::idOf<model, "dev/R5">();
	ids[6] = ts::idOf<model, "dev/R6">();
	ids[7] = ts::idOf<model, "dev/R7">();
	std::array<std::byte, 64> body{};
	const auto built = ew::read_many::writeRequest(body, ids);
	expect(built.status == ew::Status::Ok, "read many request");
	encodedFrame(ew::Operation::ReadMany, 0, std::span<const std::byte>(body).first(built.written),
	             512);
}

// 32 items: eight each of Write, Command, Service (a 7-byte struct each) and Read.
void prepareBatch()
{
	const auto value = configBytes();
	std::array<ew::batch::RequestItem, 32> items{};
	for (std::size_t i = 0; i < 32; ++i) {
		switch (i % 4) {
			case 0:
				items[i] = {ew::Operation::FieldWrite, configId, value};
				break;
			case 1:
				items[i] = {ew::Operation::Command, acceptId, value};
				break;
			case 2:
				items[i] = {ew::Operation::Service, echoId, value};
				break;
			default:
				items[i] = {ew::Operation::FieldRead, configId, {}};
				break;
		}
	}
	std::array<std::byte, 460> body{};
	const auto built = ew::batch::writeRequest(body, items);
	expect(built.status == ew::Status::Ok, "batch request");
	encodedFrame(ew::Operation::Batch, 0, std::span<const std::byte>(body).first(built.written),
	             1500);
}

en::BasicListSubscriber<8> subscriber;

void prepareSubscribe()
{
	const std::array<lists::Item, 8> items{{{ts::idOf<model, "dev/R0">(), 0, 4},
	                                        {ts::idOf<model, "dev/R1">(), 0, 4},
	                                        {ts::idOf<model, "dev/R2">(), 0, 4},
	                                        {ts::idOf<model, "dev/R3">(), 0, 4},
	                                        {ts::idOf<model, "dev/R4">(), 0, 4},
	                                        {ts::idOf<model, "dev/R5">(), 0, 4},
	                                        {ts::idOf<model, "dev/R6">(), 0, 4},
	                                        {ts::idOf<model, "dev/R7">(), 0, 4}}};
	expect(subscriber.start({.mode = lists::Mode::Every, .periodMs = 100, .leaseMs = 60000}, items,
	                        session, 4, server.push().capability()),
	       "subscribe start");
	const auto packet = subscriber.due(0);
	expect(!packet.empty() && packet.size() <= frame.size(), "subscribe packet");
	for (std::size_t i = 0; i < packet.size(); ++i)
		frame[i] = packet[i];
	frameSize = packet.size();
}

void push()
{
	clockMs += 1000;
	flush();
}
} // namespace

extern "C" int main()
{
	expect(server.fault() == tcp::DeviceServerFault::None, "server fault");
	server.accept();
	const auto calibration = measured(thousand);
	expect(calibration >= 1024 && calibration <= 1024 + 64, "painting method");
	print("STACK calibration-1024 ");
	printNumber(calibration);
	print("\n");
	run("resource-list", list);
	run("resource-read-descriptor", readDescriptor);
	run("session-write", bindSession);
	prepareFieldRead();
	run("field-read", fieldRead, [] {
		checkEncodedReply("field read reply", 7);
	});
	prepareFieldWrite();
	run("field-write", fieldRead, [] {
		checkEncodedReply("field write reply", 0);
	});
	prepareCommand();
	run("command", fieldRead, [] {
		checkEncodedReply("command reply", 0);
	});
	prepareService();
	run("service", fieldRead, [] {
		checkEncodedReply("service reply", 7);
	});
	prepareReadMany();
	run("read-many-8", fieldRead, [] {
		checkEncodedReply("read many reply", 8 * 4);
	});
	prepareBatch();
	run("batch-32", fieldRead, [] {
		checkEncodedReply("batch reply", 32 * 12);
	});
	prepareSubscribe();
	run("subscribe-write", fieldRead);
	run("push", push, [] {
		// One push of the eight Fields: 41 bytes and eight values of four.
		expect(replies == 1 && lastReplySize == lists::pushHeaderBytes + 8 * 4, "push frame");
	});
	print(failures == 0 ? "RESULT ok\n" : "RESULT failed\n");
	finish(failures == 0 ? 0 : 1);
}

// Start-up: vector table, FPU, bss, constructors.
extern "C" {
extern std::uint32_t _sbss[], _ebss[], _estack[];
void __libc_init_array();

void _init()
{}

void _fini()
{}

[[noreturn]] void Fault()
{
	print("FAULT\n");
	finish(2);
}

[[noreturn]] void Reset()
{
	*reinterpret_cast<volatile std::uint32_t*>(0xE000ED88) |= 0xFu << 20; // CPACR: the FPU on
	asm volatile("dsb\n isb");
	for (std::uint32_t* p = _sbss; p < _ebss; ++p)
		*p = 0;
	__libc_init_array();
	finish(static_cast<std::uint32_t>(main()));
}

__attribute__((section(".isr_vector"), used)) void (*const vectors[16])() = {
    reinterpret_cast<void (*)()>(_estack),
    Reset,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault,
    Fault};
}
