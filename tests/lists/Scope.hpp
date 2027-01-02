// What the device of Session.cpp is told from outside, and what its values say. MIT.
#ifndef TELEMETRY_TESTS_LISTS_SCOPE_HPP
#define TELEMETRY_TESTS_LISTS_SCOPE_HPP
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace scope {
inline constexpr std::uint32_t manyItems = 300, waveItems = 1024;

// Every element says its place, and by its count of which reading it is.
constexpr std::uint32_t said(std::uint32_t place, std::uint32_t reading) noexcept
{
	return (reading & 0xfffff) << 12 | place;
}

constexpr std::uint32_t placeOf(std::uint32_t value) noexcept
{
	return value & 0xfff;
}

constexpr std::uint32_t readingOf(std::uint32_t value) noexcept
{
	return value >> 12;
}

enum class Mode : std::uint8_t {
	Idle,
	Running
};

struct Frame {
	std::uint32_t Number; // of the reading
	float Volt;           // a half more than it
	std::array<std::uint16_t, 8> Raw;
};

struct Told {
	std::atomic<float> speed{1.5f};
	std::atomic<Mode> mode{Mode::Idle};
	std::atomic<bool> sensor{true};
	// Forgets its lists, once.
	std::atomic<bool> forget{false};
	// So many of the next pushes are another's: one byte of their values is changed before the
	// frame and its CRC are made.
	std::atomic<unsigned> forge{0};
};

inline Told told;
} // namespace scope
#endif
