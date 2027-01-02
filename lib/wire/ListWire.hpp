/*
 * @file ListWire.hpp
 * @brief Pushes of a list that was agreed once: the list, its lease, and a push without names.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * doc/DevicePushedValues.md. The host writes which bytes of which Fields it wants; the
 * device sends them without names: a stamp, the time, the values. The stamp is a CRC-32
 * that begins with the session, the number of the list and its items, as each side holds
 * them itself, and goes on over the push. So it proves both, whose values these are and that
 * none was changed on the way. A push is taken when session, stamp and its exact length agree,
 * and not otherwise. SubscribeWire.hpp has the form of devices built before SDK 1.8.0.
 *
 * subscribe.bin, read: what the device offers, 28 bytes, little-endian as all of it
 *   0 "TSB2"  4 u8 lists at once, 1  5 u8 modes  6 u16 items in a list  8 u32 shortest period
 *  12 u32 shortest lease  16 u32 longest lease  20 u16 largest push  22 u16 longest piece of a
 *  list in one write  24 u32 largest Field of which a part may be asked for
 *
 * subscribe.bin, written: a list, in pieces of whole items when it is long
 *   0 "TSB2"  4 u8 which list, 0  5 u8 mode  6 u16 items  8 u32 period
 *  12 u32 heartbeat  16 u32 lease  20 each item: u32 Field, u32 first byte, u32 bytes
 * or its lease once more, 12 bytes
 *   0 "TSB2"  4 u8 which list, 0  5 u8 4  6 u16 0  8 u32 the CRC-32 of the list alone
 *
 * There is one list, number 0, and a device refuses another. More may come later without a
 * break: a device then says how many, and the pieces of one have its number in the upper half of
 * their cursor.
 *
 * A push: the header of every frame, flags 2, operation 8, the sequence of its list, then
 *  32 u32 stamp, over all but itself  36 u32 the device's milliseconds  40 u8 form
 *  form >> 4: which list
 *  form & 2: a bit for each item, 1 where it is there; else all are
 *  form & 1: two bits for each item that is there, how its reading went; else all went well
 *  the items that are there, in the order of the list, each at its full width
 *
 * May still change.
 */
#ifndef TELEMETRY_PROTOCOL_LIST_WIRE_HPP
#define TELEMETRY_PROTOCOL_LIST_WIRE_HPP
#pragma once

#include <wire/SubscribeWire.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace telemetry::protocol::encoded::lists {
using subscribe::Input;
using subscribe::Output;
using subscribe::detail::load;
using subscribe::detail::store;

inline constexpr std::uint32_t magic = 0x32425354; // "TSB2"
inline constexpr std::size_t capabilityBytes = 28;
inline constexpr std::size_t listHeaderBytes = 20, itemBytes = 12, renewalBytes = 12;
inline constexpr std::size_t pushHeaderBytes = headerBytes + 9;
inline constexpr std::size_t stampOffset = headerBytes, timeOffset = 36, formOffset = 40;
inline constexpr std::uint8_t withStates = 1, withPresence = 2;   // of a push's form
inline constexpr std::uint8_t offersEvery = 1, offersChanged = 2; // of a device's modes
inline constexpr std::size_t maxLists = 16;

enum class Mode : std::uint8_t {
	Off = 0,     // the end of a list
	Every = 1,   // all of it each period
	Changed = 2, // the items that are another value, and all of it each heartbeat
	Renew = 4    // its lease once more
};

// How the reading of an item went; zeros stand in its place unless Ok. The fourth number has no
// name: of a device made later it is that item's, which was not read, and the others stand.
enum class State : std::uint8_t {
	Ok = 0,
	Unavailable = 1,
	NotRead = 2
};

// Some bytes of a Field's value as it is encoded; both ends where a value of its type begins.
// The whole of it: 0 and its length.
struct Item {
	std::uint32_t field = 0, first = 0, bytes = 0;

	friend constexpr bool operator==(const Item&, const Item&) = default;
};

struct Settings {
	std::uint8_t number = 0; // which list of the device: there is one
	Mode mode = Mode::Off;
	std::uint16_t items = 0;
	std::uint32_t periodMs = 0;
	std::uint32_t heartbeatMs = 0; // Changed: at least the period
	std::uint32_t leaseMs = 0;
};

