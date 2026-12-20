/*
 * @file Bytes.hpp
 * @brief The one set of little-endian, sign and overlap helpers the byte contracts share.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Dependency-free: only the standard library, so every wire component and the
 * MCU path can include it. The loads and stores assemble bytes one by one, so
 * unaligned storage and the host's byte order never matter.
 */
#ifndef TELEMETRY_WIRE_BYTES_HPP
#define TELEMETRY_WIRE_BYTES_HPP
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>

#if defined(_MSC_VER)
#define TELEMETRY_WIRE_FORCE_INLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#define TELEMETRY_WIRE_FORCE_INLINE inline __attribute__((always_inline))
#else
#define TELEMETRY_WIRE_FORCE_INLINE inline
#endif

namespace telemetry::wire_bytes {

// sizeof(T) bytes at offset as a little-endian T. The caller has checked the range.
template<class T>
[[nodiscard]] constexpr T loadLe(std::span<const std::byte> bytes, std::size_t offset) noexcept
{
	std::uint64_t value = 0;
	for (std::size_t i = 0; i < sizeof(T); ++i)
		value |= std::uint64_t{std::to_integer<std::uint8_t>(bytes[offset + i])} << (8 * i);
	return static_cast<T>(value);
}

// value as sizeof(T) little-endian bytes at offset. The caller has checked the range.
template<class T>
constexpr void storeLe(std::span<std::byte> bytes, std::size_t offset, T value) noexcept
{
	for (std::size_t i = 0; i < sizeof(T); ++i)
		bytes[offset + i] = std::byte((static_cast<std::uint64_t>(value) >> (8 * i)) & 0xffu);
}

// Up to eight little-endian bytes (a width known only at run time), zero-extended.
[[nodiscard]] constexpr std::uint64_t loadLeBits(std::span<const std::byte> bytes) noexcept
{
	std::uint64_t value = 0;
	for (std::size_t i = 0; i < bytes.size() && i < 8; ++i)
		value |= std::uint64_t{std::to_integer<std::uint8_t>(bytes[i])} << (8 * i);
	return value;
}

// The low bytes.size() (at most eight) bytes of bits, little-endian.
constexpr void storeLeBits(std::span<std::byte> bytes, std::uint64_t bits) noexcept
{
	for (std::size_t i = 0; i < bytes.size() && i < 8; ++i)
		bytes[i] = std::byte(static_cast<std::uint8_t>(bits >> (8 * i)));
}

// The low `bytes` (1..8) bytes of bits as a signed number.
[[nodiscard]] constexpr std::int64_t signExtend(std::uint64_t bits, std::uint32_t bytes) noexcept
{
	if (bytes >= 8)
		return static_cast<std::int64_t>(bits);
	const unsigned shift = 64u - 8u * bytes;
	return static_cast<std::int64_t>(bits << shift) >> shift;
}

// True when the two ranges share a byte. std::less gives a total pointer order
// even for unrelated objects; an empty range has no bytes and overlaps nothing.
// Always inline: it is six instructions, and a call in a size-optimized build
// costs the callers stack (the Exchange example's frame grew 16 bytes without).
[[nodiscard]] TELEMETRY_WIRE_FORCE_INLINE bool overlaps(std::span<const std::byte> a,
                                                        std::span<const std::byte> b) noexcept
{
	if (a.empty() || b.empty())
		return false;
	const std::less<const std::byte*> before{};
	return before(a.data(), b.data() + b.size()) && before(b.data(), a.data() + a.size());
}

} // namespace telemetry::wire_bytes
#endif // TELEMETRY_WIRE_BYTES_HPP
