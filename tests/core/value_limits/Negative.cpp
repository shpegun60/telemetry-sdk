/*
 * @file Negative.cpp
 * @brief Limits written wrong fail to build, one case per CASE, each with its own message.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * run.py builds CASE=0 (every accepted form) and each refused case.
 */

#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>

#include <array>
#include <cstdint>

namespace ts = telemetry;

namespace negative {
enum class Mode : std::uint8_t {
	Idle,
	Run
};

struct Config {
	std::uint8_t level = 5;
	bool enabled = true;
	Mode mode = Mode::Run;
	std::array<float, 2> gains{1.0f, 2.0f};
};

// A code that is no enumerator: "no fault" is 0, the dictionary starts at 1.
enum class Fault : std::uint8_t {
	OverVoltage = 1,
	OverCurrent = 2
};

struct Latch {
	Fault last = Fault::OverCurrent;
	std::uint8_t count = 1;
};

struct BadLatch {
	Fault last{};
};

struct BadArray {
	std::array<BadLatch, 2> items{};
};

struct BadOuter {
	std::uint8_t count = 1;
	BadArray inner{};
};

inline Config config{};
inline Latch latch{};
inline BadLatch badLatch{};
inline BadOuter badOuter{};
inline Fault fault = Fault::OverVoltage;
inline std::array<Fault, 2> faults{Fault::OverVoltage, Fault::OverCurrent};
inline std::int64_t big = 0;
inline std::uint64_t ubig = 0;
inline float gain = 1.0f;
inline bool flag = false;

inline void reset() noexcept
{}

inline std::int16_t trim = 0;
inline std::array<float, 3> gains{};
} // namespace negative

#if CASE == 0
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::range("level", 0, 255), telemetry::unit("level", "%"),
	                            telemetry::step("level", 5), telemetry::range("gains", -1, 2.5),
	                            telemetry::unit("gains", "µV"), telemetry::step("gains", 0.5),
	                            telemetry::decimals("gains", 9), telemetry::defaults());
};

template<>
struct telemetry::reflection::TypeReflection<negative::Latch> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::defaults());
};
#elif CASE == 1
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("levle", 0, 10));
};
#elif CASE == 2
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("enabled", 0, 1));
};
#elif CASE == 3
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::unit("mode", "x"));
};
#elif CASE == 4
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("level", 0, 300));
};
#elif CASE == 5
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("level", 10, 1));
};
#elif CASE == 6
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::unit("level", "123456789012345678901234567890123"));
};
#elif CASE == 7
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::unit("level", "a\tb"));
};
#elif CASE == 8
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::range("level", 10, 20), telemetry::defaults());
};
#elif CASE == 9
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::range("level", 0, 10), telemetry::range("level", 0, 20));
};
#elif CASE == 29
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::decimals("level", 1));
};
#elif CASE == 30
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::decimals("gains", 10));
};
#elif CASE == 31
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::decimals("gains", 1), telemetry::decimals("gains", 2));
};
#elif CASE == 32
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::decimals("gain", 1));
};
#elif CASE == 19
// An enum member left at a code that is no enumerator, under defaults().
template<>
struct telemetry::reflection::TypeReflection<negative::BadLatch> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::defaults());
};
#elif CASE == 20
// The same one inside an array of structs inside a struct.
template<>
struct telemetry::reflection::TypeReflection<negative::BadOuter> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::defaults());
};
#endif

#if CASE == 28
// A default given as `initial`, for a struct without initialisers, outside its range.
namespace negative {
struct Bare {
	std::uint8_t level;
};

inline Bare bare{};
} // namespace negative

template<>
struct telemetry::reflection::TypeReflection<negative::Bare> {
	static constexpr negative::Bare initial{21};
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::range("level", 0, 20), telemetry::defaults());
};

inline constexpr ts::Model model{ts::group("negative", ts::field("Bare", negative::bare))};
inline constexpr ts::descriptor::Descriptor descriptor{model};
static_assert(descriptor.valid());
#endif

#if CASE <= 9 || (CASE >= 29 && CASE <= 32)
inline constexpr ts::Model model{ts::group(
    "negative", ts::field("Config", negative::config),
    ts::field("Gain", negative::gain)
        .range(0, 10)
        .unit("V")
        .defaultValue(1.0f)
        .step(0.5)
        .decimals(9),
    ts::field("Gains", negative::gains).decimals(0),
    ts::field("Trim", negative::trim).range(-100, 100).defaultValue(0),
    ts::field("Latch", negative::latch),
    ts::field("Fault", negative::fault).defaultValue(negative::Fault::OverCurrent),
    ts::field("Faults", negative::faults)
        .defaultValue(std::array<negative::Fault, 2>{negative::Fault::OverCurrent,
                                                     negative::Fault::OverVoltage}),
    // The largest double below 2^63 and the lowest value of the type are values.
    ts::field("Big", negative::big).range(-9.223372036854775808e18, 9.223372036854774784e18),
    ts::field("UBig", negative::ubig).range(0, 1.844674407370955e19),
    ts::command<&negative::reset>("Reset").ask(),
    // 120 bytes, the most there is room for.
    ts::command<&negative::reset>("Clear").ask(
        "123456789 123456789 123456789 123456789 123456789 123456789 "
        "123456789 123456789 123456789 123456789 123456789 123456789 "))};
