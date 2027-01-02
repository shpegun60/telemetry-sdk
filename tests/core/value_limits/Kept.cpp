/*
 * @file Kept.cpp
 * @brief What a Field and a Command keep of their options, that a Field's type tells of none but
 *        decimals(), and the defaults of a struct without initialisers.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Only compiled: every check is one of the compiler's.
 */

#include <telemetry/Telemetry.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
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

// Only decimals() makes a Field another type, with the six bytes of room for it. A Field
// without it keeps what it kept before there were any.
inline constexpr auto shown = ts::field("Volts", volts).unit("V").decimals(1);
using Shown = std::remove_const_t<decltype(shown)>;
static_assert(!std::is_same_v<decltype(ts::field("Volts", volts).unit("V")), Shown>);
static_assert(std::is_same_v<decltype(ts::field("Speed", speed).decimals(0)), Shown> &&
              std::is_same_v<decltype(ts::field("Volts", volts).decimals(1).unit("V")), Shown>);
static_assert(sizeof(ts::limits_detail::FieldLimits<float, ts::limits_detail::WithDecimals>) ==
              sizeof(ts::limits_detail::FieldLimits<float>) + 6);

// A Command that asks keeps the attribute of it: five bytes and the sentence. One that does
// not ask keeps nothing.
constexpr void reset() noexcept
{}

inline constexpr auto silent = ts::command<&reset>("Reset");

struct Named {
	const char* name;
	std::array<std::byte, 1 + 10> bytes;
};

static_assert(sizeof(silent) == 2 * sizeof(const char*) &&
              sizeof(silent.ask("Sure?")) == sizeof(Named));
static_assert(silent.askArea().empty() && silent.ask().askArea().size() == 5 &&
              silent.ask("Sure?").askArea().size() == 10);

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
static_assert(alike(whole.decimals(2), ts::field("Speed", speed)
                                           .decimals(7)
                                           .step(0.5)
                                           .decimals(2)
                                           .defaultValue(3)
                                           .range(-1, 9)
                                           .unit("rpm")) &&
              whole.decimals(2).limitArea().size() == whole.limitArea().size() + 6);
} // namespace one_type

// A struct that has no initialisers says its defaults beside its limits, and the
// description is that of one that has them. Of a struct in a struct the outer one
// says them: what the inner one's type has is not read for it.
namespace bare {
struct Inner {
	std::int16_t low, high;
};

struct Bare {
	float gain;
	std::array<Inner, 2> bounds;
	bool on;
};

struct Initialised {
	float gain = 2.5f;
	std::array<Inner, 2> bounds{{{-1, 1}, {-2, 2}}};
	bool on = true;
};

struct Level {
	std::uint8_t level;
};

struct Silent {
	Level inner;
};

struct Saying {
	Level inner;
};
} // namespace bare

template<>
struct telemetry::reflection::TypeReflection<bare::Bare> {
	static constexpr bare::Bare initial{2.5f, {{{-1, 1}, {-2, 2}}}, true};
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::range("gain", 0, 10), telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<bare::Initialised> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::range("gain", 0, 10), telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<bare::Level> {
	static constexpr bare::Level initial{7};
	static constexpr auto limits = telemetry::memberLimits(telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<bare::Silent> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<bare::Saying> {
	static constexpr bare::Saying initial{{9}};
	static constexpr auto limits = telemetry::memberLimits(telemetry::defaults());
};

static_assert(ts::limits_detail::StructAttributes<bare::Level>::bytes.back() == std::byte{7});
static_assert(ts::limits_detail::StructAttributes<bare::Silent>::bytes.back() == std::byte{0});
static_assert(ts::limits_detail::StructAttributes<bare::Saying>::bytes.back() == std::byte{9});
static_assert(ts::limits_detail::StructAttributes<bare::Bare>::bytes.size() ==
              5 + 1 + 8 + 5 + 1 + 13);
static_assert(ts::limits_detail::StructAttributes<bare::Bare>::bytes ==
              ts::limits_detail::StructAttributes<bare::Initialised>::bytes);
