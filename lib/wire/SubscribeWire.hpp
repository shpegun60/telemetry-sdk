/*
 * @file SubscribeWire.hpp
 * @brief Device-pushed values: the subscribe.bin capability and subscription, and push frames.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * The bytes of doc/DevicePushedValues.md. A device that can push lists
 * /telemetry/subscribe.bin: read, it gives the capability (TSB1); written,
 * it takes the host's subscription (TSB1, its PackedIds). Pushes are TEQ1
 * frames with flags 2 and operation 8 whose payload is a ReadMany reply body:
 * every subscribed Field (Every) or only the changed ones (Changed, none for
 * a heartbeat). encoded::parse() still refuses them, so only a client that
 * subscribed reads them, with parsePush(). How many Fields and how large a
 * push are the device's own, stated in its capability within the wire's
 * bounds. No allocation, no runtime state.
 */
#ifndef TELEMETRY_PROTOCOL_SUBSCRIBE_WIRE_HPP
#define TELEMETRY_PROTOCOL_SUBSCRIBE_WIRE_HPP
#pragma once

#include "EncodedWire.hpp"
#include "ReadManyWire.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace telemetry::protocol::encoded::subscribe {

using Input = std::span<const std::byte>;
using Output = std::span<std::byte>;

// Where a device that can push lists it (doc/DeviceFileConventions.md).
inline constexpr std::string_view path = "/telemetry/subscribe.bin";
inline constexpr std::uint32_t magic = 0x31425354u; // LE bytes: TSB1.
inline constexpr std::uint16_t version = 1;
inline constexpr std::size_t capabilityBytes = 24;
inline constexpr std::size_t subscriptionHeaderBytes = 24;
inline constexpr std::uint8_t pushFlags = 2;
inline constexpr std::uint8_t pushOperation = 8;
// The wire's own bounds; a device states its own, at most these, in its
// capability: the ids one Resource WRITE (65535 bytes) carries, and a push
// frame the capability's u16 can name.
inline constexpr std::size_t wireMaxItems = (0xffff - subscriptionHeaderBytes) / 4; // 16377
inline constexpr std::size_t wireMaxPushBytes = 0xffff;
// What an endpoint and a subscriber hold unless told otherwise: ReadMany's 32
// Fields, and a push with room for 32 Fields of 8 bytes.
inline constexpr std::size_t defaultMaxItems = read_many::maxItems;
inline constexpr std::size_t defaultPushBytes = headerBytes + read_many::maxReplyPayload;

// The bytes of a subscribe.bin write naming count ids.
[[nodiscard]] constexpr std::size_t subscriptionBytes(std::size_t count) noexcept
{
	return subscriptionHeaderBytes + 4 * count;
}

enum class Mode : std::uint8_t {
	Off = 0,
	Every = 1,  // every subscribed Field, every period
	Changed = 2 // only Fields whose bytes changed; a heartbeat when none did
};

inline constexpr std::uint8_t modeEvery = 1, modeChanged = 2; // capability bits

namespace detail {
template<class T>
[[nodiscard]] constexpr T load(Input bytes, std::size_t offset) noexcept
{
	T value = 0;
	for (std::size_t i = 0; i < sizeof(T); ++i)
		value =
		    static_cast<T>(value | (T(std::to_integer<unsigned>(bytes[offset + i])) << (8 * i)));
	return value;
}

template<class T>
constexpr void store(Output bytes, std::size_t offset, T value) noexcept
{
	for (std::size_t i = 0; i < sizeof(T); ++i)
		bytes[offset + i] = std::byte((value >> (8 * i)) & 0xffu);
}
} // namespace detail

// What a device's subscribe.bin offers, read before subscribing.
struct Capability {
	std::uint16_t maxItems = 0;    // 1..wireMaxItems, the device's own
	std::uint32_t minPeriodMs = 0; // the shortest period and heartbeat
	std::uint32_t minLeaseMs = 0;  // a lease shorter than this is refused
	std::uint32_t maxLeaseMs = 0;  // and one longer than this
	std::uint16_t pushBytes = 0;   // the device's largest push frame (from 34)
	std::uint8_t modes = 0;        // modeEvery | modeChanged
};

// What a host asks of subscribe.bin; the Fields' ids travel beside it.
// Mode Off, or no id, ends the subscription.
struct Subscription {
	Mode mode = Mode::Off;
	std::uint32_t periodMs = 0;
	std::uint32_t heartbeatMs = 0; // Changed: at least the period; Every: 0
	std::uint32_t leaseMs = 0;
};

