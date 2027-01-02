/*
 * @file main.h
 * @brief The few HAL names MyDevice.hpp uses, on the host: a clock moved by hand, pins, one ADC.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 *
 * Only what the checks need. It refuses what the real chip would not do: a pin
 * set up before its port's clock, a lamp written before it is an output, an ADC
 * channel changed while a conversion runs.
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TESTS_FAKE_HAL_MAIN_H
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TESTS_FAKE_HAL_MAIN_H
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace fake {
[[noreturn]] inline void refuse(const char* what) noexcept
{
	std::fprintf(stderr, "Fake HAL: %s\n", what);
	std::abort();
}

inline std::uint32_t tick = 0;     // milliseconds; HAL_Delay moves it too
inline std::uint32_t waitedMs = 0; // by HAL_Delay alone
} // namespace fake

inline constexpr std::uint32_t SystemCoreClock = 600'000'000;

enum HAL_StatusTypeDef {
	HAL_OK,
	HAL_ERROR
};

inline std::uint32_t HAL_GetTick() noexcept
{
	return fake::tick;
}

inline void HAL_Delay(std::uint32_t milliseconds) noexcept
{
	fake::tick += milliseconds;
	fake::waitedMs += milliseconds;
}

// ---- Clocks ----
struct RCC_TypeDef {
	std::uint32_t AHB4ENR = 0;
};

inline RCC_TypeDef fakeRcc;
#define RCC (&fakeRcc)
#define RCC_AHB4ENR_GPIOAEN 1u
#define SET_BIT(place, bits) ((place) |= (bits))
#define READ_BIT(place, bits) ((place) & (bits))

struct RCC_PeriphCLKInitTypeDef {
	std::uint32_t PeriphClockSelection, CkperClockSelection, AdcClockSelection;
};

enum : std::uint32_t {
	RCC_PERIPHCLK_ADC = 1,
	RCC_PERIPHCLK_CKPER = 2,
	RCC_CLKPSOURCE_HSE = 1,
	RCC_ADCCLKSOURCE_CLKP = 1
};

// ---- Pins ----
struct alignas(0x400) GPIO_TypeDef {
	std::uint16_t outputs = 0, analog = 0, high = 0;
};

inline GPIO_TypeDef fakePorts[16];
#define GPIOA_BASE reinterpret_cast<std::uintptr_t>(&fakePorts[0])
#define GPIOB_BASE reinterpret_cast<std::uintptr_t>(&fakePorts[1])
#define GPIOB (&fakePorts[1])
#define GPIOC (&fakePorts[2])
#define GPIOD (&fakePorts[3])
#define __HAL_RCC_GPIOB_CLK_ENABLE() SET_BIT(RCC->AHB4ENR, 1u << 1)
#define __HAL_RCC_GPIOD_CLK_ENABLE() SET_BIT(RCC->AHB4ENR, 1u << 3)

enum : std::uint16_t {
	GPIO_PIN_0 = 1u << 0,
	GPIO_PIN_7 = 1u << 7,
	GPIO_PIN_10 = 1u << 10,
	GPIO_PIN_13 = 1u << 13
};

enum : std::uint32_t {
	GPIO_NOPULL = 0,
	GPIO_MODE_OUTPUT_PP = 1,
	GPIO_MODE_ANALOG = 3
};

enum GPIO_PinState {
	GPIO_PIN_RESET,
	GPIO_PIN_SET
};

struct GPIO_InitTypeDef {
	std::uint32_t Pin, Mode, Pull, Speed;
};

inline void HAL_GPIO_Init(GPIO_TypeDef* port, const GPIO_InitTypeDef* init) noexcept
{
	if (!((fakeRcc.AHB4ENR >> (port - fakePorts)) & 1u))
		fake::refuse("the pin's port has no clock");
	auto& pins = init->Mode == GPIO_MODE_ANALOG ? port->analog : port->outputs;
	pins = static_cast<std::uint16_t>(pins | init->Pin);
}

inline void HAL_GPIO_WritePin(GPIO_TypeDef* port, std::uint16_t pin, GPIO_PinState state) noexcept
{
	if ((port->outputs & pin) != pin)
		fake::refuse("the pin is not an output");
	port->high =
	    static_cast<std::uint16_t>(state == GPIO_PIN_SET ? port->high | pin : port->high & ~pin);
}

// ---- ADC1 ----
enum : std::uint32_t {
	ADC_CHANNEL_10 = 10,
	ADC_CHANNEL_TEMPSENSOR = 16,
	ADC_CLOCK_ASYNC_DIV2 = 0,
	ADC_RESOLUTION_12B,
	ADC_DATAALIGN_RIGHT,
	ADC_SCAN_DISABLE,
	ADC_EOC_SINGLE_CONV,
	ADC_SOFTWARE_START,
	ADC_EXTERNALTRIGCONVEDGE_NONE,
	ADC_SAMPLING_MODE_NORMAL,
	ADC_CONVERSIONDATA_DR,
	ADC_OVR_DATA_OVERWRITTEN,
	ADC_SINGLE_ENDED,
	ADC_REGULAR_RANK_1,
	ADC_SAMPLETIME_640CYCLES_5,
	ADC_OFFSET_NONE,
	ADC_OFFSET_SIGN_NEGATIVE
};

struct ADC_TypeDef {
	std::uint32_t input[20] = {}; // what each channel would read
	std::uint32_t channel = 0, data = 0;
	bool clock = false, calibrated = false, converting = false, failNextStart = false;

	void finish() noexcept
	{
		data = input[channel];
		converting = false;
	}
};

inline ADC_TypeDef fakeAdc;
#define ADC1 (&fakeAdc)
#define __HAL_RCC_ADC12_CLK_ENABLE() (fakeAdc.clock = true)

struct ADC_InitTypeDef {
	std::uint32_t ClockPrescaler, Resolution, DataAlign, ScanConvMode, EOCSelection;
	std::uint32_t NbrOfConversion, ExternalTrigConv, ExternalTrigConvEdge, SamplingMode;
	std::uint32_t ConversionDataManagement, Overrun;
};

struct ADC_HandleTypeDef {
	ADC_TypeDef* Instance;
	ADC_InitTypeDef Init;
};

struct ADC_ChannelConfTypeDef {
	std::uint32_t Channel, Rank, SamplingTime, SingleDiff, OffsetNumber, Offset, OffsetSign;
};

inline HAL_StatusTypeDef HAL_RCCEx_PeriphCLKConfig(const RCC_PeriphCLKInitTypeDef*) noexcept
{
	return HAL_OK;
}

inline HAL_StatusTypeDef HAL_ADC_Init(ADC_HandleTypeDef* adc) noexcept
{
	return adc->Instance->clock ? HAL_OK : HAL_ERROR;
}

inline HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(ADC_HandleTypeDef* adc, std::uint32_t) noexcept
{
	adc->Instance->calibrated = true;
	return HAL_OK;
}

inline std::uint32_t LL_ADC_REG_IsConversionOngoing(const ADC_TypeDef* adc) noexcept
{
	return adc->converting;
}

inline HAL_StatusTypeDef HAL_ADC_ConfigChannel(ADC_HandleTypeDef* adc,
                                               const ADC_ChannelConfTypeDef* channel) noexcept
{
	if (adc->Instance->converting)
		fake::refuse("the channel changed while the ADC converts");
	if (channel->Channel == ADC_CHANNEL_10 && !(GPIOC->analog & GPIO_PIN_0))
		fake::refuse("the ADC pin is not analog");
	adc->Instance->channel = channel->Channel;
	return HAL_OK;
}

inline HAL_StatusTypeDef HAL_ADC_Start(ADC_HandleTypeDef* adc) noexcept
{
	if (!adc->Instance->calibrated || adc->Instance->failNextStart) {
		adc->Instance->failNextStart = false;
		return HAL_ERROR;
	}
	adc->Instance->converting = true;
	return HAL_OK;
}

inline std::uint32_t HAL_ADC_GetValue(const ADC_HandleTypeDef* adc) noexcept
{
	return adc->Instance->data;
}

// The two readings ST leaves in every chip, at 30 and 130 degrees Celsius.
inline std::uint16_t fakeCalibration[2]{940, 1240};
#define TEMPSENSOR_CAL1_ADDR (&fakeCalibration[0])
#define TEMPSENSOR_CAL2_ADDR (&fakeCalibration[1])
#define TEMPSENSOR_CAL1_TEMP 30L
#define TEMPSENSOR_CAL2_TEMP 130L
#define TEMPSENSOR_CAL_VREFANALOG 3300UL
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TESTS_FAKE_HAL_MAIN_H
