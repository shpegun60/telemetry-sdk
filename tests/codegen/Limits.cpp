/*
 * @file Limits.cpp
 * @brief The declared limits in generated C++, used the way a program would write it.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Built against the SDK of limits.device() as device_api and of the same
 * device without limits as plain_api: a DTO, its size and its wire bytes are
 * the same with and without. CODEGEN_UNDECLARED picks a constant the device
 * does not declare; that build must fail. Given a file of "<f32 bits> <text>"
 * lines, the program holds the generator's number text against the standard
 * library's own shortest form.
 */
#include <device_api/Codec.hpp>
#include <plain_api/Codec.hpp>

#include <array>
#include <bit>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <type_traits>

namespace adc = device_api::adc;
namespace dac = device_api::dac;
using Config = adc::types::Config;
using PlainConfig = plain_api::adc::types::Config;

template<class T>
concept HasRange = requires { T::range; };
template<class T>
concept HasUnit = requires { T::unit; };
template<class T>
concept HasStep = requires { T::step; };
template<class T>
concept HasDefault = requires { T::defaultValue; };
template<class T>
concept HasDecimals = requires { T::decimals; };

// A Field's own, typed as its value.
using Gain = adc::channel1::Gain_;
static_assert(Gain::range.low == 0.0f && Gain::range.high == 10.0f);
static_assert(Gain::unit == "V/V" && Gain::step == 0.25f && Gain::defaultValue == 1.0f);
static_assert(std::is_same_v<decltype(Gain::defaultValue), const float> &&
              std::is_same_v<decltype(Gain::step), const float> &&
              std::is_same_v<decltype(Gain::range.high), float>);
static_assert(Gain::decimals == 2 && std::is_same_v<decltype(Gain::decimals), const int>);
static_assert(adc::channel1::Level_::range.high == 200);
static_assert(adc::channel1::Mode_::defaultValue == decltype(adc::channel1::Mode)::Value::Run);
static_assert(std::is_same_v<decltype(adc::channel1::Enabled_::defaultValue), const bool> &&
              !adc::channel1::Enabled_::defaultValue);
static_assert(dac::Total_::range.low == (1ULL << 53) + 1 && dac::Total_::range.high == UINT64_MAX);
static_assert(dac::Ratio_::defaultValue == 0.3 && dac::Ratio_::step == 1e-7);
static_assert(dac::Taps_::defaultValue == std::array<std::int16_t, 4>{1, 2, 3, 4});
static_assert(dac::Bias_::unit == "\"\\\xce\xa9*/" && dac::Bias_::range.low == -0.1f);

// A member's, beside the member.
static_assert(Config::rateHz_::range.low == 100 && Config::rateHz_::range.high == 10000 &&
              Config::rateHz_::unit == "Hz" && Config::rateHz_::step == 100);
static_assert(std::is_same_v<decltype(Config::rateHz_::defaultValue), const std::uint32_t>);
static_assert(Config::counter_::defaultValue == (1ULL << 53) + 1);
static_assert(Config::offset_::range.low == INT64_MIN);
static_assert(Config::gains_::defaultValue == std::array<float, 3>{1, 2, 3} &&
              std::is_same_v<decltype(Config::gains_::range.low), float>);
static_assert(Config::gains_::decimals == 1 && Config::setpoint_::decimals == 3);
// The struct's own default and its member's are two declarations; both are there.
static_assert(Config::window_::defaultValue.size == 256 &&
              device_api::types::adc::Window::size_::defaultValue == 512);
// Two structs of one shape keep their own; a request and a reply are structs like any other.
static_assert(adc::types::Trim::value_::unit == "V" && dac::types::Trim::value_::unit == "mV");
static_assert(adc::types::MeasureRequest::delayMs_::range.high == 5000 &&
              adc::types::MeasureResponse::voltage_::unit == "V");

// What a person is asked before a Command: the sentence, or an empty one. The program asks.
static_assert(adc::Measure_::ask == "Ten seconds without readings." &&
              device_api::status::Clear_::ask.empty());
static_assert(adc::Start_::ask == "One \"reading\" \\ 2 s: */ 5 \xc2\xb5V? Yes.");

// Nothing stands in for what the device does not declare.
using Temperature = adc::channel1::Temperature_;
static_assert(HasUnit<Temperature> && !HasRange<Temperature> && !HasStep<Temperature> &&
              !HasDefault<Temperature> && !HasDecimals<Temperature>);
static_assert(HasDefault<Config::mode_> && !HasUnit<Config::mode_> && !HasRange<Config::mode_>);
static_assert(HasRange<dac::Taps_> && !HasUnit<dac::Taps_> && !HasStep<dac::Taps_>);

