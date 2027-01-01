// Writing the table. MIT.
#include "Table.hpp"

#include <cmath>
#include <cstdio>

namespace wire_cost {
void Table::part(const std::string& text)
{
	// One empty line between any two of them.
	if (!text_.empty())
		text_ += "\n";
	text_ += text + "\n";
}

void Table::title(const std::string& text)
{
	part("# " + text);
}

void Table::heading(const std::string& text)
{
	part("## " + text);
}

void Table::words(const std::string& text)
{
	part(text);
}

void Table::columns(std::initializer_list<std::string> names, std::size_t left)
{
	text_ += "\n";
	row(names);
	text_ += "|";
	for (std::size_t i = 0; i < names.size(); ++i)
		text_ += i < left ? " --- |" : " ---: |";
	text_ += "\n";
}

void Table::row(std::initializer_list<std::string> cells)
{
	text_ += "|";
	for (const auto& cell : cells)
		text_ += " " + cell + " |";
	text_ += "\n";
}

std::string number(std::uint64_t value)
{
	auto text = std::to_string(value);
	for (std::size_t at = text.size(); at > 3;)
		text.insert(at -= 3, " ");
	return text;
}

std::string percent(double part, double whole)
{
	char text[32];
	std::snprintf(text, sizeof text, "%.0f %%", whole > 0 ? 100 * part / whole : 0);
	return text;
}

double lineMs(const Count& count) noexcept
{
	return double(count.bytes()) * 10000 / tableBaud + exchangeMs * count.exchanges;
}

std::string seconds(double milliseconds)
{
	char text[32];
	std::snprintf(text, sizeof text, "%.1f", milliseconds / 1000);
	return text;
}

std::string milliseconds(double value)
{
	return number(std::uint64_t(std::llround(value)));
}
} // namespace wire_cost
