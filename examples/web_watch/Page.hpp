/*
 * What a device has for each page, whatever its web server is: whole messages in, whole messages
 * out. Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
#ifndef TELEMETRY_EXAMPLES_WEB_WATCH_PAGE_HPP
#define TELEMETRY_EXAMPLES_WEB_WATCH_PAGE_HPP
#pragma once

#include <integration/tcp/DeviceServer.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace web_watch {
// readme:begin
using telemetry::integration::tcp::Status;
using Bytes = std::span<const std::byte>;

// One for each WebSocket: made when it opens, gone when it closes.
template<const auto& model, telemetry::integration::tcp::DeviceServerOptions options>
struct Page {
	telemetry::integration::tcp::DeviceServer<model, options> server{};
	std::array<std::byte, options.rxBytes> held{}; // a message that came while an answer waited
	std::size_t holds = 0;

	// A whole binary message came. Ready: it is taken. Blocked: one waits already, offer this one
	// again after turn(), or close the connection. All else: no request, close the connection.
	Status came(Bytes message)
	{
		if (holds == 0)
			if (const auto status = server.receiveFrame(message).status; status != Status::Blocked)
				return status;
		if (holds != 0 || message.size() > held.size())
			return Status::Blocked;
		std::ranges::copy(message, held.begin());
		holds = message.size();
		return Status::Ready;
	}

	// After each message, and every few milliseconds. canSend(): the connection takes a message
	// now. send(bytes): send it, whole and binary.
	template<class CanSend, class Send>
	void turn(std::uint32_t nowMs, CanSend canSend, Send send)
	{
		for (Bytes out; !(out = server.outgoing(nowMs, canSend())).empty();) {
			send(out);
			server.sent();
			if (const auto next = std::exchange(holds, 0); next != 0)
				(void)came(Bytes(held).first(next));
		}
	}
};

// readme:end
} // namespace web_watch
#endif
