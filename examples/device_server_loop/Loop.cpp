/*
 * The owner loop of a DeviceServer, as lib/integration/tcp/README.md shows it.
 *
 * The code between the `loop:begin` and `loop:end` markers is the README's
 * block, byte for byte (tests/docs/run.py compares them). The rest is a
 * fake socket that is writable or not on demand, and checks that one chunk
 * carrying two requests loses none of them when the socket is not writable.
 * It prints "Device server loop guide: N checks passed".
 *
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
#include <telemetry/Device.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>

namespace ts = telemetry;

// The device's model: one Field, as small as a model can be.
namespace {
struct Lamp {
	bool on = false;

	bool read() const noexcept
	{
		return on;
	}

	ts::WriteResult write(bool next) noexcept
	{
		on = next;
		return ts::WriteResult::Applied;
	}
};

Lamp lamp;
constexpr auto branch = ts::group("lamp", ts::field<&Lamp::read, &Lamp::write>("On", lamp));
constexpr ts::Model model{branch};

constexpr std::array logBytes{std::byte{'o'}, std::byte{'k'}};
constexpr resource::BytesFile eventLog{logBytes};

// The fake socket.
bool writable = false;
unsigned replies = 0;

std::uint32_t nowMs() noexcept
{
	return 0;
}

bool socketWritable() noexcept
{
	return writable;
}

void socketSend(std::span<const std::byte>) noexcept
{
	++replies;
}
} // namespace

// clang-format off: the README quotes this block as written
// loop:begin
#include <integration/tcp/DeviceServer.hpp>
namespace tcp = telemetry::integration::tcp;

// Made once, for the device's whole run.
tcp::DeviceServer<model, {.files = 1, .pushFields = 32}> server{
    resource::file("/logs/events.csv", eventLog)};

std::span<const std::byte> held;                // bytes received and not yet taken

void flush() {                                    // sends what is due and waits
    for (auto out = server.outgoing(nowMs(), socketWritable()); !out.empty();
         out = server.outgoing(nowMs(), socketWritable())) {
        socketSend(out);                          // the transport takes a copy
        server.sent();
    }
}

void pump() {                                     // after every receive and from the main loop
    flush();
    while (!held.empty()) {
        const auto fed = server.receive(held);    // at most one request
        held = held.subspan(fed.consumed);
        flush();
        if (fed.status == tcp::Status::Blocked)
            return;                               // a reply waits: the rest stays in `held`
        if (fed.status != tcp::Status::Ready) {
            held = {};                            // NeedMore: wait for bytes; else closed
            return;
        }
    }
}

void accepted() {                                 // each new connection, before its bytes
    server.accept();
    held = {};
}

void received(std::span<const std::byte> chunk) { // chunk stays valid until `held` is empty
    held = chunk;
    pump();
}
// loop:end
// clang-format on

namespace {
unsigned checks = 0;
int failures = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		++failures;
		std::printf("FAILED at line %d\n", line);
	}
}

#define CHECK(condition) check((condition), __LINE__)
} // namespace

int main()
{
	// Two Resource LIST requests from cursor 0 (first byte 1, nine bytes each) in one chunk.
	std::array<std::byte, 18> two{};
	two[0] = std::byte{1};
	two[9] = std::byte{1};

	CHECK(server.fault() == tcp::DeviceServerFault::None);
	accepted();
	writable = false;
	received(two);
	CHECK(replies == 0);     // nothing could be sent yet
	CHECK(held.size() == 9); // the second request was kept, not dropped
	writable = true;
	pump();              // the main loop's next turn
	CHECK(replies == 2); // both requests were answered
	CHECK(held.empty());

	// With a writable socket the same chunk is answered in one call.
	accepted();
	replies = 0;
	received(two);
	CHECK(replies == 2 && held.empty());

	// A request split over two chunks needs no help from the loop.
	accepted();
	replies = 0;
	received(std::span<const std::byte>(two).first(4));
	CHECK(replies == 0 && held.empty());
	received(std::span<const std::byte>(two).subspan(4, 5));
	CHECK(replies == 1 && held.empty());

	std::printf("Device server loop guide: %u checks passed\n", checks);
	return failures == 0 ? 0 : 1;
}
