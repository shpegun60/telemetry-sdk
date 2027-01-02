// Times of one thing, and which of them so many of a hundred stay under. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_MEASURED_HPP
#define TELEMETRY_TESTS_WIRE_COST_MEASURED_HPP
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace wire_cost {
class Measured {
public:
	void add(double value)
	{
		values_.push_back(value);
	}

	std::size_t count() const noexcept
	{
		return values_.size();
	}

	// The smallest value that this many of a hundred stay under.
	double of(int percent) const
	{
		if (values_.empty())
			return 0;
		auto sorted = values_;
		std::sort(sorted.begin(), sorted.end());
		const auto at = std::size_t(std::ceil(double(sorted.size()) * percent / 100)) - 1;
		return sorted[std::min(at, sorted.size() - 1)];
	}

private:
	std::vector<double> values_;
};
} // namespace wire_cost
#endif
