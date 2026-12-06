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
 * subscribed reads them, with parsePush(). No allocation, no runtime state.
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

namespace telemetry::protocol::encoded::subscribe {

using Input = std::span<const std::byte>;
using Output = std::span<std::byte>;

inline constexpr std::uint32_t magic = 0x31425354u; // LE bytes: TSB1.
inline constexpr std::uint16_t version = 1;
inline constexpr std::size_t capabilityBytes = 24;
inline constexpr std::size_t subscriptionHeaderBytes = 24;
inline constexpr std::size_t maxItems = read_many::maxItems;
inline constexpr std::size_t maxSubscriptionBytes = subscriptionHeaderBytes + 4 * maxItems;
inline constexpr std::uint8_t pushFlags = 2;
inline constexpr std::uint8_t pushOperation = 8;
// A push frame's largest size: the TEQ1 header and a full ReadMany reply body.
inline constexpr std::size_t maxPushBytes = headerBytes + read_many::maxReplyPayload;

enum class Mode : std::uint8_t {
	Off = 0,
	Every = 1,  // every subscribed Field, every period
	Changed = 2 // only Fields whose bytes changed; a heartbeat when none did
};

inline constexpr std::uint8_t modeEvery = 1, modeChanged = 2; // capability bits

// What a device's subscribe.bin offers, read before subscribing.
struct Capability {
	std::uint16_t maxItems = 0;    // 1..32
	std::uint32_t minPeriodMs = 0; // the shortest period and heartbeat
	std::uint32_t minLeaseMs = 0;  // a lease shorter than this is refused
	std::uint32_t maxLeaseMs = 0;  // and one longer than this
	std::uint16_t pushBytes = 0;   // the device's largest push frame
	std::uint8_t modes = 0;        // modeEvery | modeChanged
};

// What a host writes to subscribe.bin. Mode Off, or no id, ends the subscription.
struct Subscription {
	Mode mode = Mode::Off;
	std::uint32_t periodMs = 0;
	std::uint32_t heartbeatMs = 0; // Changed: at least the period; Every: 0
	std::uint32_t leaseMs = 0;
	std::array<std::uint32_t, maxItems> ids{};
	std::uint16_t count = 0;

	[[nodiscard]] constexpr std::span<const std::uint32_t> items() const noexcept
	{
		return {ids.data(), count};
	}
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

struct SubscriptionResult {
	Status status = Status::Truncated;
	Subscription subscription{};

	[[nodiscard]] constexpr explicit operator bool() const noexcept
	{
		return status == Status::Ok;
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
// all of them); none is a heartbeat.
struct ItemsResult {
	Status status = Status::Truncated;
	std::array<read_many::ItemView, maxItems> items{};
	std::uint16_t count = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept
	{
		return status == Status::Ok;
	}

	[[nodiscard]] constexpr bool heartbeat() const noexcept
	{
		return status == Status::Ok && count == 0;
	}
};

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

[[nodiscard]] constexpr bool valid(const Capability& capability) noexcept
{
	return capability.maxItems >= 1 && capability.maxItems <= maxItems &&
	       capability.minPeriodMs >= 1 && capability.minLeaseMs >= 1 &&
	       capability.minLeaseMs <= capability.maxLeaseMs &&
	       capability.pushBytes >= headerBytes + 2 && capability.pushBytes <= maxPushBytes &&
	       capability.modes != 0 && (capability.modes & ~(modeEvery | modeChanged)) == 0;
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

// The subscription's own shape, before a device holds it to its capability
// and its Model: a known mode, a nonzero period, a heartbeat only for Changed
// and never below the period, a lease, distinct nonzero ids.
[[nodiscard]] constexpr bool wellFormed(const Subscription& subscription) noexcept
{
	if (subscription.count > maxItems)
		return false;
	if (subscription.mode == Mode::Off || subscription.count == 0)
		return true;
	if (subscription.mode != Mode::Every && subscription.mode != Mode::Changed)
		return false;
	if (subscription.periodMs == 0 || subscription.leaseMs == 0)
		return false;
	if (subscription.mode == Mode::Every ? subscription.heartbeatMs != 0
	                                     : subscription.heartbeatMs < subscription.periodMs)
		return false;
	for (std::size_t i = 0; i < subscription.count; ++i)
		for (std::size_t j = 0; j < i; ++j)
			if (subscription.ids[i] == subscription.ids[j])
				return false;
	return true;
}

[[nodiscard]] constexpr WriteResult writeSubscription(Output output,
                                                      const Subscription& subscription) noexcept
{
	if (!wellFormed(subscription))
		return {Status::InvalidField};
	const auto bytes = subscriptionHeaderBytes + 4 * std::size_t{subscription.count};
	if (output.size() < bytes)
		return {Status::BufferTooSmall};
	detail::store<std::uint32_t>(output, 0, magic);
	detail::store<std::uint16_t>(output, 4, version);
	output[6] = std::byte{static_cast<std::uint8_t>(subscription.mode)};
	output[7] = std::byte{0};
	detail::store<std::uint32_t>(output, 8, subscription.periodMs);
	detail::store<std::uint32_t>(output, 12, subscription.heartbeatMs);
	detail::store<std::uint32_t>(output, 16, subscription.leaseMs);
	detail::store<std::uint16_t>(output, 20, subscription.count);
	detail::store<std::uint16_t>(output, 22, std::uint16_t{0});
	for (std::size_t i = 0; i < subscription.count; ++i)
		detail::store<std::uint32_t>(output, subscriptionHeaderBytes + 4 * i, subscription.ids[i]);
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
	Subscription subscription;
	subscription.mode = static_cast<Mode>(std::to_integer<std::uint8_t>(input[6]));
	subscription.periodMs = detail::load<std::uint32_t>(input, 8);
	subscription.heartbeatMs = detail::load<std::uint32_t>(input, 12);
	subscription.leaseMs = detail::load<std::uint32_t>(input, 16);
	const auto count = detail::load<std::uint16_t>(input, 20);
	if (input[7] != std::byte{0} || detail::load<std::uint16_t>(input, 22) != 0 || count > maxItems)
		return {Status::InvalidField};
	if (input.size() != subscriptionHeaderBytes + 4 * std::size_t{count})
		return {Status::InvalidLength};
	subscription.count = count;
	for (std::size_t i = 0; i < count; ++i)
		subscription.ids[i] = detail::load<std::uint32_t>(input, subscriptionHeaderBytes + 4 * i);
	if (!wellFormed(subscription))
		return {Status::InvalidField};
	return {Status::Ok, subscription};
}

// A push frame's header, written before its body (which the caller places at
// headerBytes); the body must be a ReadMany reply body.
[[nodiscard]] constexpr WriteResult writePushHeader(Output output, std::uint32_t session,
                                                    std::uint32_t sequence,
                                                    std::uint32_t bodyBytes) noexcept
{
	if (session == 0 || sequence == 0 || bodyBytes < 2 || bodyBytes > read_many::maxReplyPayload)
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
	    session == 0 || sequence == 0 || bodyBytes < 2 || bodyBytes > read_many::maxReplyPayload)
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
	ItemsResult result{Status::Ok, {}, count};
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
		result.items[i] = {id, static_cast<read_many::ItemStatus>(status),
		                   body.subspan(cursor, length)};
		cursor += length;
	}
	return cursor == body.size() ? result : ItemsResult{Status::InvalidLength};
}

} // namespace telemetry::protocol::encoded::subscribe

#endif // TELEMETRY_PROTOCOL_SUBSCRIBE_WIRE_HPP
