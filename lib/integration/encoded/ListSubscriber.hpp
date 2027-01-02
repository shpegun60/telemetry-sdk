/*
 * @file ListSubscriber.hpp
 * @brief Device-pushed values on the host, of a list agreed once: its writes and its pushes.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * doc/DevicePushedValues.md. What Subscriber is for a device built before SDK 1.8.0, this is for
 * one that offers lists. start() states what to watch, as items: some bytes of a Field each.
 * due(now) hands out the subscribe.bin WRITE to send now - the list in pieces as large as the device
 * takes them, its renewal at half the lease, or the stop - and sent(now) records that it went;
 * accepted() and refused() say what the device answered. onPush(frame) takes a push that proves to
 * be of this list, and gives its items, the pushes missed since the last one and the device's time.
 *
 * A push that does not prove it is dropped and nothing of it is shown. When several in a row do
 * not or are old ones, or the device does not know the list any more, the list is written again by
 * itself.
 * No allocation. May still change.
 */
#ifndef TELEMETRY_INTEGRATION_ENCODED_LIST_SUBSCRIBER_HPP
#define TELEMETRY_INTEGRATION_ENCODED_LIST_SUBSCRIBER_HPP
#pragma once

#include <integration/encoded/Subscriber.hpp>
#include <wire/ListWire.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace telemetry::integration::encoded {
namespace listwire = protocol::encoded::lists;

template<std::size_t Capacity>
class BasicListSubscriber;
template<std::size_t Capacity, class Client>
bool submitDue(BasicListSubscriber<Capacity>& subscriber, Client& client, std::uint32_t now,
               std::uint32_t timeoutMs = 30000) noexcept;

struct ListPushEvent {
	PushStatus status = PushStatus::NotOurs;
	// Which items came, how the reading of each went, and its bytes, borrowed from the frame:
	// for (const auto item : listwire::PushItems(event.push, subscriber.held())) ...
	listwire::Push push{};
	std::uint32_t missed = 0; // pushes lost or skipped since the last one taken
};

// Public methods:
// - start(), stop(): What to watch, and the end of it.
// - due(), sent(), notSent(), pending(): The subscribe.bin write to send now, and what came of it.
// - accepted(), refused(): What the device answered to it.
// - drop(): The end of it on this side alone.
// - onPush(): One push frame, checked.
// - held(): The list as its pushes are read with it.
template<std::size_t Capacity>
class BasicListSubscriber {
	static_assert(Capacity >= 1 && Capacity <= 0xffff, "a list names 1 to 65,535 items");
	static constexpr std::size_t writeHeader = resource::protocol::wire::writeRequestHeaderSize;
	// The longest piece that this side writes at once.
	static constexpr std::size_t mostPiece =
	    std::min<std::size_t>(1024, listwire::listBytes(Capacity));
	// So many pushes in a row that do not prove to be of this list, and it is written again.
	static constexpr unsigned mostMisfits = 3;

public:
	using Item = listwire::Item;
	using Settings = listwire::Settings;
	using Capability = listwire::Capability;

	BasicListSubscriber() noexcept = default;
	BasicListSubscriber(const BasicListSubscriber&) = delete; // held() looks into it
	BasicListSubscriber& operator=(const BasicListSubscriber&) = delete;

	// The first write is due at once. False, and nothing due, when the device does not offer
	// this, the items are none or more than Capacity, one of them is empty, or it is another list
	// than number 0, of which this class knows nothing.
	// settings.items is counted here.
	[[nodiscard]] bool start(Settings settings, std::span<const Item> items, std::uint32_t session,
	                         resource::FileIndex file, const Capability& offered) noexcept
	{
		if (session == 0 || settings.number != 0 || items.empty() || items.size() > Capacity ||
		    std::ranges::any_of(items, [](const Item& item) {
			    return item.bytes == 0;
		    }))
			return false;
		settings.items = static_cast<std::uint16_t>(items.size());
		if (!listwire::offers(offered, settings))
			return false;
		const auto held = listwire::hold(session, settings.number, items);
		if (listwire::mostPushBytes(settings.mode, items.size(), held.valueBytes) >
		    offered.pushBytes)
			return false;
		std::ranges::copy(items, items_.begin());
		settings_ = settings;
		held_ = held;
		held_.items = std::span<const Item>(items_).first(items.size());
		file_ = file;
		pieceBytes_ =
		    std::clamp(std::size_t{offered.pieceBytes}, listwire::listHeaderBytes, mostPiece);
		haveSequence_ = anew_ = false;
		writeList();
		return true;
	}

