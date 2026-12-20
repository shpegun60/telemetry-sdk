/*
 * @file ModbusMapWire.hpp
 * @brief The bytes of /telemetry/modbus.bin (TMB1) as a host reads them: the header and every entry, checked.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * A device built with a Modbus map (doc/ModbusMap.md) serves its map as this
 * read-only file, so a telemetry host can show it and export it for whoever
 * configures the SCADA - the host never speaks Modbus. parse() checks the
 * bytes and gives the header; entryAt(i) reads the i-th entry from them. No
 * heap, no Qt: the entries stay in the caller's bytes.
 *
 *   header, 32 bytes
 *     0 char[4] "TMB1"     4 u8 version (1 or 2) 5 u8 wordOrder (0 high word first, 1 low word first)
 *     6 u8 unitId (0 any)  7 u8 flags = 0       8 u16 tcpPort (0 not known)   10 u16 reserved = 0
 *    12 u32 entryCount    16 u64 descriptorFingerprint
 *    24 u64 mapHash (FNV-1a-64, WireV3's basis and prime, over every entry byte except origin)
 *   entry, 32 bytes in version 2 (24 in version 1), sorted by table and then address
 *     0 u8 table (1 coil, 2 discrete input, 3 input register, 4 holding register)
 *     1 u8 registerCount (1, 2 or 4; 1 for a coil or a discrete input, one bit)
 *     2 u16 address        4 u32 packedId       8 u32 byteOffset (in the canonical wire value)
 *    12 u8 scalarCode     13 u8 servedCode     14 u8 access (1 read, 3 read and write)
 *    15 u8 origin (0 automatic, 1 lock, 2 pin)  16 f64 scale (value = registers x scale)
 *    version 2 only (MB-1d):
 *    24 u8 category (1 Field, 2 Command, 3 Service)
 *    25 u8 part (0 a Field's value, 1 request, 2 call number, 3 response, 4 status)
 *    26 u8[6] reserved = 0
 *   A version-1 map is all Fields' values. A call's byteOffset is in its
 *   request's or response's canonical wire value; its call number is one u16,
 *   its status two (the last call number, then its code).
 *
 * Refused, with the reason: a size other than 32 + entryBytes x entryCount or
 * past maxBytes, another magic or version, flags or reserved bits set, an
 * entry whose table, width, access, origin, scale, category or part no map
 * makes, entries out of order or overlapping in one table, a hash that does
 * not match. A host joins
 * the entries to the descriptor it read for names, types and units; a
 * fingerprint that is not that descriptor's is the caller's to report, as for
 * values.bin. An empty file is no map.
 */
#ifndef TELEMETRY_PROTOCOL_MODBUS_MAP_WIRE_HPP
#define TELEMETRY_PROTOCOL_MODBUS_MAP_WIRE_HPP
#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>

namespace telemetry::protocol::modbus_map {
inline constexpr std::string_view path = "/telemetry/modbus.bin";
inline constexpr std::size_t headerBytes = 32;
inline constexpr std::size_t entryBytes = 32;   // version 2
inline constexpr std::size_t entryBytesV1 = 24; // version 1, before MB-1d
inline constexpr std::size_t maxBytes = 4u * 1024u * 1024u;
inline constexpr std::uint64_t fnvBasis = 0xcbf29ce484222325ULL;
inline constexpr std::uint64_t fnvPrime = 0x100000001b3ULL;

enum class Table : std::uint8_t {
	Coil = 1,
	DiscreteInput = 2,
	Input = 3,
	Holding = 4
};

enum class Problem : std::uint8_t {
	None,
	Empty,
	Size,
	Magic,
	Version,
	Reserved,
	Entry,
	Order,
	Hash
};

// The endpoint an entry belongs to; a Command and a Field may share a packed id.
enum class Category : std::uint8_t {
	Field = 1,
	Command = 2,
	Service = 3
};

// What an entry holds: a Field's value, or a part of a Command or a Service.
enum class Part : std::uint8_t {
	Value = 0,
	Request = 1,
	Call = 2,
	Response = 3,
	Status = 4
};

struct Header {
	std::uint8_t version = 2;
	std::uint8_t wordOrder = 0; // 0 high word first, 1 low word first
	std::uint8_t unitId = 0;    // 0 answers any
	std::uint16_t tcpPort = 0;  // 0 not known
	std::uint32_t entryCount = 0;
	std::uint64_t fingerprint = 0;
	std::uint64_t mapHash = 0;
};

struct Entry {
	Table table = Table::Holding;
	std::uint8_t registers = 1;
	std::uint16_t address = 0;
	std::uint32_t packedId = 0;
	std::uint32_t byteOffset = 0;
	std::uint8_t scalarCode = 0;
	std::uint8_t servedCode = 0;
	std::uint8_t access = 1;
	std::uint8_t origin = 0;
	double scale = 1.0;
	Category category = Category::Field;
	Part part = Part::Value;

