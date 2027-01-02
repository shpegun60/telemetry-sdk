/*
 * @file ListEndpoint.hpp
 * @brief Device-pushed values on the device, of a list agreed once: subscribe.bin and the pump.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * doc/DevicePushedValues.md. BasicListEndpoint serves subscribe.bin - what it offers on
 * read, the host's list on write - and makes push frames in a buffer of its own when the
 * application calls pump(). The application owns the loop, the clock and the transmitter:
 * pump(now, free) returns the frame to send, or nothing. A push that falls due while the
 * transmitter is busy waits until it is free and is made then, of the values as they are at
 * that moment; nothing is queued. Busy for a whole period more, it gives its place to the next
 * one, and the sequence shows the gap. The lists belong to the bound session and end with it,
 * each one also when its lease runs out. No allocation, no thread.
 *
 * A list is written into its place as its pieces come, so the old one ends with the first
 * piece, also when the new one is then refused. Parts of an array or a struct are cut only
 * where a value of the type begins, and those that stand together in the list are of one
 * reading. It holds 12 bytes and a half for each item, and the push buffer; nothing of a value
 * is kept. DeviceServer has one built in. May still change.
 */
#ifndef TELEMETRY_INTEGRATION_ENCODED_LIST_ENDPOINT_HPP
#define TELEMETRY_INTEGRATION_ENCODED_LIST_ENDPOINT_HPP
#pragma once

#include <resource/BytesFile.hpp>
#include <resource/FileSystem.hpp>
#include <telemetry/Config.hpp>
#include <telemetry/model/Model.hpp>
#include <wire/ListWire.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>

namespace telemetry::integration::encoded {
namespace listwire = protocol::encoded::lists;

namespace detail {
// Whether a value of this type begins at this byte of it, or the whole ends there.
[[nodiscard]] inline bool valueBegins(const TypeRegistryView& types, TypeId id,
                                      std::uint32_t at) noexcept
{
	for (;;) {
		const auto* type = types.find(id);
		if (type == nullptr || at > type->wireBytes)
			return false;
		if (at == 0 || at == type->wireBytes)
			return true;
		if (type->kind == TypeKind::Array) {
			const auto* element = types.find(type->relatedTypeId);
			if (element == nullptr || element->wireBytes == 0)
				return false;
			at %= element->wireBytes;
			id = type->relatedTypeId;
		} else if (type->kind == TypeKind::Struct) {
			std::size_t i = 0;
			for (; i < type->memberCount; ++i) {
				const auto* member = types.find(type->memberData[i].typeId);
				if (member == nullptr)
					return false;
				if (at < member->wireBytes)
					break;
				at -= member->wireBytes;
			}
			if (i == type->memberCount)
				return false;
			id = type->memberData[i].typeId;
		} else {
			return false;
		}
	}
}

} // namespace detail

// Items: how many a list names at the most. Lists: how many there may be at once.
// Public methods:
// - file(): The subscribe.bin entry for the device's file table.
// - bind(), end(): The session pushes belong to; its end ends the lists.
// - pump(): The push to send now, or nothing.
// - active(), settings(), sequence(), name(), capability(), valid(): State, for the application
//   and its checks.
template<std::size_t Items, std::size_t Lists>
class BasicListEndpoint {
	static_assert(Items >= 1 && Items <= 5000, "a list names 1 to 5,000 items");
	static_assert(Lists >= 1 && Lists <= listwire::maxLists, "1 to 16 lists at once");
	static constexpr std::size_t headerBytes = protocol::encoded::headerBytes;
	static constexpr std::size_t none = Lists;
	static constexpr std::uint32_t none32 = 0xffffffff;

	// Eight bytes where the wire has twelve: a part lies in the first 64 KiB of its Field.
	struct Kept {
		std::uint32_t field;
		std::uint16_t first, bytes;

		friend constexpr bool operator==(const Kept&, const Kept&) = default;
	};

	using States = std::array<std::byte, listwire::stateBytes(Items)>;

	struct File {
		BasicListEndpoint& owner;

		resource::FileSize size() const noexcept
		{
			return listwire::capabilityBytes;
		}