	// The end: a write of mode Off is due at once, or as soon as the one before it is answered.
	void stop() noexcept
	{
		if (!running())
			return;
		step_ = Step::Stopping;
		ready_ = true;
	}

	// The end of it here, when the connection is over or nothing can be sent any more.
	void drop() noexcept
	{
		step_ = Step::Idle;
		ready_ = waiting_ = false;
		++turn_; // an answer that still comes is of nobody
	}

	// The device took the write that was sent last.
	void accepted() noexcept
	{
		waiting_ = false;
		if (ready_) // it was of something before: what is wanted now is not sent yet
			return;
		if (step_ == Step::Writing) {
			written_ += piece_;
			if (written_ == listwire::listBytes(settings_.items)) {
				step_ = Step::Running;
				anew_ = true;
			} else
				ready_ = true;
		} else if (step_ == Step::Renewing) {
			step_ = Step::Running;
		} else if (step_ == Step::Stopping) {
			step_ = Step::Idle;
		}
	}

	// It did not, or nothing was heard of it. A list that the device knows no more is written once
	// again; a list that it refuses does not run.
	void refused() noexcept
	{
		waiting_ = false;
		if (ready_)
			return;
		if (step_ == Step::Renewing)
			writeList();
		else
			step_ = Step::Idle;
	}

	// From start() until stop() or a refusal.
	[[nodiscard]] bool running() const noexcept
	{
		return step_ == Step::Writing || step_ == Step::Running || step_ == Step::Renewing;
	}

	// The device has the whole list.
	[[nodiscard]] bool agreed() const noexcept
	{
		return step_ == Step::Running || step_ == Step::Renewing;
	}

	// A write can be sent: due() has it. Never one before the last is answered.
	[[nodiscard]] bool pending() const noexcept
	{
		return ready_ && !waiting_;
	}

	[[nodiscard]] const Settings& settings() const noexcept
	{
		return settings_;
	}

	[[nodiscard]] const listwire::Held& held() const noexcept
	{
		return held_;
	}

	[[nodiscard]] std::uint32_t session() const noexcept
	{
		return held_.session;
	}

	// The resource WRITE packet to send now, or nothing. One u32 millisecond clock; the packet
	// lives here until the next call. Ask again after accepted(): a long list has more pieces.
	[[nodiscard]] std::span<const std::byte> due(std::uint32_t now) noexcept
	{
		if (step_ == Step::Running && now - lastWrite_ >= settings_.leaseMs / 2) {
			step_ = Step::Renewing;
			ready_ = true;
		}
		if (!pending())
			return {};
		std::array<std::byte, mostPiece> body{};
		std::size_t cursor = 0, bytes = 0;
		bool final = true;
		if (step_ == Step::Writing) {
			cursor = written_;
			bytes = piece_ = listwire::pieceOf(settings_.items, cursor, pieceBytes_);
			final = cursor + bytes == listwire::listBytes(settings_.items);
			listwire::writePiece(std::span(body).first(bytes), settings_, held_.items, cursor);
		} else if (step_ == Step::Renewing) {
			bytes = listwire::renewalBytes;
			listwire::writeRenewal(std::span(body).template first<listwire::renewalBytes>(),
			                       settings_.number, held_.crc());
		} else {
			bytes = listwire::listHeaderBytes;
			listwire::writeSettings(std::span(body).template first<listwire::listHeaderBytes>(),
			                        {.number = settings_.number});
		}
		const auto packet = resource::protocol::client::makeWrite(
		    packet_, file_, cursor, std::span<const std::byte>{body}.first(bytes), final);
		if (packet.status != resource::protocol::client::BuildStatus::Ok)
			return {};
		return std::span<const std::byte>{packet_}.first(packet.written);
	}

	// The packet that due() gave goes out now; the next one is due once it is answered.
	void sent(std::uint32_t now) noexcept
	{
		ready_ = false;
		waiting_ = true;
		++turn_;
		lastWrite_ = now;
	}

	// It did not go after all, and is due again.
	void notSent() noexcept
	{
		ready_ = true;
		waiting_ = false;
	}