// What a device offers.
struct Capability {
	std::uint8_t lists = 0, modes = 0;
	std::uint16_t maxItems = 0;
	std::uint32_t minPeriodMs = 0, minLeaseMs = 0, maxLeaseMs = 0;
	std::uint16_t pushBytes = 0;  // the largest push, its header in it
	std::uint16_t pieceBytes = 0; // the longest piece of a list in one write
	std::uint32_t partBytes = 0;  // the largest Field of which a part may be asked for
};

// ---- The check ----
// Four bits at a time: a table of 64 bytes, and some eleven cycles of a Cortex-M7 a byte.
[[nodiscard]] constexpr std::uint32_t crc32(std::uint32_t crc, Input bytes) noexcept
{
	constexpr auto table = [] {
		std::array<std::uint32_t, 16> made{};
		for (std::uint32_t i = 0; i < 16; ++i) {
			auto value = i;
			for (int bit = 0; bit < 4; ++bit)
				value = (value >> 1) ^ ((value & 1) != 0 ? 0xedb88320u : 0u);
			made[i] = value;
		}
		return made;
	}();
	for (const auto byte : bytes) {
		crc ^= std::to_integer<std::uint32_t>(byte);
		crc = (crc >> 4) ^ table[crc & 15];
		crc = (crc >> 4) ^ table[crc & 15];
	}
	return crc;
}

// Where the CRC of a list begins; its items follow, as they stand on the wire.
[[nodiscard]] constexpr std::uint32_t beginList(std::uint32_t session, std::uint8_t number) noexcept
{
	std::array<std::byte, 5> head{};
	store<std::uint32_t>(head, 0, session);
	head[4] = std::byte{number};
	return crc32(~std::uint32_t{0}, head);
}

// The stamp of a push that stands there, whose list has come to this CRC.
[[nodiscard]] constexpr std::uint32_t stampOf(std::uint32_t list, Input push) noexcept
{
	return ~crc32(crc32(list, push.first(stampOffset)), push.subspan(stampOffset + 4));
}

// ---- The list ----
constexpr void storeItem(Output bytes, std::size_t offset, const Item& item) noexcept
{
	store<std::uint32_t>(bytes, offset, item.field);
	store<std::uint32_t>(bytes, offset + 4, item.first);
	store<std::uint32_t>(bytes, offset + 8, item.bytes);
}

[[nodiscard]] constexpr Item loadItem(Input bytes, std::size_t offset) noexcept
{
	return {load<std::uint32_t>(bytes, offset), load<std::uint32_t>(bytes, offset + 4),
	        load<std::uint32_t>(bytes, offset + 8)};
}

[[nodiscard]] constexpr std::size_t listBytes(std::size_t items) noexcept
{
	return listHeaderBytes + items * itemBytes;
}

// The head of a list. Its items follow with writeItems().
constexpr void writeSettings(std::span<std::byte, listHeaderBytes> out,
                             const Settings& settings) noexcept
{
	store<std::uint32_t>(out, 0, magic);
	out[4] = std::byte{settings.number};
	out[5] = std::byte(settings.mode);
	store<std::uint16_t>(out, 6, settings.items);
	store<std::uint32_t>(out, 8, settings.periodMs);
	store<std::uint32_t>(out, 12, settings.heartbeatMs);
	store<std::uint32_t>(out, 16, settings.leaseMs);
}

// False when the bytes do not begin with the head of a list.
[[nodiscard]] constexpr bool readSettings(Input bytes, Settings& settings) noexcept
{
	if (bytes.size() < listHeaderBytes || load<std::uint32_t>(bytes, 0) != magic ||
	    std::to_integer<unsigned>(bytes[5]) > unsigned(Mode::Changed))
		return false;
	settings = {std::to_integer<std::uint8_t>(bytes[4]), static_cast<Mode>(bytes[5]),
	            load<std::uint16_t>(bytes, 6),           load<std::uint32_t>(bytes, 8),
	            load<std::uint32_t>(bytes, 12),          load<std::uint32_t>(bytes, 16)};
	return true;
}

// How long the piece is that begins at cursor, of whole items, for a device that takes so many
// bytes in one write. The first holds the head.
[[nodiscard]] constexpr std::size_t pieceOf(std::size_t items, std::size_t cursor,
                                            std::size_t pieceBytes) noexcept
{
	const auto head = cursor == 0 ? listHeaderBytes : std::size_t{0};
	const auto room = pieceBytes > head ? (pieceBytes - head) / itemBytes * itemBytes : 0;
	const auto left = listBytes(items) - cursor - head;
	return head + (left < room ? left : room);
}