	[[nodiscard]] constexpr bool writable() const noexcept
	{
		return access == 3;
	}

	[[nodiscard]] constexpr bool bit() const noexcept
	{
		return table == Table::Coil || table == Table::DiscreteInput;
	}

	// Addresses the entry takes in its table: a register count, or one bit.
	[[nodiscard]] constexpr std::uint32_t span() const noexcept
	{
		return bit() ? 1u : registers;
	}

	// The address in the Modicon numbering a SCADA shows: 00001.., 10001..,
	// 30001.., 40001.. .
	[[nodiscard]] constexpr std::uint32_t modicon() const noexcept
	{
		const std::uint32_t base = table == Table::Coil            ? 1u
		                           : table == Table::DiscreteInput ? 10001u
		                           : table == Table::Input         ? 30001u
		                                                           : 40001u;
		return base + address;
	}
};

namespace detail {
inline std::uint64_t little(std::span<const std::byte> bytes, std::size_t at,
                            std::size_t size) noexcept
{
	std::uint64_t value = 0;
	for (std::size_t i = 0; i < size; ++i)
		value |= std::uint64_t(std::to_integer<std::uint8_t>(bytes[at + i])) << (8 * i);
	return value;
}

// The size of an entry of the map's version.
inline std::size_t entrySize(std::span<const std::byte> bytes) noexcept
{
	return bytes.size() > 4 && std::to_integer<std::uint8_t>(bytes[4]) == 1 ? entryBytesV1
	                                                                        : entryBytes;
}
} // namespace detail

// The entry at index of a map parse() accepted.
inline Entry entryAt(std::span<const std::byte> bytes, std::uint32_t index) noexcept
{
	const auto size = detail::entrySize(bytes);
	const auto at = headerBytes + size * std::size_t(index);
	Entry entry;
	entry.table = static_cast<Table>(detail::little(bytes, at, 1));
	entry.registers = static_cast<std::uint8_t>(detail::little(bytes, at + 1, 1));
	entry.address = static_cast<std::uint16_t>(detail::little(bytes, at + 2, 2));
	entry.packedId = static_cast<std::uint32_t>(detail::little(bytes, at + 4, 4));
	entry.byteOffset = static_cast<std::uint32_t>(detail::little(bytes, at + 8, 4));
	entry.scalarCode = static_cast<std::uint8_t>(detail::little(bytes, at + 12, 1));
	entry.servedCode = static_cast<std::uint8_t>(detail::little(bytes, at + 13, 1));
	entry.access = static_cast<std::uint8_t>(detail::little(bytes, at + 14, 1));
	entry.origin = static_cast<std::uint8_t>(detail::little(bytes, at + 15, 1));
	entry.scale = std::bit_cast<double>(detail::little(bytes, at + 16, 8));
	if (size == entryBytes) {
		entry.category = static_cast<Category>(detail::little(bytes, at + 24, 1));
		entry.part = static_cast<Part>(detail::little(bytes, at + 25, 1));
	}
	return entry;
}

// Checks the bytes of a modbus.bin and gives its header.
inline Problem parse(std::span<const std::byte> bytes, Header& out) noexcept
{
	out = {};
	if (bytes.empty())
		return Problem::Empty;
	if (bytes.size() < headerBytes || bytes.size() > maxBytes)
		return Problem::Size;
	if (std::to_integer<char>(bytes[0]) != 'T' || std::to_integer<char>(bytes[1]) != 'M' ||
	    std::to_integer<char>(bytes[2]) != 'B' || std::to_integer<char>(bytes[3]) != '1')
		return Problem::Magic;
	const auto version = detail::little(bytes, 4, 1);
	if (version != 1 && version != 2)
		return Problem::Version;
	const auto size = detail::entrySize(bytes);
	if (detail::little(bytes, 7, 1) != 0 || detail::little(bytes, 10, 2) != 0 ||
	    detail::little(bytes, 5, 1) > 1)
		return Problem::Reserved;
	Header header;
	header.version = static_cast<std::uint8_t>(version);
	header.wordOrder = static_cast<std::uint8_t>(detail::little(bytes, 5, 1));
	header.unitId = static_cast<std::uint8_t>(detail::little(bytes, 6, 1));
	header.tcpPort = static_cast<std::uint16_t>(detail::little(bytes, 8, 2));
	header.entryCount = static_cast<std::uint32_t>(detail::little(bytes, 12, 4));
	header.fingerprint = detail::little(bytes, 16, 8);
	header.mapHash = detail::little(bytes, 24, 8);
	// bytes.size() >= headerBytes here. The count is compared by division, so a
	// hostile entryCount cannot wrap the product on a 32-bit size_t; the exact
	// length is checked after it.
	const auto body = bytes.size() - headerBytes;
	if (header.entryCount > body / size || body != size * std::size_t(header.entryCount))
		return Problem::Size;
	std::uint64_t hash = fnvBasis;
	Entry before;
	for (std::uint32_t i = 0; i < header.entryCount; ++i) {
		const auto entry = entryAt(bytes, i);
		const auto table = static_cast<std::uint8_t>(entry.table);
		const bool width =
		    entry.bit() ? entry.registers == 1
		                : entry.registers == 1 || entry.registers == 2 || entry.registers == 4;
		if (table < 1 || table > 4 || !width || (entry.access != 1 && entry.access != 3) ||
		    entry.origin > 2 ||
		    !(entry.scale > 0 && entry.scale <= std::numeric_limits<double>::max()) ||
		    std::uint32_t{entry.address} + entry.span() > 0x10000u)
			return Problem::Entry;
		// A Field's entry holds its value; a call's a part of it, in registers.
		const auto category = static_cast<std::uint8_t>(entry.category);
		const auto part = static_cast<std::uint8_t>(entry.part);
		const auto at = headerBytes + size * std::size_t(i);
		if (category < 1 || category > 3 || part > 4 ||
		    (entry.category == Category::Field) != (entry.part == Part::Value) ||
		    (entry.part != Part::Value && entry.bit()))
			return Problem::Entry;
		if (size == entryBytes)
			for (std::size_t b = 26; b < entryBytes; ++b)
				if (bytes[at + b] != std::byte{0})
					return Problem::Reserved;
		if (i > 0 && (entry.table < before.table ||
		              (entry.table == before.table &&
		               std::uint32_t{before.address} + before.span() > entry.address)))
			return Problem::Order;
		for (std::size_t b = 0; b < size; ++b) {
			if (b == 15)
				continue;
			hash ^= std::to_integer<std::uint8_t>(bytes[at + b]);
			hash *= fnvPrime;
		}
		before = entry;
	}
	if (hash != header.mapHash)
		return Problem::Hash;
	out = header;
	return Problem::None;
}

// The reason in words, for a host's log or Problems.
constexpr std::string_view words(Problem problem) noexcept
{
	switch (problem) {
		case Problem::None:
			return "";
		case Problem::Empty:
			return "the device publishes no Modbus map";
		case Problem::Size:
			return "modbus.bin has a size no map has";
		case Problem::Magic:
			return "modbus.bin is not a TMB1 map";
		case Problem::Version:
			return "modbus.bin is a map version this host does not read";
		case Problem::Reserved:
			return "modbus.bin sets bits no map sets";
		case Problem::Entry:
			return "modbus.bin has an entry no map makes";
		case Problem::Order:
			return "modbus.bin has entries out of order or overlapping";
		case Problem::Hash:
			return "modbus.bin does not match its own hash";
	}
	return "";
}
} // namespace telemetry::protocol::modbus_map

#endif // TELEMETRY_PROTOCOL_MODBUS_MAP_WIRE_HPP
