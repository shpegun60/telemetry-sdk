/*
 * @file Subscription.hpp
 * @brief Device-pushed values on the device: /telemetry/subscribe.bin and the push pump.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * doc/DevicePushedValues.md. SubscriptionEndpoint serves subscribe.bin - its
 * capability on read, the host's subscription on write - and makes push
 * frames in a buffer of its own when the application calls pump(). The
 * application owns the loop, the clock and the transmitter: pump(now, free)
 * returns the frame to send, or nothing; a push due while the transmitter is
 * busy is skipped, never queued, and the next one carries newer values (the
 * sequence shows the gap). A subscription belongs to the bound session and
 * ends with it, or when its lease runs out. No allocation, no thread.
 */
#ifndef TELEMETRY_INTEGRATION_ENCODED_SUBSCRIPTION_HPP
#define TELEMETRY_INTEGRATION_ENCODED_SUBSCRIPTION_HPP
#pragma once

#include <resource/BytesFile.hpp>
#include <resource/FileSystem.hpp>
#include <telemetry/encoded/ReadMany.hpp>
#include <wire/SubscribeWire.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace telemetry::integration::encoded {

// Public methods:
// - file(): The subscribe.bin entry for the device's file table.
// - bind(), end(): The session pushes belong to; its end ends the subscription.
// - pump(): The push to send now, or nothing.
// - active(), subscription(), sequence(): State, for the application and its checks.
class SubscriptionEndpoint {
	using Wire = protocol::encoded::subscribe::Subscription;
	using Capability = protocol::encoded::subscribe::Capability;
	using Mode = protocol::encoded::subscribe::Mode;
	static constexpr std::size_t headerBytes = protocol::encoded::headerBytes;
	static constexpr std::size_t maxItems = protocol::encoded::subscribe::maxItems;

	struct File {
		SubscriptionEndpoint& owner;

		resource::FileSize size() const noexcept
		{
			return protocol::encoded::subscribe::capabilityBytes;
		}

		resource::ReadResult read(resource::Cursor cursor, resource::Output bytes) const noexcept
		{
			std::array<std::byte, protocol::encoded::subscribe::capabilityBytes> image{};
			(void)protocol::encoded::subscribe::writeCapability(image, owner.capability_);
			return resource::BytesFile{std::span<const std::byte>{image}}.read(cursor, bytes);
		}

		resource::WriteResult write(resource::Cursor cursor, resource::Input bytes,
		                            bool final) noexcept
		{
			if (cursor != 0 || !final || !owner.accept(bytes))
				return {resource::Status::InvalidData, cursor};
			const auto size = static_cast<std::uint32_t>(bytes.size());
			return {resource::Status::Ok, size, size, true};
		}
	};

public:
	// What the device offers; the push buffer must hold capability.pushBytes.
	struct Limits {
		std::uint32_t minPeriodMs = 10;
		std::uint32_t minLeaseMs = 500;
		std::uint32_t maxLeaseMs = 60000;
		std::uint16_t maxItems = static_cast<std::uint16_t>(protocol::encoded::subscribe::maxItems);
		std::uint8_t modes =
		    protocol::encoded::subscribe::modeEvery | protocol::encoded::subscribe::modeChanged;
	};

	// The Model, its owners, the buffer and the Workspace are borrowed and must
	// outlive the endpoint; calls are serialized with the server's.
	SubscriptionEndpoint(ModelView model, std::span<std::byte> pushBuffer, Workspace& workspace,
	                     Limits limits) noexcept
	    : model_(model), buffer_(pushBuffer), workspace_(workspace), file_{*this}
	{
		const auto pushBytes = pushBuffer.size() < protocol::encoded::subscribe::maxPushBytes
		                           ? pushBuffer.size()
		                           : protocol::encoded::subscribe::maxPushBytes;
		capability_ = {limits.maxItems,
		               limits.minPeriodMs,
		               limits.minLeaseMs,
		               limits.maxLeaseMs,
		               static_cast<std::uint16_t>(pushBytes),
		               limits.modes};
		valid_ = protocol::encoded::subscribe::valid(capability_);
	}

