/*
 * @file Meter.hpp
 * @brief How often something happened and how many cycles of the processor it took.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MEASURE_METER_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MEASURE_METER_HPP
#pragma once
#include <algorithm>
#include <cstdint>

namespace measure {
// What a client reads of one meter; all but Times in cycles.
struct Cycles {
	std::uint32_t Times;
	std::uint32_t Least;
	std::uint32_t Mean;
	std::uint32_t Most;
};

// Public methods:
// - add(): One time more, and what it took.
// - cycles(): What came so far.
class Meter {
public:
	void add(std::uint32_t took) noexcept
	{
		++times_;
		least_ = std::min(least_, took);
		most_ = std::max(most_, took);
		sum_ += took;
	}

	[[nodiscard]] Cycles cycles() const noexcept
	{
		if (times_ == 0)
			return {};
		return {times_, least_, static_cast<std::uint32_t>(sum_ / times_), most_};
	}

private:
	std::uint32_t times_ = 0, least_ = UINT32_MAX, most_ = 0;
	std::uint64_t sum_ = 0;
};

// One set for whatever the line speaks, so that the two protocols stand side by side.
struct Meters {
	// Begun with Reset and ended with Hold, so that who reads them is not in them.
	bool counting = false;
	Meter take;       // a frame out of the bytes that came, its check sum too
	Meter answer;     // the request carried out and the reply made
	Meter push;       // the Fields read for a push, and its frame made
	Meter send;       // the frame made ready for the line, its check sum too, and the line started
	Meter turn;       // one turn of the loop, whatever it did
	Meter turnaround; // from the end of the last byte in to the first byte out
};

inline Meters meters;

inline void countAnew() noexcept
{
	meters = {};
	meters.counting = true;
}
} // namespace measure
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MEASURE_METER_HPP
