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
 * returns the frame to send, or nothing. A push that falls due while the
 * transmitter is busy waits until it is free and is made then, of the values as
 * they are at that moment; nothing is queued. Busy for a whole period more, it
 * gives its place to the next one, and the sequence shows the gap. A
 * subscription belongs to the bound session and ends with it, or when its lease
 * runs out. No allocation, no thread.
 *
 * How many Fields one subscription names is the endpoint's own:
 * BasicSubscriptionEndpoint<N> holds N (14 bytes each), SubscriptionEndpoint
 * holds ReadMany's 32, and the capability tells the host. The push buffer's
 * size is the largest push, up to 65535 bytes.
 */
#ifndef TELEMETRY_INTEGRATION_ENCODED_SUBSCRIPTION_HPP
#define TELEMETRY_INTEGRATION_ENCODED_SUBSCRIPTION_HPP
#pragma once

#include <resource/BytesFile.hpp>
#include <resource/FileSystem.hpp>
#include <telemetry/Config.hpp>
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
// - active(), subscription(), items(), sequence(): State, for the application and its checks.
template<std::size_t Capacity>
class BasicSubscriptionEndpoint {
	using Wire = protocol::encoded::subscribe::Subscription;
	using Capability = protocol::encoded::subscribe::Capability;
	using Mode = protocol::encoded::subscribe::Mode;
	static constexpr std::size_t headerBytes = protocol::encoded::headerBytes;
	static_assert(Capacity >= 1 && Capacity <= protocol::encoded::subscribe::wireMaxItems,
	              "a subscription names 1 to 16377 Fields");

	struct File {
		BasicSubscriptionEndpoint& owner;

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
	// What the device offers. maxItems is at most Capacity; the push buffer's
	// size is the capability's pushBytes.
	struct Limits {
		std::uint32_t minPeriodMs = 10;
		std::uint32_t minLeaseMs = 500;
		std::uint32_t maxLeaseMs = 60000;
		std::uint16_t maxItems = static_cast<std::uint16_t>(Capacity);
		std::uint8_t modes =
		    protocol::encoded::subscribe::modeEvery | protocol::encoded::subscribe::modeChanged;
	};

	// The Model, its owners, the buffer and the Workspace are borrowed and must
	// outlive the endpoint; calls are serialized with the server's.
	BasicSubscriptionEndpoint(ModelView model, std::span<std::byte> pushBuffer,
	                          Workspace& workspace, Limits limits) noexcept
	    : model_(model), buffer_(pushBuffer), workspace_(workspace), file_{*this}
	{
		const auto pushBytes = pushBuffer.size() < protocol::encoded::subscribe::wireMaxPushBytes
		                           ? pushBuffer.size()
		                           : protocol::encoded::subscribe::wireMaxPushBytes;
		buffer_ = pushBuffer.first(pushBytes);
		capability_ = {limits.maxItems,
		               limits.minPeriodMs,
		               limits.minLeaseMs,
		               limits.maxLeaseMs,
		               static_cast<std::uint16_t>(pushBytes),
		               limits.modes};
		valid_ = limits.maxItems <= Capacity && protocol::encoded::subscribe::valid(capability_);
	}

	BasicSubscriptionEndpoint(ModelView model, std::span<std::byte> pushBuffer,
	                          Workspace& workspace) noexcept
	    : BasicSubscriptionEndpoint(model, pushBuffer, workspace, Limits{})
	{}

	BasicSubscriptionEndpoint(const BasicSubscriptionEndpoint&) = delete;
	BasicSubscriptionEndpoint& operator=(const BasicSubscriptionEndpoint&) = delete;