inline constexpr ts::descriptor::Descriptor descriptor{model};
static_assert(descriptor.valid());
#elif CASE == 19
inline constexpr ts::Model model{ts::group("negative", ts::field("Latch", negative::badLatch))};
inline constexpr ts::descriptor::Descriptor descriptor{model};
static_assert(descriptor.valid());
#elif CASE == 20
inline constexpr ts::Model model{ts::group("negative", ts::field("Outer", negative::badOuter))};
inline constexpr ts::descriptor::Descriptor descriptor{model};
static_assert(descriptor.valid());
#elif CASE == 10
// range() on a bool Field.
inline constexpr auto refused = ts::field("Flag", negative::flag).range(0, 1);
#elif CASE == 11
// unit() on a struct Field.
inline constexpr auto refused = ts::field("Config", negative::config).unit("x");
#elif CASE == 12
// defaultValue() on a struct Field: its type's defaults apply.
inline constexpr auto refused =
    ts::field("Config", negative::config).defaultValue(negative::Config{});
#elif CASE == 13
// A bound that is not a value of the Field's type.
inline constexpr auto refused = ts::field("Trim", negative::trim).range(0, 40000);
#elif CASE == 14
// A default outside the range.
inline constexpr auto refused = ts::field("Gain", negative::gain).range(0, 10).defaultValue(11);
#elif CASE == 15
// An empty unit.
inline constexpr auto refused = ts::field("Gain", negative::gain).unit("");
#elif CASE == 16
// Low above high.
inline constexpr auto refused = ts::field("Gain", negative::gain).range(10, 0);
#elif CASE == 17
// A step of zero (VL-2).
inline constexpr auto refused = ts::field("Gain", negative::gain).step(0);
#elif CASE == 18
// A step on a bool Field.
inline constexpr auto refused = ts::field("Flag", negative::flag).step(1);
#elif CASE == 21
// A Field default that is no enumerator of its enum.
inline constexpr auto refused =
    ts::field("Fault", negative::fault).defaultValue(static_cast<negative::Fault>(0));
#elif CASE == 22
// The same inside an array.
inline constexpr auto refused =
    ts::field("Faults", negative::faults)
        .defaultValue(std::array<negative::Fault, 2>{negative::Fault::OverVoltage,
                                                     static_cast<negative::Fault>(9)});
#elif CASE == 23
// 2^63 is not a value of std::int64_t (a cast of it is undefined).
inline constexpr auto refused = ts::field("Big", negative::big).range(0, 9.223372036854775808e18);
#elif CASE == 24
// 2^64 is not a value of std::uint64_t.
inline constexpr auto refused = ts::field("UBig", negative::ubig).range(0, 1.8446744073709552e19);
#elif CASE == 25
// A step of 2^63 on an int64 is not a value either.
inline constexpr auto refused = ts::field("Big", negative::big).step(9.223372036854775808e18);
#elif CASE == 26
// A range written after a default that is outside it.
inline constexpr auto refused = ts::field("Gain", negative::gain).defaultValue(11).range(0, 10);
#elif CASE == 27
// The same where only the last element of an array is outside.
inline constexpr auto refused = ts::field("Gains", negative::gains)
                                    .defaultValue(std::array<float, 3>{1.0f, 2.0f, 11.0f})
                                    .range(0, 10);
#elif CASE == 33
// Decimals of an integer.
inline constexpr auto refused = ts::field("Trim", negative::trim).decimals(1);
#elif CASE == 34
// More digits than nine.
inline constexpr auto refused = ts::field("Gain", negative::gain).decimals(10);
#elif CASE == 35
inline constexpr auto refused = ts::field("Gain", negative::gain).decimals(-1);
#elif CASE == 36
// A sentence of 121 bytes.
inline constexpr auto refused = ts::command<&negative::reset>("Reset").ask(
    "123456789 123456789 123456789 123456789 123456789 123456789 "
    "123456789 123456789 123456789 123456789 123456789 123456789 1");
#elif CASE == 37
// A line end in the sentence.
inline constexpr auto refused = ts::command<&negative::reset>("Reset").ask("One.\nTwo.");
#elif CASE == 38
// A byte that is no UTF-8.
inline constexpr auto refused = ts::command<&negative::reset>("Reset").ask("\xff");
#elif CASE == 39
// An array of Fields with decimals and without: a Field with them is of another type.
inline constexpr std::array refused{ts::field("Gain", negative::gain).unit("V").decimals(1),
                                    ts::field("Gain", negative::gain).unit("V")};
#elif CASE != 28
#error "Unknown CASE"
#endif