// The piece itself, as long as pieceOf() said.
constexpr void writePiece(Output out, const Settings& settings, std::span<const Item> items,
                          std::size_t cursor) noexcept
{
	if (cursor == 0) {
		writeSettings(out.first<listHeaderBytes>(), settings);
		out = out.subspan(listHeaderBytes);
		cursor = listHeaderBytes;
	}
	auto next = (cursor - listHeaderBytes) / itemBytes;
	for (std::size_t at = 0; at + itemBytes <= out.size(); at += itemBytes)
		storeItem(out, at, items[next++]);
}

constexpr void writeRenewal(std::span<std::byte, renewalBytes> out, std::uint8_t number,
                            std::uint32_t crc) noexcept
{
	store<std::uint32_t>(out, 0, magic);
	out[4] = std::byte{number};
	out[5] = std::byte(Mode::Renew);
	store<std::uint16_t>(out, 6, std::uint16_t{0});
	store<std::uint32_t>(out, 8, crc);
}

[[nodiscard]] constexpr bool readRenewal(Input bytes, std::uint8_t& number,
                                         std::uint32_t& crc) noexcept
{
	if (bytes.size() != renewalBytes || load<std::uint32_t>(bytes, 0) != magic ||
	    bytes[5] != std::byte(Mode::Renew) || load<std::uint16_t>(bytes, 6) != 0)
		return false;
	number = std::to_integer<std::uint8_t>(bytes[4]);
	crc = load<std::uint32_t>(bytes, 8);
	return true;
}

// ---- What a device offers ----
constexpr void writeCapability(std::span<std::byte, capabilityBytes> out,
                               const Capability& capability) noexcept
{
	store<std::uint32_t>(out, 0, magic);
	out[4] = std::byte{capability.lists};
	out[5] = std::byte{capability.modes};
	store<std::uint16_t>(out, 6, capability.maxItems);
	store<std::uint32_t>(out, 8, capability.minPeriodMs);
	store<std::uint32_t>(out, 12, capability.minLeaseMs);
	store<std::uint32_t>(out, 16, capability.maxLeaseMs);
	store<std::uint16_t>(out, 20, capability.pushBytes);
	store<std::uint16_t>(out, 22, capability.pieceBytes);
	store<std::uint32_t>(out, 24, capability.partBytes);
}

[[nodiscard]] constexpr bool valid(const Capability& capability) noexcept
{
	return capability.lists >= 1 && capability.lists <= maxLists &&
	       (capability.modes & offersEvery) != 0 && capability.maxItems >= 1 &&
	       capability.minPeriodMs >= 1 && capability.minLeaseMs >= 1 &&
	       capability.minLeaseMs <= capability.maxLeaseMs &&
	       capability.pushBytes > pushHeaderBytes && capability.pieceBytes >= listHeaderBytes;
}

// False when the bytes are none, or offer what no device can. A device made later may offer a mode
// that has no name here, or say more behind these bytes: both are passed over, and the rest holds.
[[nodiscard]] constexpr bool readCapability(Input bytes, Capability& capability) noexcept
{
	if (bytes.size() < capabilityBytes || load<std::uint32_t>(bytes, 0) != magic)
		return false;
	capability = {std::to_integer<std::uint8_t>(bytes[4]),
	              static_cast<std::uint8_t>(std::to_integer<unsigned>(bytes[5]) &
	                                        (offersEvery | offersChanged)),
	              load<std::uint16_t>(bytes, 6),
	              load<std::uint32_t>(bytes, 8),
	              load<std::uint32_t>(bytes, 12),
	              load<std::uint32_t>(bytes, 16),
	              load<std::uint16_t>(bytes, 20),
	              load<std::uint16_t>(bytes, 22),
	              load<std::uint32_t>(bytes, 24)};
	return valid(capability);
}

// Whether a device of this capability takes a list with these settings. Of the items it judges
// itself, when it has them all.
[[nodiscard]] constexpr bool offers(const Capability& capability, const Settings& wanted) noexcept
{
	const bool changed = wanted.mode == Mode::Changed;
	return wanted.number < capability.lists && wanted.items >= 1 &&
	       wanted.items <= capability.maxItems &&
	       (wanted.mode == Mode::Every || (changed && (capability.modes & offersChanged) != 0 &&
	                                       wanted.heartbeatMs >= wanted.periodMs)) &&
	       wanted.periodMs >= capability.minPeriodMs && wanted.periodMs <= 0x7fffffff &&
	       wanted.leaseMs >= capability.minLeaseMs && wanted.leaseMs <= capability.maxLeaseMs;
}