	// One push. Only what proves to be of this list, as it is agreed now, is taken; its items
	// borrow the frame.
	[[nodiscard]] ListPushEvent onPush(std::span<const std::byte> frame) noexcept
	{
		if (!running() || listwire::numberOf(frame) != settings_.number)
			return {running() && !protocol::encoded::subscribe::isPush(frame)
			            ? PushStatus::Malformed
			            : PushStatus::NotOurs};
		const auto push = listwire::readPush(frame, held_);
		if (push.taken == listwire::Taken::OtherSession)
			return {PushStatus::NotOurs};
		if (!push) {
			// Of the list before, as long as this one is on its way; else damaged, or the device
			// holds another list than this side believes. One with the right stamp is of this list,
			// and writing it again would make the next no better.
			if (push.taken != listwire::Taken::Length && agreed() && ++misfits_ >= mostMisfits)
				writeList();
			return {PushStatus::Malformed};
		}
		const bool later = static_cast<std::int32_t>(push.sequence - lastSequence_) > 0;
		if (haveSequence_ && !later && !anew_) {
			// Old ones and nothing else: the device counts from another place than this side believes.
			if (agreed() && ++misfits_ >= mostMisfits)
				writeList();
			return {PushStatus::Stale};
		}
		misfits_ = 0;
		const auto missed = haveSequence_ && later ? push.sequence - lastSequence_ - 1 : 0;
		anew_ = false;
		lastSequence_ = push.sequence;
		haveSequence_ = true;
		return {PushStatus::Ok, push, missed};
	}

private:
	template<std::size_t N, class Client>
	friend bool submitDue(BasicListSubscriber<N>&, Client&, std::uint32_t, std::uint32_t) noexcept;

	enum class Step : std::uint8_t {
		Idle,
		Writing,
		Running,
		Renewing,
		Stopping
	};

	void writeList() noexcept
	{
		step_ = Step::Writing;
		written_ = 0;
		misfits_ = 0;
		ready_ = true;
	}

	std::array<Item, Capacity> items_{};
	listwire::Held held_{};
	Settings settings_{};
	resource::FileIndex file_ = 0;
	Step step_ = Step::Idle;
	// A write is to be sent, and one is not answered yet.
	bool ready_ = false, waiting_ = false, haveSequence_ = false;
	// The list was written since the last push: a device that began anew counts from 1 again.
	bool anew_ = false;
	std::uint32_t turn_ = 0; // which write waits for its answer
	unsigned misfits_ = 0;
	std::size_t pieceBytes_ = 0, written_ = 0, piece_ = 0;
	std::uint32_t lastWrite_ = 0, lastSequence_ = 0;
	std::array<std::byte, writeHeader + mostPiece> packet_{};
};

// Hands the write that is due to a client's own queue, as submitDue() of a Subscriber does: that of
// the async DeviceClient, of the DynamicClient, or anything with their submitResource(). Call it
// from the owner's loop, as often as it turns; a long list goes piece after piece. The subscriber
// outlives what it submitted. True when a write was handed over.
template<std::size_t Capacity, class Client>
bool submitDue(BasicListSubscriber<Capacity>& subscriber, Client& client, std::uint32_t now,
               std::uint32_t timeoutMs) noexcept
{
	const auto packet = subscriber.due(now);
	if (packet.empty())
		return false;
	const auto bytes = packet.size() - resource::protocol::wire::writeRequestHeaderSize;
	subscriber.sent(now); // first: a client may answer at once
	const auto submitted = client.submitResource(
	    packet, static_cast<std::uint32_t>(resource::protocol::wire::writeReplySize),
	    [&subscriber, bytes, turn = subscriber.turn_](const auto& result) noexcept {
		    const auto reply = resource::protocol::client::parseWrite(result.payload, bytes);
		    const bool good =
		        result.succeeded() && reply && reply.response.status == resource::Status::Ok;
		    if (turn == subscriber.turn_)
			    good ? subscriber.accepted() : subscriber.refused();
	    },
	    timeoutMs);
	if (!submitted)
		subscriber.notSent();
	return bool(submitted);
}
} // namespace telemetry::integration::encoded
#endif // TELEMETRY_INTEGRATION_ENCODED_LIST_SUBSCRIBER_HPP
