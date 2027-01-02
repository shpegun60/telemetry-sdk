/*
 * @file Format.hpp
 * @brief Canonical structural descriptor v3.1 wire constants.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Keep the producer and client on one descriptor and values layout. These
 * numbers describe canonical bytes, independently of C++ object layout;
 * version changes must be coordinated with descriptor readers. Descriptor
 * v3.1 is the only descriptor version: a type name on Enum and Struct records,
 * a skippable attribute area after any record's payload, and the GroupTree
 * mode, where one shared tree of group records replaces the three family
 * catalogs, are its optional parts. A v3.0 descriptor (minor 0) is refused.
 */
#ifndef TELEMETRY_DESCRIPTOR_FORMAT_HPP
#define TELEMETRY_DESCRIPTOR_FORMAT_HPP
#pragma once

#include <cstdint>

namespace telemetry::descriptor {

inline constexpr std::uint16_t binaryMajor = 3;
// The one descriptor minor, with or without type names, attributes and the
// tree; a decoder refuses minor 0 (descriptor v3.0) and any other. Values
// (TVL3) has its own minor, 0, and pairs with its descriptor by fingerprint,
// not by version.
inline constexpr std::uint16_t descriptorMinor = 1;
inline constexpr std::uint16_t descriptorHeaderBytes = 64;
inline constexpr std::uint8_t recordVersion = 1;
inline constexpr std::uint32_t recordHeaderBytes = 8;
inline constexpr std::uint64_t fingerprintBasis = 0xcbf29ce484222325ULL;
inline constexpr std::uint64_t fingerprintPrime = 0x100000001b3ULL;

enum class RecordKind : std::uint8_t {
	Type = 1,
	Catalog,
	Field,
	Command,
	Service
};
enum class Category : std::uint8_t {
	Field = 1,
	Command,
	Service
};
enum class Capability : std::uint8_t {
	Readable = 1,
	Writable = 2
};

// The first byte after typeKind in the Type prefix. Named means a string
// follows the 12-byte prefix; Enum and Struct only.
enum class TypeFlag : std::uint8_t {
	Named = 1
};

// The u16 flags of every record header. Attributes means at least one
// {u8 tag, u32 length, value} follows the payload and runs exactly to the end
// of payloadBytes. Tags ascend strictly, so each appears at
// most once per record and its value describes the whole record. Never on
// Void/Scalar. In a Struct record a member tag's value is a presence bitmap
// of ceil(memberCount / 8) bytes (bit i = member i), then one item per set
// bit in member order.
enum class RecordFlag : std::uint16_t {
	Attributes = 1
};

inline constexpr std::uint32_t attributeHeaderBytes = 5;

// The u16 flags of the descriptor header. GroupTree means the Catalogs
// section holds one group record per group of a shared tree, in pre-order,
// and the three catalog counts of the header all equal that count.
enum class HeaderFlag : std::uint16_t {
	GroupTree = 1
};

// The category byte of a group record (flat family catalogs keep 1..3):
//   u8 category 0, u8 reserved 0, u16 depth, u32 fieldCount, u32 commandCount,
//   u32 serviceCount, string name
// The first depth is 0 and each is at most the previous one plus 1; a group's
// first entry in each family is the sum of the earlier groups' counts.
inline constexpr std::uint8_t groupCategory = 0;

// Attribute tag ranges. A host skips an advisory tag it does not know
// (validating order and bounds, skipping the value by its length), refuses a
// reserved tag, and refuses the descriptor for an unknown critical tag.
inline constexpr std::uint8_t sdkAdvisoryTagFirst = 0x01;
inline constexpr std::uint8_t sdkAdvisoryTagLast = 0x3f;
inline constexpr std::uint8_t applicationTagFirst = 0x40;
inline constexpr std::uint8_t applicationTagLast = 0x7f;
inline constexpr std::uint8_t criticalTagFirst = 0x81;
inline constexpr std::uint8_t criticalTagLast = 0xbf;
inline constexpr std::uint8_t rangeTag = 0x01;
inline constexpr std::uint8_t unitTag = 0x02;
inline constexpr std::uint8_t defaultTag = 0x03;
inline constexpr std::uint8_t stepTag = 0x04;
inline constexpr std::uint8_t askTag = 0x05; // of a Command or a Service. May still change.
inline constexpr std::uint8_t decimalsTag =
    0x06; // of a value, as the four before. May still change.

enum class AttributeTagClass : std::uint8_t {
	Reserved,
	Advisory,
	Application,
	Critical
};

// 0x00, 0x80 and 0xC0..0xFF are reserved.
[[nodiscard]] constexpr AttributeTagClass attributeTagClass(std::uint8_t tag) noexcept
{
	if (tag >= sdkAdvisoryTagFirst && tag <= sdkAdvisoryTagLast)
		return AttributeTagClass::Advisory;
	if (tag >= applicationTagFirst && tag <= applicationTagLast)
		return AttributeTagClass::Application;
	if (tag >= criticalTagFirst && tag <= criticalTagLast)
		return AttributeTagClass::Critical;
	return AttributeTagClass::Reserved;
}

} // namespace telemetry::descriptor
#endif