		resource::ReadResult read(resource::Cursor cursor, resource::Output bytes) const noexcept
		{
			std::array<std::byte, listwire::capabilityBytes> image{};
			listwire::writeCapability(image, owner.capability_);
			return resource::BytesFile{std::span<const std::byte>{image}}.read(cursor, bytes);
		}

		resource::WriteResult write(resource::Cursor cursor, resource::Input bytes,
		                            bool final) noexcept
		{
			if (!owner.accept(cursor, bytes, final))
				return {resource::Status::InvalidData, cursor};
			return {resource::Status::Ok, cursor + bytes.size(),
			        static_cast<std::uint32_t>(bytes.size()), final};
		}
	};

public:
	struct Limits {
		std::uint32_t minPeriodMs = 10, minLeaseMs = 500, maxLeaseMs = 60000;
		std::uint16_t maxItems = static_cast<std::uint16_t>(Items);
		std::uint16_t pieceBytes = 512; // what one request of the device's server takes
	};

	// partBuffer: where a Field stands whole while parts of it are cut out, and so the largest of
	// which parts may be asked for. It is used only within pump(); DeviceServer lends the buffer
	// of its replies, which is free then.
	BasicListEndpoint(ModelView model, std::span<std::byte> pushBuffer,
	                  std::span<std::byte> partBuffer, Workspace& workspace, Limits limits) noexcept
	    : model_(model), buffer_(pushBuffer.first(std::min<std::size_t>(
	                         pushBuffer.size(), protocol::encoded::subscribe::wireMaxPushBytes))),
	      part_(partBuffer), workspace_(workspace), file_{*this},
	      capability_{static_cast<std::uint8_t>(Lists),
	                  listwire::offersEvery | listwire::offersChanged,
	                  limits.maxItems,
	                  limits.minPeriodMs,
	                  limits.minLeaseMs,
	                  limits.maxLeaseMs,
	                  static_cast<std::uint16_t>(buffer_.size()),
	                  limits.pieceBytes,
	                  static_cast<std::uint32_t>(partBuffer.size())}
	{}

	BasicListEndpoint(const BasicListEndpoint&) = delete;
	BasicListEndpoint& operator=(const BasicListEndpoint&) = delete;

	[[nodiscard]] resource::FileEntry file() noexcept
	{
		return resource::file(protocol::encoded::subscribe::path, file_);
	}

	// Whether the limits and the buffer make something a host can use.
	[[nodiscard]] bool valid() const noexcept
	{
		return capability_.maxItems <= Items && listwire::valid(capability_);
	}

	[[nodiscard]] const listwire::Capability& capability() const noexcept
	{
		return capability_;
	}

	// The session that pushes belong to; its end ends the lists.
	void bind(std::uint32_t session) noexcept
	{
		if (session != session_)
			end();
		session_ = session;
	}

	void end() noexcept
	{
		for (auto& list : lists_)
			list.active = false;
		coming_ = done_ = none;
	}

	[[nodiscard]] bool active(std::size_t number = 0) const noexcept
	{
		return lists_[number].active;
	}

	[[nodiscard]] const listwire::Settings& settings(std::size_t number = 0) const noexcept
	{
		return lists_[number].settings;
	}

	// The last push's sequence; one whose whole period the transmitter was busy counts.
	[[nodiscard]] std::uint32_t sequence(std::size_t number = 0) const noexcept
	{
		return lists_[number].sequence;
	}

	// What renews the list's lease, and what a host holds against its own.
	[[nodiscard]] std::uint32_t name(std::size_t number = 0) const noexcept
	{
		return ~lists_[number].crc;
	}

