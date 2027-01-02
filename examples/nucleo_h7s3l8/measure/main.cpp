/* The image `measure`: ../main.cpp with the processor's cycle counter beside it. MIT. */
#define UART_ENGINE_IMPLEMENT
#include "uart/Uart.h"
#include "cobs/Cobs.h"
#include "../../../lib/integration/serial/Profile.hpp"
#include "Loop.hpp"

namespace {
using Link = cobs::Endpoint<wire::Pool<4, 1>, telemetry::integration::serial::FrameFormat>;

struct Cycles {
	[[nodiscard]] std::uint32_t now() const noexcept
	{
		return DWT->CYCCNT;
	}

	[[nodiscard]] std::uint32_t hz() const noexcept
	{
		return SystemCoreClock;
	}
};

/* .bss = AXI SRAM, where the DMA reaches it: never DTCM. */
Uart<256, 8> serial;
Link link;
Cycles cycles;
measure::Loop loop{serial, link, cycles};
} // namespace

// The board's own handler has this name in this image (CMakeLists.txt): before it clears what
// the UART says, the moment is kept at which the line fell silent.
extern "C" void boardUsart3Handler(void);

extern "C" void USART3_IRQHandler(void)
{
	if ((USART3->ISR & USART_ISR_IDLE) != 0)
		loop.silent();
	boardUsart3Handler();
}

int main()
{
	const std::array<std::uint32_t, 3> chipNumber{HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2()};
	if (!nucleo_demo::identify(std::as_bytes(std::span(chipNumber))))
		Error_Handler();
	board_init();
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->LAR = 0xC5ACCE55; // the counter's lock on a Cortex-M7
	DWT->CYCCNT = 0;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	if (!serial.init(&huart3) ||
	    !link.bind(Link::Sender{tiny::bind<&Uart<256, 8>::send>(serial)},
	               Link::BusyQuery{tiny::bind<&Uart<256, 8>::tx_busy>(serial)}))
		Error_Handler();
	serial.setRxHandler([](std::span<const std::uint8_t> bytes) noexcept {
		loop.bytes(bytes);
	});
	serial.setRxGapHandler([]() noexcept {
		loop.gap();
	});
	nucleo_demo::begin();
	for (;;) {
		const auto now = HAL_GetTick();
		serial.proceed(now);
		link.poll(now);
		if (loop.pass(now) == nucleo_demo::Action::Capacity)
			Error_Handler();
	}
}
