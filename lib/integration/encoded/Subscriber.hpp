/*
 * @file Subscriber.hpp
 * @brief Device-pushed values on the host: the subscription's writes and the pushes it receives.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * doc/DevicePushedValues.md. A Subscriber is the host's half of one
 * subscription, independent of any transport or client: start() states what
 * to watch; due(now) hands out the subscribe.bin WRITE to send now - the
 * first, a renewal at half the lease, or the stop - and sent(now) records
 * that it went; onPush(frame) checks a push against the subscription and
 * gives its Fields, the pushes missed since the last one and whether it was a
 * heartbeat. submitDue() hands the writes to a client's own queue. A host
 * routes frames with isPush() before its request client: a push must never
 * reach a client waiting for a reply. No allocation: BasicSubscriber<N> holds
 * up to N ids (a device's capability says how many it takes), Subscriber 32.
 */
#ifndef TELEMETRY_INTEGRATION_ENCODED_SUBSCRIBER_HPP
#define TELEMETRY_INTEGRATION_ENCODED_SUBSCRIBER_HPP
#pragma once

#include <resource/protocol/Packets.hpp>
#include <wire/SubscribeWire.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace telemetry::integration::encoded {

// What onPush() found in one frame.
enum class PushStatus : std::uint8_t {
	Ok,        // a push of this subscription: items, gap and heartbeat hold
	NotOurs,   // another session's, or none is subscribed
	Malformed, // not a push frame, or a body this subscription cannot have
	Stale      // a sequence at or before the last one taken
};

struct PushEvent {
	PushStatus status = PushStatus::NotOurs;
	protocol::encoded::subscribe::ItemsResult items{}; // the Fields, borrowed from the frame
	std::uint32_t sequence = 0;
	std::uint32_t missed = 0; // pushes lost or skipped since the last one taken
	bool heartbeat = false;   // Changed: nothing changed, the device is alive
};

// Public methods:
// - start(), stop(): What to watch, and the end of it.
// - due(), sent(): The subscribe.bin write to send now, and that it went.
// - refused(): The device refused the write: the subscription is not running.
// - onPush(): One push frame, checked and decoded.
// - isPush(): Whether a frame is a push, to route it apart from replies.
template<std::size_t Capacity>
class BasicSubscriber {
	using Wire = protocol::encoded::subscribe::Subscription;
	static_assert(Capacity >= 1 && Capacity <= protocol::encoded::subscribe::wireMaxItems,
	              "a subscription names 1 to 16377 Fields");
	static constexpr std::size_t bodyBytes =
	    protocol::encoded::subscribe::subscriptionBytes(Capacity);
	static constexpr std::size_t packetBytes =
	    resource::protocol::wire::writeRequestHeaderSize + bodyBytes;

public:
	[[nodiscard]] static constexpr bool isPush(std::span<const std::byte> frame) noexcept
	{
		return protocol::encoded::subscribe::isPush(frame);
	}

	// Subscribe on the connection's session to the Fields given, through the
	// device's subscribe.bin at its file index; the first write is due at once.
	// False when the subscription is not well formed or names more than
	// Capacity ids. What the device does not offer it refuses, and a longer
	// write than it takes ends the connection: give its capability too.
	//   subscriber.start({.mode = Mode::Every, .periodMs = 100, .leaseMs = 2000}, ids, session, file)
	[[nodiscard]] bool start(const Wire& wanted, std::span<const std::uint32_t> ids,
	                         std::uint32_t session, resource::FileIndex file) noexcept
	{
		if (session == 0 || wanted.mode == protocol::encoded::subscribe::Mode::Off || ids.empty() ||
		    ids.size() > Capacity || !protocol::encoded::subscribe::wellFormed(wanted, ids))
			return false;
		wanted_ = wanted;
		count_ = ids.size();
		for (std::size_t i = 0; i < count_; ++i)
			ids_[i] = ids[i];
		session_ = session;
		file_ = file;
		running_ = true;
		writeDue_ = true;
		haveSequence_ = false;
		return true;
	}

	// The same held to what the device's subscribe.bin offers: false, and
	// nothing due, for more Fields than its maxItems, a mode it does not have, a
	// period shorter than its own or a lease outside its bounds.
	[[nodiscard]] bool start(const Wire& wanted, std::span<const std::uint32_t> ids,
	                         std::uint32_t session, resource::FileIndex file,
	                         const protocol::encoded::subscribe::Capability& offered) noexcept
	{
		return protocol::encoded::subscribe::offers(offered, wanted, ids.size()) &&
		       start(wanted, ids, session, file);
	}

	// End the subscription: a write of mode Off is due at once.
	void stop() noexcept
	{
		if (!running_)
			return;
		running_ = false;
		stopping_ = true;
		writeDue_ = true;
	}

	// The device refused the write (its WRITE reply was not Ok).
	void refused() noexcept
	{
		running_ = false;
		stopping_ = false;
		writeDue_ = false;
	}

