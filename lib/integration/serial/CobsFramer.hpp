/*
 * @file CobsFramer.hpp
 * @brief The serial profile's client framer: COBS frames with a length and a CRC.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * Resource and Encoded packets travel as the frames of the existing COBS
 * endpoint (FrameFormat: a 16-bit length, CRC-16, bodies up to maxBodyBytes).
 * encode() has the endpoint build one frame into the caller's buffer, and
 * reply framing is the endpoint's own receiver.
 *
 * A COBS stream resynchronises at every delimiter, so this framer differs from
 * the Framer contract in one way: a damaged frame (bad CRC, wrong length, too
 * long) is dropped inside feed() and the next frame is read as usual; the
 * caller's deadline ends the exchange it belonged to. Invalid is reached only
 * after close(). Frames carry their own boundaries, so a reply needs no mode:
 * expect() accepts an Encoded reply always, and a Resource reply only at a
 * frame boundary, so a request is never sent behind the stump of a frame the
 * line left half written.
 *
 * Needs the COBS source tree on its include path (qt_serial_transport has it).
 */
#ifndef TELEMETRY_INTEGRATION_SERIAL_COBS_FRAMER_HPP
#define TELEMETRY_INTEGRATION_SERIAL_COBS_FRAMER_HPP
#pragma once

#include <integration/link/Framer.hpp>
#include <integration/serial/Profile.hpp>
#include <cobs/Cobs.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <optional>
#include <span>

namespace telemetry::integration::serial {
class CobsFramer final : public link::Framer {
public:
	CobsFramer()
	{
		restart();
	}

	[[nodiscard]] std::size_t maxFrameBytes() const noexcept override
	{
		return maxBodyBytes;
	}

	[[nodiscard]] std::size_t maxEncodedBytes(std::size_t packetBytes) const noexcept override
	{
		return packetBytes != 0 && packetBytes <= maxBodyBytes
		           ? FrameFormat::tx_storage_size_for_capacity(packetBytes)
		           : 0;
	}

	[[nodiscard]] std::size_t encode(link::Input packet, link::Output out) noexcept override
	{
		const auto bound = maxEncodedBytes(packet.size());
		if (!endpoint_ || bound == 0 || out.size() < bound)
			return 0;
		auto message = endpoint_->make_message(packet.size());
		if (!message ||
		    !message.append_bytes(std::span<const std::uint8_t>{
		        reinterpret_cast<const std::uint8_t*>(packet.data()), packet.size()}))
			return 0;
		sink_ = out;
		written_ = 0;
		const auto result = endpoint_->send(message);
		// A refused Message stays encoded inside the endpoint; give it back
		// before anything can close the endpoint. Retrying would duplicate bytes.
		message = {};
		endpoint_->poll(0);
		sink_ = {};
		return result == wire::SendResult::Sent ? written_ : 0;
	}

	[[nodiscard]] link::Feed feed(link::Input bytes) noexcept override
	{
		if (!endpoint_ || ready_)
			return {link::Status::Invalid, 0};
		if (bytes.empty())
			return {};
		// A frame ends at a delimiter and nowhere else: read up to the first.
		const auto end = std::find(bytes.begin(), bytes.end(), std::byte{0});
		const auto count = static_cast<std::size_t>(end - bytes.begin()) + (end != bytes.end());
		endpoint_->consume(std::span<const std::uint8_t>{
		    reinterpret_cast<const std::uint8_t*>(bytes.data()), count});
		atDelimiter_ = end != bytes.end();
		if (!endpoint_->has_packet())
			return {link::Status::NeedMore, count};
		ready_.emplace(endpoint_->pop_packet());
		return {link::Status::Ready, count};
	}

	[[nodiscard]] link::Input frame() const noexcept override
	{
		if (!ready_)
			return {};
		const auto body = ready_->data();
		return {reinterpret_cast<const std::byte*>(body.data()), body.size()};
	}

	void release() noexcept override
	{
		ready_.reset();
	}

	[[nodiscard]] bool expect(link::Expect reply, resource::protocol::Op) noexcept override
	{
		if (!endpoint_)
			return false;
		return reply == link::Expect::EncodedReply || (!ready_ && atDelimiter_);
	}

	void close() noexcept override
	{
		ready_.reset();
		endpoint_.reset();
	}

	void reset() noexcept override
	{
		ready_.reset();
		restart();
	}

private:
	using Endpoint = cobs::Endpoint<wire::Pool<2, 2>, FrameFormat>;

	// A new endpoint starts with no frame in progress: the receiver of the old
	// one may be discarding up to a delimiter that will not come.
	void restart()
	{
		endpoint_ = std::make_unique<Endpoint>();
		atDelimiter_ = true;
		const auto bound = endpoint_->bind(Endpoint::Sender{tiny::bind<&CobsFramer::take>(*this)},
		                                   Endpoint::BusyQuery{tiny::bind<&CobsFramer::busy>(*this)});
		if (!bound)
			endpoint_.reset();
	}

	// The endpoint's sender: the frame is copied out at once and the endpoint's
	// block is free again, which busy() says.
	[[nodiscard]] bool take(std::span<const std::uint8_t> frame)
	{
		if (frame.size() > sink_.size())
			return false;
		std::memcpy(sink_.data(), frame.data(), frame.size());
		written_ = frame.size();
		return true;
	}

	[[nodiscard]] bool busy() const
	{
		return false;
	}

	std::unique_ptr<Endpoint> endpoint_;
	std::optional<Endpoint::Packet> ready_;
	link::Output sink_{};
	std::size_t written_ = 0;
	bool atDelimiter_ = true;
};
} // namespace telemetry::integration::serial
#endif