enum class Status : std::uint8_t {
	Ok,
	Truncated,
	InvalidMagic,
	InvalidVersion,
	InvalidField, // a reserved byte, a mode, a count or a period that does not hold
	InvalidLength,
	BufferTooSmall
};

struct CapabilityResult {
	Status status = Status::Truncated;
	Capability capability{};

	[[nodiscard]] constexpr explicit operator bool() const noexcept
	{
		return status == Status::Ok;
	}
};

// A written subscription as parsed: its settings and its ids, read from the
// bytes it borrows.
struct SubscriptionResult {
	Status status = Status::Truncated;
	Subscription subscription{};
	std::uint16_t count = 0;
	Input idBytes{}; // count little-endian u32 ids

	[[nodiscard]] constexpr explicit operator bool() const noexcept
	{
		return status == Status::Ok;
	}

	[[nodiscard]] constexpr std::uint32_t id(std::size_t index) const noexcept
	{
		return detail::load<std::uint32_t>(idBytes, 4 * index);
	}
};

struct WriteResult {
	Status status = Status::BufferTooSmall;
	std::size_t written = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept
	{
		return status == Status::Ok;
	}
};

// One push: its session, its sequence and the Fields it carries.
struct Push {
	std::uint32_t session = 0;
	std::uint32_t sequence = 0;
	Input body{};
};

struct PushResult {
	Status status = Status::Truncated;
	Push push{};

	[[nodiscard]] constexpr explicit operator bool() const noexcept
	{
		return status == Status::Ok;
	}
};

// A push body's Fields: an ordered subset of the subscription's ids (Every:
// all of them); none is a heartbeat. Checked whole by parseItems(), then read
// one by one: for (const read_many::ItemView item : items). They borrow the frame.
struct ItemsResult {
	class Iterator {
	public:
		using value_type = read_many::ItemView;
		using difference_type = std::ptrdiff_t;

		constexpr Iterator() noexcept = default;

		constexpr Iterator(Input records, std::size_t cursor) noexcept
		    : records_(records), cursor_(cursor)
		{}

		[[nodiscard]] constexpr read_many::ItemView operator*() const noexcept
		{
			return {detail::load<std::uint32_t>(records_, cursor_),
			        static_cast<read_many::ItemStatus>(
			            std::to_integer<std::uint8_t>(records_[cursor_ + 4])),
			        records_.subspan(cursor_ + 8, length())};
		}

		constexpr Iterator& operator++() noexcept
		{
			cursor_ += 8 + length();
			return *this;
		}

		constexpr Iterator operator++(int) noexcept
		{
			auto before = *this;
			++*this;
			return before;
		}

		[[nodiscard]] friend constexpr bool operator==(const Iterator& left,
		                                               const Iterator& right) noexcept
		{
			return left.cursor_ == right.cursor_;
		}

	private:
		[[nodiscard]] constexpr std::size_t length() const noexcept
		{
			return detail::load<std::uint16_t>(records_, cursor_ + 6);
		}

		Input records_{};
		std::size_t cursor_ = 0;
	};

	Status status = Status::Truncated;
	std::uint16_t count = 0;
	Input records{}; // the body after its count, every record checked

	[[nodiscard]] constexpr explicit operator bool() const noexcept
	{
		return status == Status::Ok;
	}

	[[nodiscard]] constexpr bool heartbeat() const noexcept
	{
		return status == Status::Ok && count == 0;
	}

	[[nodiscard]] constexpr Iterator begin() const noexcept
	{
		return {records, 0};
	}

	[[nodiscard]] constexpr Iterator end() const noexcept
	{
		return {records, status == Status::Ok ? records.size() : 0};
	}
};

[[nodiscard]] constexpr bool valid(const Capability& capability) noexcept
{
	return capability.maxItems >= 1 && capability.maxItems <= wireMaxItems &&
	       capability.minPeriodMs >= 1 && capability.minLeaseMs >= 1 &&
	       capability.minLeaseMs <= capability.maxLeaseMs &&
	       capability.pushBytes >= headerBytes + 2 && capability.modes != 0 &&
	       (capability.modes & ~(modeEvery | modeChanged)) == 0;
}

