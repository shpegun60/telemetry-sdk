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

inline Config config{};
inline float gain = 1.0f;
inline bool flag = false;
inline std::int16_t trim = 0;
} // namespace negative

#if CASE == 0
template<>
struct telemetry::reflection::TypeReflection<negative::Config> {
	static constexpr auto limits = telemetry::memberLimits(
	    telemetry::range("level", 0, 255), telemetry::unit("level", "%"),
	    telemetry::step("level", 5), telemetry::range("gains", -1, 2.5),
	    telemetry::unit("gains", "µV"), telemetry::step("gains", 0.5), telemetry::defaults());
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
#endif

#if CASE <= 9
inline constexpr ts::Model model{
    ts::group("negative", ts::field("Config", negative::config),
              ts::field("Gain", negative::gain).range(0, 10).unit("V").defaultValue(1.0f).step(0.5),
              ts::field("Trim", negative::trim).range(-100, 100).defaultValue(0))};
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
#else
#error "Unknown CASE"
#endif
