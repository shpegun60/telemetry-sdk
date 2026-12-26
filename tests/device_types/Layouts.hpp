// Two descriptions with the same names whose values are laid out otherwise: lists of
// names that take another number of bytes, a struct with a member fewer, in arrays
// and in each other, each with a default. What is said of one must never be cut out
// of it by the sizes of the other. MIT.
#ifndef TELEMETRY_TESTS_DEVICE_TYPES_LAYOUTS_HPP
#define TELEMETRY_TESTS_DEVICE_TYPES_LAYOUTS_HPP
#pragma once
#include <telemetry/Telemetry.hpp>
#include <array>
#include <cstdint>

// So many members that the text of a value is cut before its end.
#define LAYOUTS_FILLING                                                                            \
	std::array<std::uint8_t, 4> one{}, two{}, three{}, four{}, five{}, six{}, seven{}, eight{},    \
	    nine{}, ten{};

namespace wide {
enum class Speed : std::uint16_t {
	Slow,
	Fast
};
enum class Turn : std::int8_t {
	Left = -1,
	None = 0,
	Right = 1
};

struct Part {
	LAYOUTS_FILLING
	std::uint8_t last = 0, spare = 0;
};

struct Plan {
	LAYOUTS_FILLING
	std::int32_t end = 1;
};
} // namespace wide

namespace narrow {
enum class Speed : std::uint8_t {
	Slow,
	Fast
};
enum class Turn : std::int16_t {
	Left = -1,
	None = 0,
	Right = 1
};

struct Part {
	LAYOUTS_FILLING
	std::uint8_t last = 0;
};

struct Plan {
	LAYOUTS_FILLING
	std::int32_t end = 2;
};
} // namespace narrow

// The rest is the same for both.
template<class Speed, class Plan>
struct Holder {
	Speed speed = Speed::Fast;
	Plan plan{};
};

template<class Speed>
using Grid = std::array<std::array<Speed, 12>, 10>;

template<class Speed>
constexpr Grid<Speed> gridWith(Speed last)
{
	Grid<Speed> grid{};
	grid[9][11] = last;
	return grid;
}

template<class Speed, class Turn, class Part, class Plan>
struct Values {
	std::array<Speed, 2> slow{}, fast{};
	Speed speed{};
	Turn turn{};
	std::array<Part, 2> parts{};
	Grid<Speed> grid{};
	Holder<Speed, Plan> holder{};
};

#define LAYOUTS_NAME(type, text)                                                                   \
	template<>                                                                                     \
	struct telemetry::reflection::TypeReflection<type> {                                           \
		static constexpr auto name = telemetry::reflection::typeName(text);                        \
	};
#define LAYOUTS_NAMES(place)                                                                       \
	LAYOUTS_NAME(place::Speed, "Speed")                                                            \
	LAYOUTS_NAME(place::Turn, "Turn")                                                              \
	LAYOUTS_NAME(place::Part, "Part")                                                              \
	LAYOUTS_NAME(place::Plan, "Plan")
LAYOUTS_NAMES(wide)
LAYOUTS_NAMES(narrow)

template<class Speed, class Plan>
struct telemetry::reflection::TypeReflection<Holder<Speed, Plan>> {
	static constexpr auto name = telemetry::reflection::typeName("Holder");
	static constexpr auto limits = telemetry::memberLimits(telemetry::defaults("speed", "plan"));
};

namespace layouts {
inline Values<wide::Speed, wide::Turn, wide::Part, wide::Plan> before{};
inline Values<narrow::Speed, narrow::Turn, narrow::Part, narrow::Plan> after{};

template<class Speed, class Turn, class Part, class Of>
constexpr auto group(Of& of, Speed last)
{
	return telemetry::group(
	    "ways",
	    telemetry::field("Slow", of.slow).defaultValue(std::array{Speed::Slow, Speed::Slow}),
	    telemetry::field("Fast", of.fast).defaultValue(std::array{Speed::Fast, Speed::Fast}),
	    telemetry::field("Speed", of.speed).defaultValue(Speed::Fast),
	    telemetry::field("Turn", of.turn).defaultValue(Turn::Left),
	    telemetry::field("Parts", of.parts).defaultValue(std::array<Part, 2>{}),
	    telemetry::field("Grid", of.grid).defaultValue(gridWith(last)),
	    telemetry::field("Holder", of.holder));
}

inline constexpr telemetry::Model was{
    group<wide::Speed, wide::Turn, wide::Part>(before, wide::Speed::Slow)};
inline constexpr telemetry::Model is{
    group<narrow::Speed, narrow::Turn, narrow::Part>(after, narrow::Speed::Fast)};
} // namespace layouts
#endif