	[[nodiscard]] bool running() const noexcept
	{
		return running_;
	}

	[[nodiscard]] const Wire& subscription() const noexcept
	{
		return wanted_;
	}

	// The ids subscribed to, in the order the pushes carry them.
	[[nodiscard]] std::span<const std::uint32_t> items() const noexcept
	{
		return {ids_.data(), count_};
	}

	// The session it subscribed on (start()), kept after stop(): a push of
	// that session still on its way when the device takes the stop is its own.
	[[nodiscard]] std::uint32_t session() const noexcept
	{
		return session_;
	}

	// The resource WRITE packet to send now, or nothing: the first write, a
	// renewal at half the lease, or the stop. One u32 millisecond clock; the
	// packet lives here until the next call.
	[[nodiscard]] std::span<const std::byte> due(std::uint32_t now) noexcept
	{
		if (!writeDue_ && running_ && now - lastWrite_ >= wanted_.leaseMs / 2)
			writeDue_ = true;
		if (!writeDue_)
			return {};
		std::array<std::byte, bodyBytes> body{};
		const auto bytes =
		    running_ ? protocol::encoded::subscribe::writeSubscription(body, wanted_, items())
		             : protocol::encoded::subscribe::writeSubscription(body, Wire{}, {});
		if (!bytes)
			return {};
		const auto packet = resource::protocol::client::makeWrite(
		    packet_, file_, 0, std::span<const std::byte>{body}.first(bytes.written), true);
		if (packet.status != resource::protocol::client::BuildStatus::Ok)
			return {};
		return std::span<const std::byte>{packet_}.first(packet.written);
	}

	// The packet due() gave went out.
	void sent(std::uint32_t now) noexcept
	{
		writeDue_ = false;
		stopping_ = false;
		lastWrite_ = now;
	}

	// One push: checked against the session, the subscription and the last
	// sequence taken; its Fields borrow the frame.
	[[nodiscard]] PushEvent onPush(std::span<const std::byte> frame) noexcept
	{
		const auto parsed = protocol::encoded::subscribe::parsePush(frame);
		if (!parsed)
			return {PushStatus::Malformed};
		if (!running_ || parsed.push.session != session_)
			return {PushStatus::NotOurs};
		const auto sequence = parsed.push.sequence;
		if (haveSequence_ && static_cast<std::int32_t>(sequence - lastSequence_) <= 0)
			return {PushStatus::Stale};
		PushEvent event;
		event.items =
		    protocol::encoded::subscribe::parseItems(parsed.push.body, items(), wanted_.mode);
		if (!event.items)
			return {PushStatus::Malformed};
		event.status = PushStatus::Ok;
		event.sequence = sequence;
		event.missed = haveSequence_ ? sequence - lastSequence_ - 1 : 0;
		event.heartbeat = event.items.heartbeat();
		lastSequence_ = sequence;
		haveSequence_ = true;
		return event;
	}

private:
	Wire wanted_{};
	std::array<std::uint32_t, Capacity> ids_{};
	std::size_t count_ = 0;
	std::uint32_t session_ = 0;
	resource::FileIndex file_ = 0;
	bool running_ = false;
	bool stopping_ = false;
	bool writeDue_ = false;
	bool haveSequence_ = false;
	std::uint32_t lastWrite_ = 0;
	std::uint32_t lastSequence_ = 0;
	std::array<std::byte, packetBytes> packet_{};
};

// The subscriber most hosts want: ReadMany's 32 Fields a subscription.
using Subscriber = BasicSubscriber<protocol::encoded::subscribe::defaultMaxItems>;

// Hand the write due now to a client's own queue - the async DeviceClient,
// the DynamicClient, or anything with their submitResource() - so it goes out
// in order with the requests. sent() follows the client's acceptance; a
// refused submission leaves the write due, and a reply that is not an Ok
// WRITE calls refused(). The Subscriber outlives the submission. True when a
// write was handed over.
template<std::size_t Capacity, class Client>
bool submitDue(BasicSubscriber<Capacity>& subscriber, Client& client, std::uint32_t now,
               std::uint32_t timeoutMs = 30000) noexcept
{
	const auto packet = subscriber.due(now);
	if (packet.empty())
		return false;
	const auto bytes = packet.size() - resource::protocol::wire::writeRequestHeaderSize;
	const auto submitted = client.submitResource(
	    packet, static_cast<std::uint32_t>(resource::protocol::wire::writeReplySize),
	    [&subscriber, bytes](const auto& result) noexcept {
		    const auto reply = resource::protocol::client::parseWrite(result.payload, bytes);
		    if (!result.succeeded() || !reply || reply.response.status != resource::Status::Ok)
			    subscriber.refused();
	    },
	    timeoutMs);
	if (!submitted)
		return false;
	subscriber.sent(now);
	return true;
}

} // namespace telemetry::integration::encoded

#endif // TELEMETRY_INTEGRATION_ENCODED_SUBSCRIBER_HPP
