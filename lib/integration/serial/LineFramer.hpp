/*
 * @file LineFramer.hpp
 * @brief The serial profile's framer, with lists of files that start no new connection.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * A serial line keeps no connections apart, and a firmware built with an SDK
 * before 1.1.0 tells a new one by its first request, the list of files from the
 * start: hearing it, the device drops the session it has. A program asks for
 * the same list whenever it shows the files anew. So the first file is kept
 * from the connection's own list, a later list is asked for from the second
 * file on, and the first is put back before the reply is handed on.
 *
 * Private to qt_serial_transport, like the CobsFramer that does the framing.
 */
#ifndef TELEMETRY_INTEGRATION_SERIAL_LINE_FRAMER_HPP
#define TELEMETRY_INTEGRATION_SERIAL_LINE_FRAMER_HPP
#pragma once

#include "CobsFramer.hpp"
#include <cstddef>
#include <vector>

namespace telemetry::integration::serial {
class LineFramer final : public link::Framer {
public:
	[[nodiscard]] std::size_t maxFrameBytes() const noexcept override;
	[[nodiscard]] std::size_t maxEncodedBytes(std::size_t packetBytes) const noexcept override;
	[[nodiscard]] std::size_t encode(link::Input packet, link::Output out) noexcept override;
	[[nodiscard]] link::Feed feed(link::Input bytes) noexcept override;
	[[nodiscard]] link::Input frame() const noexcept override;
	void release() noexcept override;
	[[nodiscard]] bool expect(link::Expect reply,
	                          resource::protocol::Op operation) noexcept override;
	void close() noexcept override;
	void reset() noexcept override;

private:
	enum class List {
		None,
		First,
		Again
	};
	void readList();

	CobsFramer framer_;
	List list_ = List::None;       // the request the next reply answers
	std::vector<std::byte> first_; // the first file as a list carries it
	std::vector<std::byte> whole_; // a reply with the first file put back
};
} // namespace telemetry::integration::serial
#endif