	SubscriptionEndpoint(ModelView model, std::span<std::byte> pushBuffer,
	                     Workspace& workspace) noexcept
	    : SubscriptionEndpoint(model, pushBuffer, workspace, Limits{})
	{}

	SubscriptionEndpoint(const SubscriptionEndpoint&) = delete;
	SubscriptionEndpoint& operator=(const SubscriptionEndpoint&) = delete;

	[[nodiscard]] resource::FileEntry file() noexcept
	{
		return resource::file("/telemetry/subscribe.bin", file_);
	}

	// Whether the limits and the buffer make a usable capability.
	[[nodiscard]] bool valid() const noexcept
	{
		return valid_;
	}

	[[nodiscard]] const Capability& capability() const noexcept
	{
		return capability_;
	}

	// The session pushes carry: the TCP connection's, or the serial link's.
	// A new session ends any subscription of the previous one.
	void bind(std::uint32_t session) noexcept
	{
		if (session != session_)
			end();
		session_ = session;
	}

	// The session ended (the connection closed): so does its subscription.
	void end() noexcept
	{
		subscription_ = {};
		active_ = false;
		restart_ = false;
	}

	[[nodiscard]] bool active() const noexcept
	{
		return active_;
	}

	[[nodiscard]] const Wire& subscription() const noexcept
	{
		return subscription_;
	}

	// The last push's sequence; a push skipped for a busy transmitter counts.
	[[nodiscard]] std::uint32_t sequence() const noexcept
	{
		return sequence_;
	}

	// The push to send now, or nothing. Call it as often as the application
	// likes with one u32 millisecond clock; transmitterFree false skips a push
	// that is due (the sequence still moves on). The frame lives in the push
	// buffer until the next call.
	[[nodiscard]] std::span<const std::byte> pump(std::uint32_t now, bool transmitterFree) noexcept
	{
		if (!active_)
			return {};
		if (restart_) {
			// A subscription written (or renewed) since the last call starts now.
			leaseStart_ = now;
			if (fresh_) {
				nextDue_ = now;
				lastSent_ = now;
				fresh_ = false;
			}
			restart_ = false;
		}
		if (now - leaseStart_ >= subscription_.leaseMs) {
			end();
			return {};
		}
		if (static_cast<std::int32_t>(now - nextDue_) < 0)
			return {};
		nextDue_ = now + subscription_.periodMs;
		const auto body = buffer_.subspan(headerBytes);
		const auto read = readManyEncoded(model_, subscription_.items(), body, workspace_);
		if (read.dispatch != DispatchStatus::Ok)
			return {};
		std::uint32_t bytes = read.written;
		if (subscription_.mode == Mode::Changed) {
			bytes = changedOnly(body.first(read.written), !transmitterFree);
			const bool heartbeat = now - lastSent_ >= subscription_.heartbeatMs;
			if (bytes == 2 && !heartbeat)
				return {};
		}
		++sequence_;
		if (sequence_ == 0)
			sequence_ = 1;
		if (!transmitterFree)
			return {};
		const auto header =
		    protocol::encoded::subscribe::writePushHeader(buffer_, session_, sequence_, bytes);
		if (!header)
			return {};
		lastSent_ = now;
		return buffer_.first(header.written);
	}

private:
	// A written subscription, held to the capability and the Model: every id
	// a Field ReadMany admits (a scalar or an enum of 1, 2, 4 or 8 bytes).
	bool accept(resource::Input bytes) noexcept
	{
		if (!valid_ || session_ == 0)
			return false;
		const auto parsed = protocol::encoded::subscribe::parseSubscription(bytes);
		if (!parsed)
			return false;
		const auto& wanted = parsed.subscription;
		if (wanted.mode == Mode::Off || wanted.count == 0) {
			end();
			return true;
		}
		const auto bit = wanted.mode == Mode::Every ? protocol::encoded::subscribe::modeEvery
		                                            : protocol::encoded::subscribe::modeChanged;
		if ((capability_.modes & bit) == 0 || wanted.count > capability_.maxItems ||
		    wanted.periodMs < capability_.minPeriodMs || wanted.leaseMs < capability_.minLeaseMs ||
		    wanted.leaseMs > capability_.maxLeaseMs)
			return false;
		std::size_t replyBytes = 2;
		for (const auto id : wanted.items()) {
			const auto* entry = model_.fields.find(id);
			const auto type = model_.fieldTypeId(id);
			if (entry == nullptr || !type)
				return false;
			const auto kind = model_.types.data[*type].kind;
			const auto width = entry->wireBytes;
			if ((kind != TypeKind::Scalar && kind != TypeKind::Enum) ||
			    (width != 1 && width != 2 && width != 4 && width != 8))
				return false;
			replyBytes += 8 + width;
		}
		if (headerBytes + replyBytes > capability_.pushBytes)
			return false;
		const bool same = active_ && wanted.mode == subscription_.mode &&
		                  wanted.count == subscription_.count && wanted.ids == subscription_.ids;
		subscription_ = wanted;
		if (!same) {
			// Another subscription starts over: every item is news to it.
			lastLength_.fill(unknownLength);
			fresh_ = true;
		}
		active_ = true;
		restart_ = true;
		return true;
	}

