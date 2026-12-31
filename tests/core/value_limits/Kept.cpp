/*
 * @file Kept.cpp
 * @brief What a Field keeps of its options, and that its type does not tell which it has.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Only compiled: every check is one of the compiler's.
 */

#include <telemetry/Telemetry.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>

namespace ts = telemetry;

// A Field's type does not say which options it has: Fields with other options stand
// in one array, in one expression, and come back from one function.
namespace one_type {
inline float volts, amperes, speed;
inline std::array<float, 64> table{};

constexpr auto channel(float& value, bool wide) noexcept
{
	if (wide)
		return ts::field("Channel", value).unit("V").range(0, 1000);
	return ts::field("Channel", value).unit("V");
}

inline constexpr std::array fields{ts::field("Volts", volts).unit("V"),
                                   ts::field("Amperes", amperes).range(0, 16),
                                   ts::field("Speed", speed).unit("rpm").step(10)};
inline constexpr auto either =
    sizeof(int) == 4 ? ts::field("Volts", volts).unit("V") : ts::field("Volts", volts).step(1);
inline constexpr std::span<const std::byte> area = fields[0].limitArea();
static_assert(area.size() == 10 && channel(volts, true).limitArea().size() == 23 &&
              channel(volts, false).limitArea().size() == 10);
static_assert(std::is_same_v<decltype(ts::field("Table", table).unit("V")),
                             decltype(ts::field("Table", table).defaultValue(table))>);

// A Model keeps a Field's options in flash: the bytes of the description with room for
// every option, and their length.
static_assert(sizeof(ts::limits_detail::FieldLimits<bool>) == 5 + 1 + 1);
static_assert(sizeof(ts::limits_detail::FieldLimits<float>) == 4 * 5 + 4 * 4 + 4 + 32 + 1);
static_assert(sizeof(ts::limits_detail::FieldLimits<std::array<float, 64>>) ==
              4 * 5 + 3 * 4 + 256 + 4 + 32 + 2);

// In whatever order they are written, and one written again takes the place of the first.
template<class A, class B>
constexpr bool alike(const A& a, const B& b) noexcept
{
	return std::ranges::equal(a.limitArea(), b.limitArea());
}

inline constexpr auto whole =
    ts::field("Speed", speed).range(-1, 9).unit("rpm").defaultValue(3).step(0.5);
static_assert(alike(whole,
                    ts::field("Speed", speed).step(0.5).defaultValue(3).unit("rpm").range(-1, 9)));
static_assert(alike(whole, ts::field("Speed", speed)
                               .defaultValue(3)
                               .unit("Hz")
                               .step(2)
                               .range(0, 4)
                               .step(0.5)
                               .unit("rpm")
                               .range(-1, 9)));
} // namespace one_type
