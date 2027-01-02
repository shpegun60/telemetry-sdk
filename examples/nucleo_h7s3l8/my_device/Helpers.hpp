/*
 * @file Helpers.hpp
 * @brief What MyDevice.hpp uses: ADC inputs read in the background, a slow setter, and
 *        what a device has beside its list when its MyDevice.hpp does not say.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 *
 * There is nothing to edit here to add a Field, a setting or a Command.
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MY_DEVICE_HELPERS_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MY_DEVICE_HELPERS_HPP
#pragma once
#include "main.h"
#include <resource/Resource.hpp>
#include <telemetry/Telemetry.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>

// How long a setter that calls slowSetter() waits: Build.ps1 -SlowSetterMs.
#ifndef TELEMETRY_NUCLEO_SLOW_SETTER_MS
#define TELEMETRY_NUCLEO_SLOW_SETTER_MS 0
#endif

namespace my_device {
namespace ts = telemetry;

// A number the client may change: setting<100, 5000>("BlinkPeriod", blinkPeriodMs).
using ts::setting;

// What a MyDevice.hpp may say beside its list, under the same names: its own stands before these.
// ../showcase/MyDevice.hpp says the first two.
namespace unless_said {
// How many values a client may have sent to it by themselves. 0: it asks for every one.
inline constexpr std::size_t pushFields = 0;
// A Field larger than a frame of the line of which members or elements go out so: its bytes.
inline constexpr std::size_t partBytes = 0;
// Files of its own, after the ones that every device has.
inline constexpr std::array<resource::FileEntry, 0> files{};
// true: a Field too large for a frame of the line may stand in the list, and nobody reads it there.
inline constexpr bool partOfModel = false;
} // namespace unless_said

using namespace unless_said;

// Waits in a build made for pulling the cable during a write; otherwise does nothing.
inline void slowSetter() noexcept
{
	if constexpr (TELEMETRY_NUCLEO_SLOW_SETTER_MS != 0)
		HAL_Delay(TELEMETRY_NUCLEO_SLOW_SETTER_MS);
}

// One input of ADC1. Declaring it is enough: main.cpp sets every declared
// input up once and then converts them one after another, never waiting.
// volts() and celsius() give the last conversion, NaN before the first one.
//
// Public methods:
// - AdcInput(channel): An input inside the chip, such as ADC_CHANNEL_TEMPSENSOR.
// - AdcInput(port, pin, channel): A pin and the ADC1 channel it leads to.
// - volts(): The voltage at the input.
// - celsius(): The chip's temperature; only for ADC_CHANNEL_TEMPSENSOR.
// - readCalibration(): Called by main.cpp, once and before the caches are on.
// - beginAll()/pollAll(): Called by the example's own loop.
class AdcInput {
public:
	explicit AdcInput(std::uint32_t channel) noexcept : AdcInput(nullptr, 0, channel)
	{}

	AdcInput(GPIO_TypeDef* port, std::uint16_t pin, std::uint32_t channel) noexcept
	    : port_(port), channel_(channel), next_(first_), pin_(pin)
	{
		first_ = this;
	}

	AdcInput(const AdcInput&) = delete;
	AdcInput& operator=(const AdcInput&) = delete;

	[[nodiscard]] float volts() const noexcept
	{
		return counts_ * (supplyVolts / fullScale);
	}

	[[nodiscard]] float celsius() const noexcept
	{
		constexpr float lowTemperature = TEMPSENSOR_CAL1_TEMP;
		constexpr float highTemperature = TEMPSENSOR_CAL2_TEMP;
		return lowTemperature + (counts_ - lowCounts_) * (highTemperature - lowTemperature) /
		                            (highCounts_ - lowCounts_);
	}

	// ST measured this very chip at two temperatures and left both readings in it.
	static void readCalibration() noexcept
	{
		lowCounts_ = *TEMPSENSOR_CAL1_ADDR;
		highCounts_ = *TEMPSENSOR_CAL2_ADDR;
	}

	static void beginAll() noexcept
	{
		if (first_ == nullptr)
			return;
		for (const AdcInput* input = first_; input != nullptr; input = input->next_)
			input->makeAnalog();
		// 12 MHz from the board's 24 MHz crystal: 640.5 cycles sample for 53 us, enough
		// for the slow thermometer. The pins need far less.
		RCC_PeriphCLKInitTypeDef clock{};
		clock.PeriphClockSelection = RCC_PERIPHCLK_ADC | RCC_PERIPHCLK_CKPER;
		clock.CkperClockSelection = RCC_CLKPSOURCE_HSE;
		clock.AdcClockSelection = RCC_ADCCLKSOURCE_CLKP;
		if (HAL_RCCEx_PeriphCLKConfig(&clock) != HAL_OK)
			return;
		__HAL_RCC_ADC12_CLK_ENABLE();
		adc_.Instance = ADC1;
		adc_.Init.ClockPrescaler = ADC_CLOCK_ASYNC_DIV2;
		adc_.Init.Resolution = ADC_RESOLUTION_12B;
		adc_.Init.DataAlign = ADC_DATAALIGN_RIGHT;
		adc_.Init.ScanConvMode = ADC_SCAN_DISABLE;
		adc_.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
		adc_.Init.NbrOfConversion = 1;
		adc_.Init.ExternalTrigConv = ADC_SOFTWARE_START;
		adc_.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
		adc_.Init.SamplingMode = ADC_SAMPLING_MODE_NORMAL;
		adc_.Init.ConversionDataManagement = ADC_CONVERSIONDATA_DR;
		adc_.Init.Overrun = ADC_OVR_DATA_OVERWRITTEN;
		ready_ = HAL_ADC_Init(&adc_) == HAL_OK &&
		         HAL_ADCEx_Calibration_Start(&adc_, ADC_SINGLE_ENDED) == HAL_OK;
		current_ = first_;
	}

	static void pollAll() noexcept
	{
		if (!ready_ || (converting_ && LL_ADC_REG_IsConversionOngoing(ADC1) != 0))
			return;
		if (converting_) {
			current_->counts_ = static_cast<float>(HAL_ADC_GetValue(&adc_));
			current_ = current_->next_ != nullptr ? current_->next_ : first_;
		}
		ADC_ChannelConfTypeDef channel{};
		channel.Channel = current_->channel_;
		channel.Rank = ADC_REGULAR_RANK_1;
		channel.SamplingTime = ADC_SAMPLETIME_640CYCLES_5;
		channel.SingleDiff = ADC_SINGLE_ENDED;
		channel.OffsetNumber = ADC_OFFSET_NONE;
		channel.OffsetSign = ADC_OFFSET_SIGN_NEGATIVE;
		converting_ =
		    HAL_ADC_ConfigChannel(&adc_, &channel) == HAL_OK && HAL_ADC_Start(&adc_) == HAL_OK;
		if (!converting_)
			current_->counts_ = notRead; // tried again on the next pass
	}

private:
	// The board feeds the ADC's reference from its 3.3 V regulator (ST's ADC
	// examples for this board count with the same number), and 12 bits end at 4095.
	static constexpr float supplyVolts = 3.3f;
	static constexpr float fullScale = 4095.0f;
	static constexpr float notRead = std::numeric_limits<float>::quiet_NaN();
	static_assert(TEMPSENSOR_CAL_VREFANALOG == 3300, "The chip was measured at another voltage");

	void makeAnalog() const noexcept
	{
		if (port_ == nullptr)
			return;
		const auto index =
		    (reinterpret_cast<std::uintptr_t>(port_) - GPIOA_BASE) / (GPIOB_BASE - GPIOA_BASE);
		SET_BIT(RCC->AHB4ENR, RCC_AHB4ENR_GPIOAEN << index);
		(void)READ_BIT(RCC->AHB4ENR, RCC_AHB4ENR_GPIOAEN << index); // the clock needs a moment
		GPIO_InitTypeDef gpio{};
		gpio.Pin = pin_;
		gpio.Mode = GPIO_MODE_ANALOG;
		gpio.Pull = GPIO_NOPULL;
		HAL_GPIO_Init(port_, &gpio);
	}

	inline static float lowCounts_ = notRead;
	inline static float highCounts_ = notRead;
	inline static AdcInput* first_ = nullptr;
	inline static AdcInput* current_ = nullptr;
	inline static ADC_HandleTypeDef adc_{};
	inline static bool ready_ = false;
	inline static bool converting_ = false;

	GPIO_TypeDef* port_;
	std::uint32_t channel_;
	AdcInput* next_;
	float counts_ = notRead;
	std::uint16_t pin_;
};
} // namespace my_device
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MY_DEVICE_HELPERS_HPP