	static constexpr std::uint8_t unknownLength = 0xff;

	// Keep only the records whose status or bytes changed since the last push
	// that went out; a skipped push keeps them news. Returns the body's size.
	std::uint32_t changedOnly(std::span<std::byte> body, bool skipped) noexcept
	{
		std::size_t read = 2, write = 2;
		std::uint16_t kept = 0;
		for (std::size_t i = 0; i < subscription_.count && read + 8 <= body.size(); ++i) {
			const auto status = std::to_integer<std::uint8_t>(body[read + 4]);
			const auto length =
			    static_cast<std::size_t>(std::to_integer<unsigned>(body[read + 6]) |
			                             (std::to_integer<unsigned>(body[read + 7]) << 8));
			const auto record = 8 + length;
			bool changed = lastLength_[i] == unknownLength || lastStatus_[i] != status ||
			               lastLength_[i] != length;
			for (std::size_t b = 0; !changed && b < length; ++b)
				changed = last_[i][b] != body[read + 8 + b];
			if (changed) {
				if (!skipped) {
					lastStatus_[i] = status;
					lastLength_[i] = static_cast<std::uint8_t>(length);
					for (std::size_t b = 0; b < length && b < 8; ++b)
						last_[i][b] = body[read + 8 + b];
				}
				for (std::size_t b = 0; b < record; ++b)
					body[write + b] = body[read + b];
				write += record;
				++kept;
			}
			read += record;
		}
		body[0] = std::byte(kept & 0xffu);
		body[1] = std::byte(kept >> 8);
		return static_cast<std::uint32_t>(write);
	}

	ModelView model_;
	std::span<std::byte> buffer_;
	Workspace& workspace_;
	File file_;
	Capability capability_{};
	bool valid_ = false;
	Wire subscription_{};
	std::uint32_t session_ = 0;
	bool active_ = false;
	bool restart_ = false;
	bool fresh_ = false;
	std::uint32_t leaseStart_ = 0;
	std::uint32_t nextDue_ = 0;
	std::uint32_t lastSent_ = 0;
	std::uint32_t sequence_ = 0;
	std::array<std::array<std::byte, 8>, maxItems> last_{};
	std::array<std::uint8_t, maxItems> lastLength_{};
	std::array<std::uint8_t, maxItems> lastStatus_{};
};

} // namespace telemetry::integration::encoded

#endif // TELEMETRY_INTEGRATION_ENCODED_SUBSCRIPTION_HPP