#if CODEGEN_UNDECLARED == 1
constexpr auto undeclared = device_api::status::Uptime_::unit; // a Field that declares nothing
#elif CODEGEN_UNDECLARED == 2
constexpr auto undeclared = Config::spare_::unit; // a member that declares nothing
#elif CODEGEN_UNDECLARED == 3
constexpr auto undeclared = adc::channel1::Temperature_::range; // a unit alone
#elif CODEGEN_UNDECLARED == 4
constexpr auto undeclared = adc::channel1::Level_::unit; // a range alone
#elif CODEGEN_UNDECLARED == 5
constexpr auto undeclared = adc::Reset_::ask; // a Command that does not ask
#endif

// The value types are the ones they were.
static_assert(std::is_aggregate_v<Config> && std::is_trivially_copyable_v<Config> &&
              sizeof(Config) == sizeof(PlainConfig) && alignof(Config) == alignof(PlainConfig) &&
              device_api::codec::wireSize<Config> == plain_api::codec::wireSize<PlainConfig>);
static_assert(
    std::is_same_v<decltype(adc::Config), const device_api::endpoint::Field<Config>> &&
    std::is_same_v<decltype(adc::channel1::Gain), const device_api::endpoint::Field<float>>);

static int checks = 0;
static int failures = 0;

static void check(bool condition, const char* what, const char* detail = "")
{
	++checks;
	if (!condition) {
		++failures;
		std::printf("FAIL %s %s\n", what, detail);
	}
}

template<class T>
static T example()
{
	T value{1000, {}, true, {1, 2, 3}, 0.5, 7, -9, {}, 0.25f};
	value.window.size = 256;
	return value;
}

// A program's own use: the nearest value the device offers. The setter still decides.
static float clampGain(float value)
{
	return value < Gain::range.low    ? Gain::range.low
	       : value > Gain::range.high ? Gain::range.high
	                                  : value;
}

// The significant digits of a decimal, without zeros on either end.
static std::string digits(std::string_view text)
{
	std::string result;
	for (const char c : text.substr(0, text.find('e')))
		if (c >= '0' && c <= '9' && !(result.empty() && c == '0'))
			result += c;
	while (!result.empty() && result.back() == '0')
		result.pop_back();
	return result;
}

static void numbers(const char* path)
{
	std::ifstream in{path};
	std::uint32_t bits = 0;
	std::string text;
	int count = 0;
	while (in >> std::hex >> bits >> text) {
		const auto value = std::bit_cast<float>(bits);
		float read = 0;
		const auto end = std::from_chars(text.data(), text.data() + text.size(), read);
		check(end.ec == std::errc{} && end.ptr == text.data() + text.size() &&
		          std::bit_cast<std::uint32_t>(read) == bits,
		      "an f32's text reads back to the same bits:", text.c_str());
		char shortest[32];
		const auto written = std::to_chars(shortest, shortest + sizeof shortest, value,
		                                   std::chars_format::scientific);
		// A whole number is written out in full; anything else is as short as it can be.
		const bool whole = text.find_first_of(".e") == std::string::npos;
		check(whole || digits(text) == digits({shortest, written.ptr}),
		      "an f32's text is the shortest:", text.c_str());
		++count;
	}
	check(count >= 4000, "the numbers file was read");
}

int main(int argc, char** argv)
{
	const auto value = example<Config>();
	const auto plain = example<PlainConfig>();
	std::array<std::byte, device_api::codec::wireSize<Config>> bytes{}, plainBytes{};
	check(device_api::codec::encode(adc::Config, value, bytes) == device_api::codec::Status::Ok &&
	          plain_api::codec::encode(plain_api::adc::Config, plain, plainBytes) ==
	              plain_api::codec::Status::Ok &&
	          bytes == plainBytes,
	      "a DTO with declared limits encodes to the same bytes");
	Config decoded{};
	check(device_api::codec::decode(std::span<const std::byte>{bytes}, decoded) ==
	              device_api::codec::Status::Ok &&
	          decoded.counter == value.counter && decoded.window.size == 256,
	      "and decodes");
	// A bound is advice: the codec takes a value outside it.
	Config outside = value;
	outside.rateHz = Config::rateHz_::range.high + 1;
	check(device_api::codec::encode(outside, bytes) == device_api::codec::Status::Ok,
	      "nothing generated refuses a value outside its range");
	check(clampGain(11.0f) == 10.0f && clampGain(-1.0f) == 0.0f && clampGain(2.0f) == 2.0f,
	      "a program clamps to the declared range");
	const float* address = &Gain::defaultValue;
	check(*address == 1.0f, "a constant has an address when a program takes it");
	if (argc > 1)
		numbers(argv[1]);
	std::printf("generated limits checks=%d failures=%d\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