// Whether a device of this capability takes a subscription to count Fields:
// what it checks itself, and a host before it writes one. Mode Off, the end of
// a subscription, is always taken.
[[nodiscard]] constexpr bool offers(const Capability& capability, const Subscription& wanted,
                                    std::size_t count) noexcept
{
	if (wanted.mode == Mode::Off || count == 0)
		return true;
	const auto mode = wanted.mode == Mode::Every ? modeEvery : modeChanged;
	return (capability.modes & mode) != 0 && count <= capability.maxItems &&
	       wanted.periodMs >= capability.minPeriodMs && wanted.leaseMs >= capability.minLeaseMs &&
	       wanted.leaseMs <= capability.maxLeaseMs;
}

[[nodiscard]] constexpr WriteResult writeCapability(Output output,
                                                    const Capability& capability) noexcept
{
	if (!valid(capability))
		return {Status::InvalidField};
	if (output.size() < capabilityBytes)
		return {Status::BufferTooSmall};
	detail::store<std::uint32_t>(output, 0, magic);
	detail::store<std::uint16_t>(output, 4, version);
	detail::store<std::uint16_t>(output, 6, capability.maxItems);
	detail::store<std::uint32_t>(output, 8, capability.minPeriodMs);
	detail::store<std::uint32_t>(output, 12, capability.minLeaseMs);
	detail::store<std::uint32_t>(output, 16, capability.maxLeaseMs);
	detail::store<std::uint16_t>(output, 20, capability.pushBytes);
	output[22] = std::byte{capability.modes};
	output[23] = std::byte{0};
	return {Status::Ok, capabilityBytes};
}

[[nodiscard]] constexpr CapabilityResult parseCapability(Input input) noexcept
{
	if (input.size() < capabilityBytes)
		return {Status::Truncated};
	if (input.size() != capabilityBytes)
		return {Status::InvalidLength};
	if (detail::load<std::uint32_t>(input, 0) != magic)
		return {Status::InvalidMagic};
	if (detail::load<std::uint16_t>(input, 4) != version)
		return {Status::InvalidVersion};
	const Capability capability{
	    detail::load<std::uint16_t>(input, 6),  detail::load<std::uint32_t>(input, 8),
	    detail::load<std::uint32_t>(input, 12), detail::load<std::uint32_t>(input, 16),
	    detail::load<std::uint16_t>(input, 20), std::to_integer<std::uint8_t>(input[22])};
	if (input[23] != std::byte{0} || !valid(capability))
		return {Status::InvalidField};
	return {Status::Ok, capability};
}

namespace detail {
template<class Id>
[[nodiscard]] constexpr bool wellFormed(const Subscription& subscription, std::size_t count,
                                        Id id) noexcept
{
	if (count > wireMaxItems)
		return false;
	if (subscription.mode == Mode::Off || count == 0)
		return true;
	if (subscription.mode != Mode::Every && subscription.mode != Mode::Changed)
		return false;
	if (subscription.periodMs == 0 || subscription.leaseMs == 0)
		return false;
	if (subscription.mode == Mode::Every ? subscription.heartbeatMs != 0
	                                     : subscription.heartbeatMs < subscription.periodMs)
		return false;
	// An id above all before it is another one, so ids that grow, as in the order of the
	// description, take one comparison each. Any other is looked for among those before it: in
	// any other order that is soon nearly every pair, as it always was, of a few hundred ids by
	// a device's own limit.
	auto highest = id(0);
	for (std::size_t i = 1; i < count; ++i) {
		const auto next = id(i);
		if (next > highest) {
			highest = next;
			continue;
		}
		for (std::size_t j = 0; j < i; ++j)
			if (next == id(j))
				return false;
	}
	return true;
}
} // namespace detail

// The subscription's own shape, before a device holds it to its capability
// and its Model: a known mode, a nonzero period, a heartbeat only for Changed
// and never below the period, a lease, distinct ids, no more than the wire's.
[[nodiscard]] constexpr bool wellFormed(const Subscription& subscription,
                                        std::span<const std::uint32_t> ids) noexcept
{
	return detail::wellFormed(subscription, ids.size(), [ids](std::size_t i) {
		return ids[i];
	});
}