	[[nodiscard]] resource::FileEntry file() noexcept
	{
		return resource::file(protocol::encoded::subscribe::path, file_);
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
		count_ = 0;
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

	// The subscribed Fields' ids, in the order the pushes carry them.
	[[nodiscard]] std::span<const std::uint32_t> items() const noexcept
	{
		return {ids_.data(), count_};
	}

	// The last push's sequence; one whose whole period the transmitter was busy counts.
	[[nodiscard]] std::uint32_t sequence() const noexcept
	{
		return sequence_;
	}

	// The push to send now, or nothing. Call it as often as the application
	// likes with one u32 millisecond clock, from the owner loop and never from
	// an interrupt (it runs the getters); transmitterFree false keeps a push
	// that is due for the next call, so it does not matter whether a loop asks
	// all the time or only when it can send. The frame lives in the push buffer
	// until the next call.
	[[nodiscard]] std::span<const std::byte> pump(std::uint32_t now, bool transmitterFree) noexcept
	{
		TELEMETRY_ASSERT_OWNER();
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
		if (!transmitterFree) {
			missPeriods(now);
			return {};
		}
		nextDue_ = now + subscription_.periodMs;
		const auto body = buffer_.subspan(headerBytes);
		const auto written = readAll(body);
		if (written == 0)
			return {};
		std::uint32_t bytes = written;
		if (subscription_.mode == Mode::Changed) {
			bytes = changedOnly(body.first(written));
			const bool heartbeat = now - lastSent_ >= subscription_.heartbeatMs;
			if (bytes == 2 && !heartbeat)
				return {};
		}
		count(1);
		const auto header =
		    protocol::encoded::subscribe::writePushHeader(buffer_, session_, sequence_, bytes);
		if (!header)
			return {};
		lastSent_ = now;
		return buffer_.first(header.written);
	}

private:
	void count(std::uint32_t pushes) noexcept
	{
		sequence_ += pushes;
		if (sequence_ == 0)
			sequence_ = 1;
	}

	// The transmitter is busy and a push due. Each whole period that goes by so makes
	// the next one due in its place; of Every one push was missed then, of Changed
	// nothing, for what changed is news until it went out.
	void missPeriods(std::uint32_t now) noexcept
	{
		const auto periods =
		    subscription_.periodMs != 0 ? (now - nextDue_) / subscription_.periodMs : 0;
		nextDue_ += periods * subscription_.periodMs;
		if (periods != 0 && subscription_.mode == Mode::Every)
			count(periods);
	}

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
		if (wanted.mode == Mode::Off || parsed.count == 0) {
			end();
			return true;
		}
		if (!protocol::encoded::subscribe::offers(capability_, wanted, parsed.count))
			return false;
		std::size_t replyBytes = 2;
		for (std::size_t i = 0; i < parsed.count; ++i) {
			const auto id = parsed.id(i);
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
		bool same = active_ && wanted.mode == subscription_.mode && parsed.count == count_;
		for (std::size_t i = 0; same && i < count_; ++i)
			same = parsed.id(i) == ids_[i];
		subscription_ = wanted;
		count_ = parsed.count;
		for (std::size_t i = 0; i < count_; ++i)
			ids_[i] = parsed.id(i);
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

	// Every subscribed Field as one ReadMany reply body, read in ReadMany's
	// batches of 32: each batch is written over the last two bytes of the one
	// before (its own count), which are put back. Returns the body's size, or
	// zero when the Model refused a read.
	std::uint32_t readAll(std::span<std::byte> body) noexcept
	{
		constexpr std::size_t batch = protocol::encoded::read_many::maxItems;
		std::size_t cursor = 2;
		for (std::size_t first = 0; first < count_; first += batch) {
			const auto ids =
			    items().subspan(first, count_ - first < batch ? count_ - first : batch);
			const std::array<std::byte, 2> kept{body[cursor - 2], body[cursor - 1]};
			const auto read = readManyEncoded(model_, ids, body.subspan(cursor - 2), workspace_);
			if (read.dispatch != DispatchStatus::Ok)
				return 0;
			if (first != 0) {
				body[cursor - 2] = kept[0];
				body[cursor - 1] = kept[1];
			}
			cursor += read.written - 2;
		}
		body[0] = std::byte(count_ & 0xffu);
		body[1] = std::byte(count_ >> 8);
		return static_cast<std::uint32_t>(cursor);
	}

	// Keep only the records whose status or bytes changed since the last push.
	// Returns the body's size.
	std::uint32_t changedOnly(std::span<std::byte> body) noexcept
	{
		std::size_t read = 2, write = 2;
		std::uint16_t kept = 0;
		for (std::size_t i = 0; i < count_ && read + 8 <= body.size(); ++i) {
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
				lastStatus_[i] = status;
				lastLength_[i] = static_cast<std::uint8_t>(length);
				for (std::size_t b = 0; b < length && b < 8; ++b)
					last_[i][b] = body[read + 8 + b];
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
	std::array<std::uint32_t, Capacity> ids_{};
	std::size_t count_ = 0;
	std::uint32_t session_ = 0;
	bool active_ = false;
	bool restart_ = false;
	bool fresh_ = false;
	std::uint32_t leaseStart_ = 0;
	std::uint32_t nextDue_ = 0;
	std::uint32_t lastSent_ = 0;
	std::uint32_t sequence_ = 0;
	std::array<std::array<std::byte, 8>, Capacity> last_{};
	std::array<std::uint8_t, Capacity> lastLength_{};
	std::array<std::uint8_t, Capacity> lastStatus_{};
};

// The endpoint most devices want: ReadMany's 32 Fields a subscription.
using SubscriptionEndpoint =
    BasicSubscriptionEndpoint<protocol::encoded::subscribe::defaultMaxItems>;

} // namespace telemetry::integration::encoded

#endif // TELEMETRY_INTEGRATION_ENCODED_SUBSCRIPTION_HPP
