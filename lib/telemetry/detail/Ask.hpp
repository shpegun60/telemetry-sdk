/*
 * @file Ask.hpp
 * @brief A Command or a Service that is asked about before it runs: the descriptor's Ask attribute.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * command(...).ask("All settings go back to the factory's.") keeps the attribute
 * as the descriptor carries it (WireV3 "Ask"): the tag, the length and the text,
 * which may be empty. It is a word to whoever shows the Command, and no lock:
 * nothing on the device reads it, and a call that comes is carried out.
 * May still change.
 */
#ifndef TELEMETRY_DETAIL_ASK_HPP
#define TELEMETRY_DETAIL_ASK_HPP
#pragma once

#include "../type/ValueLimits.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>

namespace telemetry::detail {

inline constexpr std::uint8_t askTag = 0x05;
inline constexpr std::size_t maxAskBytes = 120;

[[noreturn]] inline void askNotValid() noexcept // ask: UTF-8 without a control character
{
	std::abort();
}

// A Command or a Service without ask(): no byte.
struct NoAsk {
	static constexpr bool written = false;

	[[nodiscard]] constexpr std::span<const std::byte> area() const noexcept
	{
		return {};
	}
};

// The attribute area of its record: one attribute, whose value is the text.
template<std::size_t TextBytes>
struct Ask {
	static constexpr bool written = true;
	std::array<std::byte, limits_detail::attributeHeaderBytes + TextBytes> bytes{};

	constexpr explicit Ask(std::string_view text) noexcept
	{
		if (!limits_detail::plainText(text))
			askNotValid();
		bytes[0] = std::byte{askTag};
		bytes[1] = static_cast<std::byte>(TextBytes); // at most 120, of a u32
		for (std::size_t i = 0; i < TextBytes; ++i)
			bytes[limits_detail::attributeHeaderBytes + i] =
			    static_cast<std::byte>(static_cast<unsigned char>(text[i]));
	}

	[[nodiscard]] constexpr std::span<const std::byte> area() const noexcept
	{
		return bytes;
	}
};

// From a literal, whose last byte is the zero that closes it.
template<std::size_t Size>
[[nodiscard]] constexpr auto askOf(const char (&text)[Size]) noexcept
{
	static_assert(Size - 1 <= maxAskBytes, "ask() takes a sentence of at most 120 bytes");
	if constexpr (Size - 1 <= maxAskBytes)
		return Ask<Size - 1>{std::string_view{text, Size - 1}};
	else
		return NoAsk{};
}

} // namespace telemetry::detail

#endif
