/*
 * @file LimitsProbe.cpp
 * @brief What the declared limits cost a program: nothing until it uses one.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Without CODEGEN_USE_LIMITS the object must be the same, byte for byte, for
 * the SDK with limits and for the SDK of the same device without them.
 */
#include <device_api/Codec.hpp>

namespace adc = device_api::adc;
using Config = adc::types::Config;

extern "C" [[gnu::noinline]] unsigned codegen_limits_encode(const Config& value,
                                                            std::span<std::byte> bytes) noexcept
{
	return static_cast<unsigned>(device_api::codec::encode(adc::Config, value, bytes));
}

extern "C" [[gnu::noinline]] unsigned codegen_limits_decode(std::span<const std::byte> bytes,
                                                            Config& value) noexcept
{
	return static_cast<unsigned>(device_api::codec::decode(bytes, value));
}

#if CODEGEN_USE_LIMITS
extern "C" [[gnu::noinline]] bool codegen_limits_range(std::uint32_t value) noexcept
{
	return value >= Config::rateHz_::range.low && value <= Config::rateHz_::range.high;
}

extern "C" [[gnu::noinline]] const char* codegen_limits_unit() noexcept
{
	return Config::rateHz_::unit.data();
}
#endif
