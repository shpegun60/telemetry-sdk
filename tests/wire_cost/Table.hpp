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
// What this takes on a line of 115,200 baud, in milliseconds: ten bits for every byte
// and the 10 ms that doc/ReadCost.md measured beside them for each exchange.
double lineMs(const Count& count) noexcept;
std::string milliseconds(double value);
inline constexpr double tableBaud = 115200, exchangeMs = 10;

// Each adds its part to the table.
void addWatching(Table& table, Line line);
void addRequests(Table& table);
void addFiles(Table& table);
void addOpening(Table& table);
void addDamage(Table& table);
} // namespace wire_cost
#endif
