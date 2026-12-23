/*
 * MyDevice.hpp - YOUR FIELDS GO HERE. This is the only file you edit.
 * A value to read, a setting or a Command is two lines: one with your values,
 * one in the list at the end. The places are marked with >>>.
 * Pins are set up in begin(), work that repeats is done in poll().
 * Then double-click FlashMyDevice.bat. README.md shows a line of every kind.
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MY_DEVICE_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MY_DEVICE_HPP
#pragma once
#include "Helpers.hpp"

namespace my_device {

// ---- Your values and functions ----

// A value to read: the chip's own thermometer, through the ADC.
// Whatever the client reads only hands over the last value and returns at once.
// Never wait there (HAL_Delay, HAL_ADC_PollForConversion): the same loop serves
// the serial port, so while one Field waits, the client gets no answer at all.
// Start slow work in poll() and collect it on a later pass, as AdcInput does.
inline AdcInput chip{ADC_CHANNEL_TEMPSENSOR};

// A setting: how fast the green lamp blinks.
inline std::uint32_t blinkPeriodMs = 500;

// Runs after a new period was taken. The counter says how many times that really
// happened; slowSetter() waits only in a build made with -SlowSetterMs.
inline std::uint32_t blinkPeriodWrites = 0;

inline void blinkPeriodWritten(const std::uint32_t&) noexcept
{
	++blinkPeriodWrites;
	slowSetter();
}

// A Command: the yellow lamp on, and off the next time.
inline bool yellowLamp = false;
inline std::uint32_t toggleLampRuns = 0;

inline void toggleLamp() noexcept
{
	yellowLamp = !yellowLamp;
	++toggleLampRuns;
}

// >>> Your values and functions go above this line.

// Runs once, at the start.
inline void begin() noexcept
{
	__HAL_RCC_GPIOD_CLK_ENABLE();
	GPIO_InitTypeDef lamps{};
	lamps.Pin = GPIO_PIN_10 | GPIO_PIN_13; // LD1 green, LD2 yellow
	lamps.Mode = GPIO_MODE_OUTPUT_PP;
	HAL_GPIO_Init(GPIOD, &lamps);
	// >>> Your pins go above this line.
}

// Runs again and again, as often as the loop turns. now counts milliseconds.
inline void poll(std::uint32_t now) noexcept
{
	const bool greenLamp = now % blinkPeriodMs < blinkPeriodMs / 2;
	HAL_GPIO_WritePin(GPIOD, GPIO_PIN_10, greenLamp ? GPIO_PIN_SET : GPIO_PIN_RESET);
	HAL_GPIO_WritePin(GPIOD, GPIO_PIN_13, yellowLamp ? GPIO_PIN_SET : GPIO_PIN_RESET);
	// >>> Your repeating work goes above this line.
}

// ---- The list the client shows ----

// clang-format off
inline constexpr ts::Model model{ts::group("board",
	ts::field<&AdcInput::celsius>("ChipTemperature", chip).unit("°C"),
	setting<100, 5000>("BlinkPeriod", blinkPeriodMs).unit("ms").defaultValue(500).onWrite(&blinkPeriodWritten),
	ts::command<&toggleLamp>("ToggleLamp"),
	// >>> Your lines go above this one, each with a comma at its end.
	ts::field("BlinkPeriodWrites", std::cref(blinkPeriodWrites)),
	ts::field("ToggleLampRuns", std::cref(toggleLampRuns)))};
// clang-format on
} // namespace my_device
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MY_DEVICE_HPP
