// The device of ../README.md#on-a-board for a NUCLEO-H7S3L8: what it says can be held
// against what came. Built by the example's Build.ps1 -MyDeviceDirectory. MIT.
#ifndef TELEMETRY_TESTS_LOST_ANSWERS_MY_DEVICE_HPP
#define TELEMETRY_TESTS_LOST_ANSWERS_MY_DEVICE_HPP
#pragma once
#include "Helpers.hpp"
#include "BadLine.hpp"
#include "Places.hpp"

namespace my_device {
// Sent by themselves, where the loop of the example can: all the places at the most.
inline constexpr std::size_t pushFields = lost_answers::places;

struct BadLineDevice {
	static std::uint32_t timesRead() noexcept
	{
		static std::uint32_t times = 0;
		if (const auto wait = lost_answers::takesMs(++times, TELEMETRY_NUCLEO_BAUD))
			HAL_Delay(wait);
		return lost_answers::said(0, times);
	}

	static std::uint32_t damagedBytes() noexcept
	{
		return nucleo_demo::damagedBytes;
	}

	template<unsigned N>
	static std::uint32_t place() noexcept
	{
		static std::uint32_t count = 0;
		return lost_answers::said(N, ++count);
	}
};

inline void begin() noexcept
{
	__HAL_RCC_GPIOD_CLK_ENABLE();
	GPIO_InitTypeDef lamp{};
	lamp.Pin = GPIO_PIN_10; // LD1 green
	lamp.Mode = GPIO_MODE_OUTPUT_PP;
	HAL_GPIO_Init(GPIOD, &lamp);
}

// It blinks fast, so that nobody takes the board for another.
inline void poll(std::uint32_t now) noexcept
{
	HAL_GPIO_WritePin(GPIOD, GPIO_PIN_10, now % 200 < 100 ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

inline constexpr ts::Model model{lost_answers::lineGroup<BadLineDevice>(),
                                 lost_answers::placesGroup<BadLineDevice>()};
} // namespace my_device
#endif
