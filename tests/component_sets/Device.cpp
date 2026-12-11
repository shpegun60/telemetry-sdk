/*
 * @file Device.cpp
 * @brief A device from <telemetry/Device.hpp> alone: discovery, a session and a Field read over whole frames.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Built twice by run.py: from the source tree with lib/telemetry/DeviceSources.cpp
 * as its only SDK source, as an STM32CubeIDE project builds it, and as an
 * installed-package consumer linking Telemetry::device. Either way the device
 * answers the host's discovery - LIST, session.bin written - and a FieldRead.
 * It prints "Device set: N checks, 0 failures".
 */
#include <telemetry/Device.hpp>

#include <resource/protocol/Packets.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace tcp = telemetry::integration::tcp;
namespace rc = resource::protocol::client;
namespace ew = telemetry::protocol::encoded;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Device set check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

std::uint32_t value = 42;
unsigned resets = 0;

void reset() noexcept
{
	++resets;
}

constexpr telemetry::Model model{telemetry::group("dev", telemetry::field("Value", value)),
                                 telemetry::group("act", telemetry::command<&reset>("Reset"))};
constexpr auto valueId = telemetry::idOf<model, "dev/Value">();

tcp::DeviceServer<model> server;

using Frame = std::vector<std::byte>;

Frame answered(const Frame& frame)
{
	const auto fed = server.receiveFrame(frame);
	CHECK(fed.status == tcp::Status::Ready && fed.consumed == frame.size());
	const auto out = server.outgoing(0);
	CHECK(!out.empty());
	Frame reply(out.begin(), out.end());
	server.sent();
	return reply;
}
} // namespace

int main()
{
	Frame list(resource::protocol::wire::listRequestSize);
	CHECK(rc::makeList(list, 0).status == rc::BuildStatus::Ok);
	const auto names = answered(list);
	const auto listed = rc::parseList(names);
	CHECK(listed && listed.response.status == resource::Status::Ok);
	unsigned files = 0;
	for (const auto path : listed.response.paths)
		files += path.size() > 0;
	CHECK(files >= 4); // descriptor.bin, session.bin, read-many.bin, batch.bin

	std::array<std::byte, 4> session{std::byte{7}, std::byte{0}, std::byte{0}, std::byte{0}};
	Frame write(resource::protocol::wire::writeRequestHeaderSize + session.size());
	CHECK(rc::makeWrite(write, 1, 0, session, true).status == rc::BuildStatus::Ok);
	CHECK(rc::parseWrite(answered(write), session.size()).response.status == resource::Status::Ok);

	Frame read(ew::headerBytes);
	ew::Header header{};
	header.operation = ew::Operation::FieldRead;
	header.session = 7;
	header.requestId = 1;
	header.endpoint = valueId;
	header.expectedResponseBytes = 4;
	CHECK(ew::writeHeader(read, header) == ew::Status::Ok);
	const auto reply = answered(read);
	const auto parsed = ew::parse(reply);
	CHECK(parsed && parsed.header.reply && parsed.payload.size() == 4);
	std::uint32_t got = 0;
	std::memcpy(&got, parsed.payload.data(), 4);
	CHECK(got == 42);
	std::printf("Device set: %u checks, 0 failures\n", checks);
	return 0;
}