// ---- A push ----
// The bits that say which items are there. A single one is there, or there is no push.
[[nodiscard]] constexpr std::size_t presenceBytes(std::size_t items) noexcept
{
	return items > 1 ? (items + 7) / 8 : 0;
}

[[nodiscard]] constexpr std::size_t stateBytes(std::size_t items) noexcept
{
	return (items + 3) / 4;
}

// Where the values begin, in a push of a list of so many items of which so many are there.
[[nodiscard]] constexpr std::size_t valuesAt(std::uint8_t form, std::size_t items,
                                             std::size_t there) noexcept
{
	return pushHeaderBytes + ((form & withPresence) != 0 ? presenceBytes(items) : 0) +
	       ((form & withStates) != 0 ? stateBytes(there) : 0);
}

// The longest push of a list: the device holds its buffer against it, and a host may before it
// writes the list.
[[nodiscard]] constexpr std::size_t mostPushBytes(Mode mode, std::size_t items,
                                                  std::size_t valueBytes) noexcept
{
	return pushHeaderBytes + (mode == Mode::Changed ? presenceBytes(items) : 0) +
	       stateBytes(items) + valueBytes;
}

// The head and the stamp of a push whose body, from valuesAt() and the bits before it on, stands
// there already. list: the CRC of its list.
constexpr void sealPush(Output frame, std::uint32_t session, std::uint8_t number,
                        std::uint32_t list, std::uint32_t sequence, std::uint32_t deviceMs,
                        std::uint8_t form) noexcept
{
	for (std::size_t i = 0; i < pushHeaderBytes; ++i)
		frame[i] = std::byte{0};
	store<std::uint32_t>(frame, 0, encoded::magic);
	frame[4] = std::byte{encoded::version};
	frame[5] = std::byte{subscribe::pushFlags};
	frame[6] = std::byte{subscribe::pushOperation};
	store<std::uint32_t>(frame, 8, session);
	store<std::uint32_t>(frame, 12, sequence);
	store<std::uint32_t>(frame, 20, static_cast<std::uint32_t>(frame.size() - headerBytes));
	store<std::uint32_t>(frame, timeOffset, deviceMs);
	frame[formOffset] = std::byte(form | number << 4);
	store<std::uint32_t>(frame, stampOffset, stampOf(list, frame));
}

// What a host holds of a list: its items as it wrote them, and what follows from them.
struct Held {
	std::uint32_t session = 0;
	std::uint8_t number = 0;
	std::uint32_t list = 0; // the CRC that its pushes begin with
	std::span<const Item> items{};
	std::size_t valueBytes = 0; // of all items together

	// The CRC-32 of the list, which renews its lease.
	[[nodiscard]] constexpr std::uint32_t crc() const noexcept
	{
		return ~list;
	}
};

// The items are borrowed.
[[nodiscard]] constexpr Held hold(std::uint32_t session, std::uint8_t number,
                                  std::span<const Item> items) noexcept
{
	Held held{session, number, beginList(session, number), items, 0};
	for (const auto& item : items) {
		std::array<std::byte, itemBytes> wire{};
		storeItem(wire, 0, item);
		held.list = crc32(held.list, wire);
		held.valueBytes += item.bytes;
	}
	return held;
}

// Which list a push says it is of; 255 when it is none.
[[nodiscard]] constexpr std::uint8_t numberOf(Input frame) noexcept
{
	return subscribe::isPush(frame) && frame.size() >= pushHeaderBytes
	           ? static_cast<std::uint8_t>(std::to_integer<unsigned>(frame[formOffset]) >> 4)
	           : std::uint8_t{255};
}

enum class Taken : std::uint8_t {
	Ok,
	NoPush,
	OtherSession,
	Stamp, // another list's, this one's as it was before, or changed on the way
	Length // the stamp is right, but the bytes are not as many, or form has a flag without a name
};

// A push that was taken, borrowed from its frame. PushItems reads it.
struct Push {
	Taken taken = Taken::NoPush;
	std::uint32_t sequence = 0, deviceMs = 0;
	std::uint8_t form = 0;
	Input frame{};
	std::size_t values = 0; // where they begin
	std::size_t there = 0;  // how many items it holds