[[nodiscard]] constexpr WriteResult writeSubscription(Output output,
                                                      const Subscription& subscription,
                                                      std::span<const std::uint32_t> ids) noexcept
{
	if (!wellFormed(subscription, ids))
		return {Status::InvalidField};
	const auto count = subscription.mode == Mode::Off ? std::size_t{0} : ids.size();
	const auto bytes = subscriptionBytes(count);
	if (output.size() < bytes)
		return {Status::BufferTooSmall};
	detail::store<std::uint32_t>(output, 0, magic);
	detail::store<std::uint16_t>(output, 4, version);
	output[6] = std::byte{static_cast<std::uint8_t>(subscription.mode)};
	output[7] = std::byte{0};
	detail::store<std::uint32_t>(output, 8, subscription.periodMs);
	detail::store<std::uint32_t>(output, 12, subscription.heartbeatMs);
	detail::store<std::uint32_t>(output, 16, subscription.leaseMs);
	detail::store<std::uint16_t>(output, 20, static_cast<std::uint16_t>(count));
	detail::store<std::uint16_t>(output, 22, std::uint16_t{0});
	for (std::size_t i = 0; i < count; ++i)
		detail::store<std::uint32_t>(output, subscriptionHeaderBytes + 4 * i, ids[i]);
	return {Status::Ok, bytes};
}

[[nodiscard]] constexpr SubscriptionResult parseSubscription(Input input) noexcept
{
	if (input.size() < subscriptionHeaderBytes)
		return {Status::Truncated};
	if (detail::load<std::uint32_t>(input, 0) != magic)
		return {Status::InvalidMagic};
	if (detail::load<std::uint16_t>(input, 4) != version)
		return {Status::InvalidVersion};
	SubscriptionResult result{Status::Ok};
	auto& subscription = result.subscription;
	subscription.mode = static_cast<Mode>(std::to_integer<std::uint8_t>(input[6]));
	subscription.periodMs = detail::load<std::uint32_t>(input, 8);
	subscription.heartbeatMs = detail::load<std::uint32_t>(input, 12);
	subscription.leaseMs = detail::load<std::uint32_t>(input, 16);
	const auto count = detail::load<std::uint16_t>(input, 20);
	if (input[7] != std::byte{0} || detail::load<std::uint16_t>(input, 22) != 0 ||
	    count > wireMaxItems)
		return {Status::InvalidField};
	if (input.size() != subscriptionBytes(count))
		return {Status::InvalidLength};
	result.count = count;
	result.idBytes = input.subspan(subscriptionHeaderBytes);
	if (!detail::wellFormed(subscription, count, [&result](std::size_t i) {
		    return result.id(i);
	    }))
		return {Status::InvalidField};
	return result;
}

// A push frame's header, written before its body (which the caller places at
// headerBytes); the body must be a ReadMany reply body.
[[nodiscard]] constexpr WriteResult writePushHeader(Output output, std::uint32_t session,
                                                    std::uint32_t sequence,
                                                    std::uint32_t bodyBytes) noexcept
{
	if (session == 0 || sequence == 0 || bodyBytes < 2 ||
	    bodyBytes > wireMaxPushBytes - headerBytes)
		return {Status::InvalidField};
	if (output.size() < headerBytes + bodyBytes)
		return {Status::BufferTooSmall};
	detail::store<std::uint32_t>(output, 0, encoded::magic);
	output[4] = std::byte{encoded::version};
	output[5] = std::byte{pushFlags};
	output[6] = std::byte{pushOperation};
	output[7] = std::byte{0};
	detail::store<std::uint32_t>(output, 8, session);
	detail::store<std::uint32_t>(output, 12, sequence);
	detail::store<std::uint32_t>(output, 16, std::uint32_t{0});
	detail::store<std::uint32_t>(output, 20, bodyBytes);
	detail::store<std::uint32_t>(output, 24, std::uint32_t{0});
	for (std::size_t i = 28; i < headerBytes; ++i)
		output[i] = std::byte{0};
	return {Status::Ok, headerBytes + bodyBytes};
}

// Whether a frame is a push (flags 2): a host routes it apart from replies.
[[nodiscard]] constexpr bool isPush(Input frame) noexcept
{
	return frame.size() >= headerBytes && detail::load<std::uint32_t>(frame, 0) == encoded::magic &&
	       frame[5] == std::byte{pushFlags};
}