	// The push to send now, or nothing. Call it as often as the application likes with one u32
	// millisecond clock, from the owner loop and never from an interrupt (it runs the getters);
	// transmitterFree false keeps a push that is due for the next call, so it does not matter
	// whether a loop asks all the time or only when it can send. Of two lists that are due the
	// one that waited longer goes first. The frame lives in the push buffer until the next call.
	[[nodiscard]] std::span<const std::byte> pump(std::uint32_t now, bool transmitterFree) noexcept
	{
		TELEMETRY_ASSERT_OWNER();
		List* due = nullptr;
		for (auto& list : lists_) {
			if (!list.active)
				continue;
			if (list.restart) {
				list.leaseStart = now;
				if (list.fresh)
					list.nextDue = list.lastSent = now;
				list.restart = false;
			}
			if (now - list.leaseStart >= list.settings.leaseMs) {
				list.active = false;
				continue;
			}
			if (static_cast<std::int32_t>(now - list.nextDue) < 0)
				continue;
			if (!transmitterFree)
				missPeriods(list, now);
			else if (due == nullptr || now - list.nextDue > now - due->nextDue)
				due = &list;
		}
		if (due == nullptr)
			return {};
		due->nextDue = now + due->settings.periodMs;
		return due->settings.mode == listwire::Mode::Changed ? changed(*due, now)
		                                                     : every(*due, now);
	}

private:
	struct List {
		std::array<Kept, Items> items;
		listwire::Settings settings{};
		// The CRC over session, number and items, of the bytes as they came. Each push goes on
		// from it.
		std::uint32_t crc = 0;
		std::uint32_t valueBytes = 0, sequence = 0;
		std::uint32_t leaseStart = 0, nextDue = 0, lastSent = 0;
		bool active = false, restart = false, fresh = false;
		// Of the last push, for Changed: a mark of each item's value, and its state.
		std::array<std::uint32_t, Items> marks;
		States states;
	};

	// Another value has another mark: always when all that changed stands within four bytes, so
	// for every number of four bytes or fewer; else but for once in four thousand million, and
	// a heartbeat sends that one too. A CRC and no quicker mixing: one that I tried let two
	// changes side by side undo each other, once in some forty million.
	[[nodiscard]] static std::uint32_t markOf(std::span<const std::byte> value) noexcept
	{
		return listwire::crc32(~std::uint32_t{0}, value);
	}

	[[nodiscard]] static unsigned stateOf(const States& states, std::size_t i) noexcept
	{
		return std::to_integer<unsigned>(states[i / 4]) >> (2 * (i % 4)) & 3;
	}

	static void count(List& list, std::uint32_t pushes) noexcept
	{
		list.sequence += pushes;
		if (list.sequence == 0)
			list.sequence = 1;
	}

	static void missPeriods(List& list, std::uint32_t now) noexcept
	{
		const auto period = list.settings.periodMs;
		const auto periods = (now - list.nextDue) / period;
		list.nextDue += periods * period;
		if (periods != 0 && list.settings.mode == listwire::Mode::Every)
			count(list, periods);
	}

	// ---- The list, in pieces, each of whole items ----
	bool accept(resource::Cursor cursor, resource::Input bytes, bool final) noexcept
	{
		if (session_ == 0)
			return false;
		if (cursor == 0) {
			if (bytes.size() == listwire::renewalBytes)
				return final && renew(bytes);
			if (!begin(bytes))
				return final && ended_;
			bytes = bytes.subspan(listwire::listHeaderBytes);
			cursor = listwire::listHeaderBytes;
		}
		// A piece comes once more when its answer was lost; the last one, when its list runs.
		const bool runs = coming_ == none && done_ != none && lists_[done_].active;
		if (coming_ == none && !runs)
			return false;
		auto& list = lists_[runs ? done_ : coming_];
		const bool again = cursor != came_ || runs;
		const auto whole = listwire::listBytes(list.settings.items);
		if (cursor < listwire::listHeaderBytes || cursor > whole ||
		    bytes.size() % listwire::itemBytes != 0 || bytes.size() > whole - cursor ||
		    (again && cursor + bytes.size() != came_))
			return false;
		auto* item =
		    list.items.data() +
		    (static_cast<std::size_t>(cursor) - listwire::listHeaderBytes) / listwire::itemBytes;
		for (std::size_t at = 0; at < bytes.size(); at += listwire::itemBytes, ++item) {
			const auto wanted = listwire::loadItem(bytes, at);
			const Kept kept{wanted.field, static_cast<std::uint16_t>(wanted.first),
			                static_cast<std::uint16_t>(wanted.bytes)};
			if (again ? !(*item == kept) : (wanted.first | wanted.bytes) > 0xffff)
				return false;
			*item = kept;
		}
		if (again)
			return final == runs;
		list.crc = listwire::crc32(list.crc, bytes);
		came_ += bytes.size();
		return !final || finish();
	}

