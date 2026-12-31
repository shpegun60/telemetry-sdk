/*
 * The owner loop of a DeviceServer, as lib/integration/tcp/README.md shows it.
 *
 * The code between the `loop:begin` and `loop:end` markers is the README's
 * block, byte for byte (tests/docs/run.py compares them). The rest is a
 * fake socket that is writable or not on demand, a fake chip with a number, and
 * checks that one chunk carrying two requests loses none of them when the socket
 * is not writable, and that the device's ID is its chip's number.
 * It prints "Device server loop guide: N checks passed".
 *
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
#include <resource/protocol/Packets.hpp>
#include <telemetry/Device.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>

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
std::array<std::byte, 2048> lastReply{};
std::size_t lastReplyBytes = 0;

std::uint32_t nowMs() noexcept
{
	return 0;
}

bool socketWritable() noexcept
{
	return writable;
}

void socketSend(std::span<const std::byte> bytes) noexcept
{
	lastReplyBytes = std::min(bytes.size(), lastReply.size());
	std::copy_n(bytes.begin(), lastReplyBytes, lastReply.begin());
	++replies;
}

// The fake chip: ST's HAL gives the real one's number by the same names.
std::array<std::uint32_t, 3> chipNumber{0x00340021, 0x32335104, 0x36393538};

std::uint32_t HAL_GetUIDw0() noexcept
{
	return chipNumber[0];
}

std::uint32_t HAL_GetUIDw1() noexcept
{
	return chipNumber[1];
}

std::uint32_t HAL_GetUIDw2() noexcept
{
	return chipNumber[2];
}
} // namespace

// clang-format off: the README quotes this block as written
// loop:begin
#include <integration/tcp/DeviceServer.hpp>
#include <integration/telemetry/v3/IdentityFile.hpp>
namespace tcp = telemetry::integration::tcp;
namespace id = telemetry::protocol::identity;

resource::telemetry::v3::IdentityFile identity;   // which device this is

// Made once, for the device's whole run.
tcp::DeviceServer<model, {.files = 2, .pushFields = 32}> server{
    resource::file(id::path, identity), resource::file("/logs/events.csv", eventLog)};

bool begin() {                                    // once, before the first connection
    // The chip's own number, another one in every STM32: the one place to change for another chip.
    const std::array<std::uint32_t, 3> chip{HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2()};
    std::array<char, id::maxText> text{};
    return identity.set(id::hexId(std::as_bytes(std::span(chip)), text), "Lamp", "LAMP-1", "1.0");
}

std::array<std::span<const std::byte>, 4> queue;  // chunks received and not yet taken, oldest first
std::size_t queued = 0;                           // each chunk's storage stays valid until taken

void flush() {                                    // sends what is due and waits
    for (auto out = server.outgoing(nowMs(), socketWritable()); !out.empty();
         out = server.outgoing(nowMs(), socketWritable())) {
        socketSend(out);                          // the transport takes a copy
        server.sent();
    }
}

void pump() {                                     // after every receive and from the main loop
    flush();
    while (queued != 0) {
        const auto fed = server.receive(queue[0]);   // at most one request
        queue[0] = queue[0].subspan(fed.consumed);
        flush();
        if (queue[0].empty()) {                   // taken: the next chunk follows it
            for (std::size_t i = 1; i < queued; ++i)
                queue[i - 1] = queue[i];
            --queued;
        }
        if (fed.status == tcp::Status::Blocked)
            return;                               // a reply waits: the rest stays queued
        if (fed.status != tcp::Status::Ready && fed.status != tcp::Status::NeedMore) {
            queued = 0;                           // closed: drop what is left
            return;
        }
    }
}

void accepted() {                                 // each new connection, before its bytes
    server.accept();
    queued = 0;
}

bool received(std::span<const std::byte> chunk) { // false: full, offer it again after pump()
    if (queued == queue.size())
        return false;
    queue[queued++] = chunk;                      // after what is held, never instead of it
    pump();
    return true;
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

// The ID as a host finds it: the files are listed, then identity.bin is read.
std::string servedId()
{
	namespace files = resource::protocol::client;
	std::array<std::byte, 16> request{};
	const auto ask = [&request](files::BuildResult built) {
		received(std::span<const std::byte>(request).first(built.written));
		return std::span<const std::byte>(lastReply).first(lastReplyBytes);
	};
	const auto list = files::parseList(ask(files::makeList(request, 0)));
	resource::FileIndex index = 0;
	for (const auto path : list.response.paths) {
		if (path == id::path) {
			const auto file = files::parseRead(ask(files::makeRead(request, index, 0)));
			id::Identity found;
			return id::parse(file.response.data, found) == id::Problem::None ? std::string(found.id)
			                                                                 : "none";
		}
		++index;
	}
	return "not listed";
}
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
	CHECK(received(two));
	CHECK(replies == 0);                        // nothing could be sent yet
	CHECK(queued == 1 && queue[0].size() == 9); // the second request was kept, not dropped
	// A third request arrives in another chunk while the second still waits.
	std::array<std::byte, 9> third{};
	third[0] = std::byte{1};
	CHECK(received(third) && replies == 0 && queued == 2);
	writable = true;
	pump();              // the main loop's next turn
	CHECK(replies == 3); // all three requests were answered
	CHECK(queued == 0);

	// With a writable socket the same chunk is answered in one call.
	accepted();
	replies = 0;
	received(two);
	CHECK(replies == 2 && queued == 0);

	// A request split over two chunks needs no help from the loop.
	accepted();
	replies = 0;
	received(std::span<const std::byte>(two).first(4));
	CHECK(replies == 0 && queued == 0);
	received(std::span<const std::byte>(two).subspan(4, 5));
	CHECK(replies == 1 && queued == 0);

	// Before begin() the device has no ID. Then it is the chip's number: another chip,
	// another device.
	CHECK(servedId() == "none");
	CHECK(begin() && servedId() == "210034000451333238353936");
	chipNumber[0] = 0x00340022;
	CHECK(begin() && servedId() == "220034000451333238353936");

	std::printf("Device server loop guide: %u checks passed\n", checks);
	return failures == 0 ? 0 : 1;
}
