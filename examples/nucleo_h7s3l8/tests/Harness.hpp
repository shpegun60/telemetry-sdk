/*
 * @file Harness.hpp
 * @brief The host checks' two ends of the real COBS link, a held UART, and no C++ heap.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TESTS_HARNESS_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TESTS_HARNESS_HPP
#pragma once
#include "ServerLoop.hpp"
#include <resource/protocol/Packets.hpp>
#include <telemetry/runtime/RuntimeSchema.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace {
unsigned checks = 0;
#define CHECK(value)                                                                               \
	do {                                                                                           \
		++checks;                                                                                  \
		if (!(value)) {                                                                            \
			std::fprintf(stderr, "H7S host check %u line %d: %s\n", checks, __LINE__, #value);     \
			std::abort();                                                                          \
		}                                                                                          \
	} while (false)
using Link = cobs::Endpoint<wire::Pool<4, 1>, telemetry::integration::serial::FrameFormat>;
namespace rc = resource::protocol::client;
namespace ew = telemetry::protocol::encoded;
using Input = resource::Input;

struct Physical {
	bool busy = false, failNext = false;
	std::span<const std::uint8_t> borrowed;
	Link* peer = nullptr;

	bool tx_busy() const noexcept
	{
		return busy;
	}

	bool send(std::span<const std::uint8_t> bytes) noexcept
	{
		if (busy || failNext) {
			failNext = false;
			return false;
		}
		busy = true;
		borrowed = bytes;
		return true;
	}

	void complete() noexcept
	{
		CHECK(busy && !borrowed.empty());
		for (const auto byte : borrowed)
			peer->consume({&byte, 1});
		borrowed = {};
		busy = false; // models actual UART TC, not merely DMA count == 0
	}
};

struct Feeder {
	enum Mode {
		Valid,
		Corrupt,
		Truncated
	} mode = Valid;

	Link* peer;

	bool busy() const noexcept
	{
		return false;
	}

	bool send(std::span<const std::uint8_t> bytes) noexcept
	{
		for (std::size_t i = 0; i < bytes.size(); ++i) {
			if (mode == Truncated && i + 1 == bytes.size())
				break;
			auto byte = bytes[i];
			// TEQ1's four nonzero magic bytes occupy an unchanged COBS data run.
			// Alter data, not a COBS code or delimiter, to require a CRC failure.
			if (mode == Corrupt && i + 3 < bytes.size() && bytes[i] == 'T' && bytes[i + 1] == 'E' &&
			    bytes[i + 2] == 'Q' && bytes[i + 3] == '1')
				byte ^= 1;
			peer->consume({&byte, 1});
		}
		mode = Valid;
		return true;
	}
};

struct Harness {
	Link board, host;
	Physical uart{false, false, {}, &host};
	Feeder source{Feeder::Valid, &board};
	nucleo_demo::ServerLoop<Physical, Link> loop{uart, board};

	Harness()
	{
		CHECK(board.bind(tiny::bind<&Physical::send>(uart), tiny::bind<&Physical::tx_busy>(uart)));
		CHECK(host.bind(tiny::bind<&Feeder::send>(source), tiny::bind<&Feeder::busy>(source)));
		nucleo_demo::status = {0, 0, 0, 0, true};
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
		CHECK(loop.step(30) == nucleo_demo::Action::Dispatched);
		CHECK(loop.step(31) == nucleo_demo::Action::Sent);
		uart.complete();
		board.poll(32);
		auto result = host.pop_packet();
		CHECK(bool(result));
		return result;
	}
};

Input input(const Link::Packet& packet)
{
	return {reinterpret_cast<const std::byte*>(packet.data().data()), packet.data().size()};
}

// The host's discovery under session, as SerialTransport::open(Opening::encoded())
// makes it: a LIST from cursor 0, then session.bin takes the session, which
// starts the connection. (It reads the descriptor too; the board does not
// require it.)
[[maybe_unused]] void open(Harness& h, std::uint32_t session)
{
	std::array<std::byte, 32> request{};
	const auto list = rc::makeList(request, 0);
	h.request(Input{request}.first(list.written));
	{
		const auto packet = h.reply();
		CHECK(bool(rc::parseList(input(packet))));
	}
	const std::array<std::byte, 4> bytes{
	    std::byte(session & 0xffu), std::byte((session >> 8) & 0xffu),
	    std::byte((session >> 16) & 0xffu), std::byte((session >> 24) & 0xffu)};
	const auto write = rc::makeWrite(request, 1, 0, bytes, true);
	h.request(Input{request}.first(write.written));
	{
		const auto packet = h.reply();
		const auto reply = rc::parseWrite(input(packet), 4);
		CHECK(reply && reply.response.status == resource::Status::Ok);
	}
}
} // namespace

void* operator new(std::size_t)
{
	std::abort();
}

void* operator new[](std::size_t)
{
	std::abort();
}

void operator delete(void*) noexcept
{
	std::abort();
}

void operator delete[](void*) noexcept
{
	std::abort();
}

void operator delete(void*, std::size_t) noexcept
{
	std::abort();
}

void operator delete[](void*, std::size_t) noexcept
{
	std::abort();
}
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TESTS_HARNESS_HPP