	// The head of a list. False when none comes: it is refused, or the end of one (ended_).
	bool begin(resource::Input bytes) noexcept
	{
		coming_ = done_ = none;
		ended_ = false;
		listwire::Settings wanted{};
		if (!listwire::readSettings(bytes, wanted) || wanted.number >= Lists)
			return false;
		auto& list = lists_[wanted.number];
		ended_ = wanted.mode == listwire::Mode::Off || wanted.items == 0;
		if (!ended_ && !listwire::offers(capability_, wanted))
			return false;
		list.active = false; // its end, or its place is being written over
		if (ended_)
			return false;
		list.settings = wanted;
		list.crc = listwire::beginList(session_, wanted.number);
		coming_ = wanted.number;
		came_ = listwire::listHeaderBytes;
		return true;
	}

	// Only the whole is judged, and only then the list runs.
	bool finish() noexcept
	{
		auto& list = lists_[coming_];
		const auto number = std::exchange(coming_, none);
		if (came_ != listwire::listBytes(list.settings.items))
			return false;
		std::size_t values = 0;
		for (const auto& item : itemsOf(list)) {
			const auto* entry = model_.fields.find(item.field);
			const auto type = model_.fieldTypeId(item.field);
			if (entry == nullptr || !type || item.bytes == 0 || item.bytes > entry->wireBytes ||
			    item.first > entry->wireBytes - item.bytes)
				return false;
			if (item.bytes != entry->wireBytes &&
			    (entry->wireBytes > part_.size() ||
			     !detail::valueBegins(model_.types, *type, item.first) ||
			     !detail::valueBegins(model_.types, *type, std::uint32_t{item.first} + item.bytes)))
				return false;
			values += item.bytes;
			if (values > buffer_.size())
				return false;
		}
		if (listwire::mostPushBytes(list.settings.mode, list.settings.items, values) >
		    buffer_.size())
			return false;
		list.valueBytes = static_cast<std::uint32_t>(values);
		list.active = list.restart = list.fresh = true;
		done_ = number;
		return true;
	}

	bool renew(resource::Input bytes) noexcept
	{
		std::uint8_t number = 0;
		std::uint32_t wanted = 0;
		if (!listwire::readRenewal(bytes, number, wanted) || number >= Lists ||
		    !lists_[number].active || name(number) != wanted)
			return false;
		lists_[number].restart = true;
		return true;
	}

	[[nodiscard]] static std::span<const Kept> itemsOf(const List& list) noexcept
	{
		return std::span<const Kept>(list.items).first(list.settings.items);
	}

	// ---- The pushes ----
	// Every item at its full width, one behind the other; true when one of them is not well, and
	// then states_ has all of them. Parts of one Field that stand together are of one reading.
	bool readAll(const List& list, std::span<std::byte> out) noexcept
	{
		const auto items = itemsOf(list);
		bool troubled = false;
		std::uint32_t held = none32; // the Field that stands in part_
		auto state = listwire::State::Ok;
		for (std::size_t i = 0; i < items.size(); ++i) {
			const auto& item = items[i];
			const auto* entry = model_.fields.find(item.field);
			const bool whole = item.bytes == entry->wireBytes;
			if (whole || held != item.field) {
				const auto read = entry->readEncoded(
				    whole ? out.first(item.bytes) : part_.first(entry->wireBytes), workspace_);
				state = read.dispatch == DispatchStatus::Ok && read.written == entry->wireBytes
				            ? listwire::State::Ok
				        : read.dispatch == DispatchStatus::Unavailable
				            ? listwire::State::Unavailable
				            : listwire::State::NotRead;
				held = whole ? none32 : item.field;
			}
			if (state != listwire::State::Ok) {
				std::memset(out.data(), 0, item.bytes);
				if (!std::exchange(troubled, true))
					states_.fill(std::byte{0});
				states_[i / 4] |= std::byte(unsigned(state) << (2 * (i % 4)));
			} else if (!whole) {
				std::memcpy(out.data(), part_.data() + item.first, item.bytes);
			}
			out = out.subspan(item.bytes);
		}
		return troubled;
	}

