// The table as it stands in table.md: Markdown, each number with the same
// spelling every time, for the check compares it line by line. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_TABLE_HPP
#define TELEMETRY_TESTS_WIRE_COST_TABLE_HPP
#pragma once

#include "Board.hpp"
#include <cstdint>
#include <initializer_list>
#include <string>

namespace wire_cost {
class Table {
public:
	void title(const std::string& text);
	void heading(const std::string& text);
	void words(const std::string& text);
	// The names of the columns; those after the first `left` hold numbers.
	void columns(std::initializer_list<std::string> names, std::size_t left);
	void row(std::initializer_list<std::string> cells);

	const std::string& text() const noexcept
	{
		return text_;
	}

private:
	void part(const std::string& text);
	std::string text_;
};

// 12 345: as doc/ReadCost.md writes them.
std::string number(std::uint64_t value);
std::string percent(double part, double whole);
// What requests and their replies take in turn on a line of 115,200 baud, in
// milliseconds: ten bits for every byte, and beside them for each exchange what was
// measured on a board (doc/ReadCost.md).
double lineMs(const Count& count) noexcept;
std::string milliseconds(double value);
inline constexpr double tableBaud = 115200, exchangeMs = 1.5;

// A subscription to 50 values on the serial line, counted once: one push, the write
// that renews it, and after which share of its lease that came, by this computer's clock.
struct Lease {
	Count push, renewal;
	double share = 0;
	// Between two renewals, with the lease a program has that asks for none.
	double everyMs() const noexcept;
};

const Lease& lease();
std::string seconds(double milliseconds);

// Each adds its part to the table.
void addWatching(Table& table, Line line);
void addRequests(Table& table);
void addFiles(Table& table);
void addOpening(Table& table);
void addDamage(Table& table);
} // namespace wire_cost
#endif