	constexpr explicit operator bool() const noexcept
	{
		return taken == Taken::Ok;
	}
};

namespace detail {
[[nodiscard]] constexpr bool there(Input frame, std::size_t item) noexcept
{
	return (std::to_integer<unsigned>(frame[pushHeaderBytes + item / 8]) >> (item % 8) & 1) != 0;
}
} // namespace detail

[[nodiscard]] constexpr Push readPush(Input frame, const Held& held) noexcept
{
	const auto parsed = subscribe::parsePush(frame);
	if (!parsed || frame.size() < pushHeaderBytes)
		return {};
	if (parsed.push.session != held.session)
		return {Taken::OtherSession};
	const auto form = std::to_integer<std::uint8_t>(frame[formOffset]);
	if (form >> 4 != held.number ||
	    load<std::uint32_t>(frame, stampOffset) != stampOf(held.list, frame))
		return {Taken::Stamp};
	Push push{Taken::Ok,
	          parsed.push.sequence,
	          load<std::uint32_t>(frame, timeOffset),
	          static_cast<std::uint8_t>(form & 15),
	          frame,
	          0,
	          held.items.size()};
	auto bytes = held.valueBytes;
	if ((push.form & ~(withStates | withPresence)) != 0)
		return {Taken::Length};
	if ((push.form & withPresence) != 0) {
		if (frame.size() < valuesAt(withPresence, held.items.size(), 0))
			return {Taken::Length};
		push.there = bytes = 0;
		for (std::size_t i = 0; i < held.items.size(); ++i)
			if (presenceBytes(held.items.size()) == 0 || detail::there(frame, i)) {
				++push.there;
				bytes += held.items[i].bytes;
			}
	}
	push.values = valuesAt(push.form, held.items.size(), push.there);
	if (frame.size() != push.values + bytes)
		return {Taken::Length};
	return push;
}

// One item of a push: its place in the list, how its reading went, its bytes.
struct PushItem {
	std::size_t index = 0;
	State state = State::Ok;
	Input bytes{};
};

// The items that a push holds, in the order of the list:
//   for (const auto item : PushItems(push, held)) show(item.index, item.bytes);
// Both are borrowed; the push is one that readPush() took with this list.
class PushItems {
public:
	class Iterator {
	public:
		using value_type = PushItem;
		using difference_type = std::ptrdiff_t;

		constexpr Iterator() noexcept = default;

		constexpr Iterator(const Push* push, const Held* held, std::size_t index) noexcept
		    : push_(push), held_(held), index_(index), at_(push->values)
		{
			skip();
		}

		[[nodiscard]] constexpr PushItem operator*() const noexcept
		{
			auto state = State::Ok;
			if ((push_->form & withStates) != 0) {
				const auto states = valuesAt(push_->form & withPresence, held_->items.size(), 0);
				state = static_cast<State>(
				    std::to_integer<unsigned>(push_->frame[states + n_ / 4]) >> (2 * (n_ % 4)) & 3);
			}
			return {index_, state, push_->frame.subspan(at_, held_->items[index_].bytes)};
		}

		constexpr Iterator& operator++() noexcept
		{
			at_ += held_->items[index_].bytes;
			++n_;
			++index_;
			skip();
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
			return left.index_ == right.index_;
		}

	private:
		constexpr void skip() noexcept
		{
			while (index_ < held_->items.size() && (push_->form & withPresence) != 0 &&
			       presenceBytes(held_->items.size()) != 0 && !detail::there(push_->frame, index_))
				++index_;
		}

		const Push* push_ = nullptr;
		const Held* held_ = nullptr;
		std::size_t index_ = 0, n_ = 0, at_ = 0;
	};

	constexpr PushItems(const Push& push, const Held& held) noexcept : push_(&push), held_(&held)
	{}

	// A temporary would be gone before the first item is read.
	constexpr PushItems(const Push&&, const Held&) = delete;
	constexpr PushItems(const Push&, const Held&&) = delete;

	[[nodiscard]] constexpr Iterator begin() const noexcept
	{
		return {push_, held_, *push_ ? 0 : held_->items.size()};
	}

	[[nodiscard]] constexpr Iterator end() const noexcept
	{
		return {push_, held_, held_->items.size()};
	}

private:
	const Push* push_;
	const Held* held_;
};
} // namespace telemetry::protocol::encoded::lists
#endif // TELEMETRY_PROTOCOL_LIST_WIRE_HPP