	std::span<const std::byte> every(List& list, std::uint32_t now) noexcept
	{
		const auto head = listwire::pushHeaderBytes;
		const bool troubled = readAll(list, buffer_.subspan(head));
		std::size_t size = head + list.valueBytes;
		if (troubled) {
			const auto states = listwire::stateBytes(list.settings.items);
			std::memmove(buffer_.data() + head + states, buffer_.data() + head, list.valueBytes);
			std::memcpy(buffer_.data() + head, states_.data(), states);
			size += states;
		}
		return made(list, now, troubled ? listwire::withStates : 0, size);
	}

	// The items whose value or state is another one than in the last push, or all of them: in the
	// first push, and when none went out for a heartbeat.
	std::span<const std::byte> changed(List& list, std::uint32_t now) noexcept
	{
		const auto items = itemsOf(list);
		const auto count = items.size();
		const auto presence = listwire::presenceBytes(count);
		// Read behind the room that presence and states take at the most.
		auto from = listwire::pushHeaderBytes + presence + listwire::stateBytes(count);
		if (!readAll(list, buffer_.subspan(from)))
			states_.fill(std::byte{0});
		const bool all = list.fresh || now - list.lastSent >= list.settings.heartbeatMs;
		const auto there = buffer_.subspan(listwire::pushHeaderBytes, presence);
		std::ranges::fill(there, std::byte{0});
		std::size_t n = 0, at = from;
		bool troubled = false;
		for (std::size_t i = 0; i < count; ++i) {
			const auto mark = markOf(buffer_.subspan(at, items[i].bytes));
			at += items[i].bytes;
			if (!all && mark == list.marks[i] && stateOf(states_, i) == stateOf(list.states, i))
				continue;
			list.marks[i] = mark;
			if (presence != 0)
				there[i / 8] |= std::byte(1 << (i % 8));
			troubled = troubled || stateOf(states_, i) != 0;
			++n;
		}
		if (n == 0)
			return {};
		list.states = states_;
		const bool whole = n == count; // then no bit has to say so
		const auto form = static_cast<std::uint8_t>((whole ? 0 : listwire::withPresence) |
		                                            (troubled ? listwire::withStates : 0));
		auto to = listwire::valuesAt(form, count, n);
		if (whole) {
			std::memmove(buffer_.data() + to, buffer_.data() + from, list.valueBytes);
			if (troubled)
				std::memcpy(buffer_.data() + listwire::pushHeaderBytes, states_.data(),
				            listwire::stateBytes(count));
			return made(list, now, form, to + list.valueBytes);
		}
		const auto states = listwire::pushHeaderBytes + presence;
		if (troubled)
			std::ranges::fill(buffer_.subspan(states, listwire::stateBytes(n)), std::byte{0});
		n = 0;
		for (std::size_t i = 0; i < count; ++i) {
			const std::size_t bytes = items[i].bytes;
			if ((there[i / 8] >> (i % 8) & std::byte{1}) != std::byte{0}) {
				if (troubled)
					buffer_[states + n / 4] |= std::byte(stateOf(states_, i) << (2 * (n % 4)));
				std::memmove(buffer_.data() + to, buffer_.data() + from, bytes);
				to += bytes;
				++n;
			}
			from += bytes;
		}
		return made(list, now, form, to);
	}

	std::span<const std::byte> made(List& list, std::uint32_t now, std::uint8_t form,
	                                std::size_t size) noexcept
	{
		count(list, 1);
		list.lastSent = now;
		list.fresh = false;
		const auto frame = buffer_.first(size);
		listwire::sealPush(frame, session_, list.settings.number, list.crc, list.sequence, now,
		                   form);
		return frame;
	}

	ModelView model_;
	std::span<std::byte> buffer_, part_;
	Workspace& workspace_;
	File file_;
	listwire::Capability capability_;
	std::array<List, Lists> lists_{};
	States states_{}; // of the push that is being made
	// The list whose pieces are coming, the one that came whole last, and how much of it came.
	std::size_t coming_ = none, done_ = none, came_ = 0;
	bool ended_ = false;
	std::uint32_t session_ = 0;
};
} // namespace telemetry::integration::encoded
#endif // TELEMETRY_INTEGRATION_ENCODED_LIST_ENDPOINT_HPP