[[nodiscard]] constexpr PushResult parsePush(Input frame) noexcept
{
	if (frame.size() < headerBytes)
		return {Status::Truncated};
	if (detail::load<std::uint32_t>(frame, 0) != encoded::magic)
		return {Status::InvalidMagic};
	if (frame[4] != std::byte{encoded::version})
		return {Status::InvalidVersion};
	const auto session = detail::load<std::uint32_t>(frame, 8);
	const auto sequence = detail::load<std::uint32_t>(frame, 12);
	const auto bodyBytes = detail::load<std::uint32_t>(frame, 20);
	bool zeros = frame[7] == std::byte{0} && detail::load<std::uint32_t>(frame, 16) == 0 &&
	             detail::load<std::uint32_t>(frame, 24) == 0;
	for (std::size_t i = 28; i < headerBytes; ++i)
		zeros = zeros && frame[i] == std::byte{0};
	if (frame[5] != std::byte{pushFlags} || frame[6] != std::byte{pushOperation} || !zeros ||
	    session == 0 || sequence == 0 || bodyBytes < 2 ||
	    bodyBytes > wireMaxPushBytes - headerBytes)
		return {Status::InvalidField};
	if (frame.size() - headerBytes != bodyBytes)
		return {Status::InvalidLength};
	return {Status::Ok, {session, sequence, frame.subspan(headerBytes)}};
}

// The Fields of a push body: ReadMany records whose ids are the
// subscription's, in its order, each at most once; Every carries them all.
[[nodiscard]] constexpr ItemsResult
parseItems(Input body, std::span<const std::uint32_t> subscribed, Mode mode) noexcept
{
	if (body.size() < 2)
		return {Status::Truncated};
	const auto count = detail::load<std::uint16_t>(body, 0);
	if (count > subscribed.size() || (mode == Mode::Every && count != subscribed.size()))
		return {Status::InvalidField};
	ItemsResult result{Status::Ok, count, body.subspan(2)};
	std::size_t cursor = 2, next = 0;
	for (std::size_t i = 0; i < count; ++i) {
		if (body.size() - cursor < 8)
			return {Status::Truncated};
		const auto id = detail::load<std::uint32_t>(body, cursor);
		const auto status = std::to_integer<unsigned>(body[cursor + 4]);
		const auto length = detail::load<std::uint16_t>(body, cursor + 6);
		while (next < subscribed.size() && subscribed[next] != id)
			++next;
		if (next == subscribed.size() ||
		    status > static_cast<unsigned>(read_many::ItemStatus::ReadError) ||
		    body[cursor + 5] != std::byte{0} ||
		    (status == 0 ? (length != 1 && length != 2 && length != 4 && length != 8)
		                 : length != 0))
			return {Status::InvalidField};
		++next;
		cursor += 8;
		if (length > body.size() - cursor)
			return {Status::Truncated};
		cursor += length;
	}
	return cursor == body.size() ? result : ItemsResult{Status::InvalidLength};
}

// The Fields of a push this side did not subscribe to (SUB-2) - another
// session's, or one a device sends on its own: ReadMany records with their
// ids, each checked as parseItems() checks it, against no subscription. An id
// twice is not refused here; whoever shows the values takes the last.
[[nodiscard]] constexpr ItemsResult parseAnyItems(Input body) noexcept
{
	if (body.size() < 2)
		return {Status::Truncated};
	const auto count = detail::load<std::uint16_t>(body, 0);
	if (count > wireMaxItems)
		return {Status::InvalidField};
	ItemsResult result{Status::Ok, count, body.subspan(2)};
	std::size_t cursor = 2;
	for (std::size_t i = 0; i < count; ++i) {
		if (body.size() - cursor < 8)
			return {Status::Truncated};
		const auto status = std::to_integer<unsigned>(body[cursor + 4]);
		const auto length = detail::load<std::uint16_t>(body, cursor + 6);
		if (status > static_cast<unsigned>(read_many::ItemStatus::ReadError) ||
		    body[cursor + 5] != std::byte{0} ||
		    (status == 0 ? (length != 1 && length != 2 && length != 4 && length != 8)
		                 : length != 0))
			return {Status::InvalidField};
		cursor += 8;
		if (length > body.size() - cursor)
			return {Status::Truncated};
		cursor += length;
	}
	return cursor == body.size() ? result : ItemsResult{Status::InvalidLength};
}

} // namespace telemetry::protocol::encoded::subscribe

#endif // TELEMETRY_PROTOCOL_SUBSCRIBE_WIRE_HPP
