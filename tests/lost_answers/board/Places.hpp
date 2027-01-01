// The Fields that the hour's program reads, on the board and on the line in memory.
// Each value says whose it is, so that one under another Field's name shows. MIT.
#ifndef TELEMETRY_TESTS_LOST_ANSWERS_PLACES_HPP
#define TELEMETRY_TESTS_LOST_ANSWERS_PLACES_HPP
#pragma once

#include <telemetry/Telemetry.hpp>
#include <cstdint>

namespace lost_answers {
// places/P01 to P32. line/TimesRead is place 0: the number that it says is its count.
inline constexpr unsigned places = 32;

// The place of a Field and how often it was read, this time included.
constexpr std::uint32_t said(unsigned place, std::uint32_t count) noexcept
{
	return std::uint32_t{place} << 24 | (count & 0xffffff);
}

constexpr unsigned placeOf(std::uint32_t value) noexcept
{
	return value >> 24;
}

constexpr std::uint32_t countOf(std::uint32_t value) noexcept
{
	return value & 0xffffff;
}

// How long the getter of line/TimesRead takes over this reading: at every fiftieth
// longer than it takes to doubt an answer at that rate, and now and then two seconds.
constexpr std::uint32_t takesMs(std::uint32_t count, std::uint32_t baud) noexcept
{
	if (count % 500 == 0)
		return 2000;
	return count % 50 == 0 ? 300 + 11'520'000 / baud : 0;
}

// Of a Device with timesRead(), damagedBytes() - what its line damaged, both ways, since
// it started - and place<N>().
template<class Device>
constexpr auto lineGroup() noexcept
{
	return telemetry::group("line", telemetry::field<&Device::timesRead>("TimesRead"),
	                        telemetry::field<&Device::damagedBytes>("DamagedBytes"));
}

template<class Device>
constexpr auto placesGroup() noexcept
{
	using telemetry::field;
	// clang-format off
	return telemetry::group("places",
		field<&Device::template place<1>>("P01"), field<&Device::template place<2>>("P02"),
		field<&Device::template place<3>>("P03"), field<&Device::template place<4>>("P04"),
		field<&Device::template place<5>>("P05"), field<&Device::template place<6>>("P06"),
		field<&Device::template place<7>>("P07"), field<&Device::template place<8>>("P08"),
		field<&Device::template place<9>>("P09"), field<&Device::template place<10>>("P10"),
		field<&Device::template place<11>>("P11"), field<&Device::template place<12>>("P12"),
		field<&Device::template place<13>>("P13"), field<&Device::template place<14>>("P14"),
		field<&Device::template place<15>>("P15"), field<&Device::template place<16>>("P16"),
		field<&Device::template place<17>>("P17"), field<&Device::template place<18>>("P18"),
		field<&Device::template place<19>>("P19"), field<&Device::template place<20>>("P20"),
		field<&Device::template place<21>>("P21"), field<&Device::template place<22>>("P22"),
		field<&Device::template place<23>>("P23"), field<&Device::template place<24>>("P24"),
		field<&Device::template place<25>>("P25"), field<&Device::template place<26>>("P26"),
		field<&Device::template place<27>>("P27"), field<&Device::template place<28>>("P28"),
		field<&Device::template place<29>>("P29"), field<&Device::template place<30>>("P30"),
		field<&Device::template place<31>>("P31"), field<&Device::template place<32>>("P32"));
	// clang-format on
}
} // namespace lost_answers
#endif
