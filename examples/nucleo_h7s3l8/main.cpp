/* Bare-metal COBS/Resource/TEQ1 composition. SPDX-License-Identifier: MIT */
#define UART_ENGINE_IMPLEMENT
#include "uart/Uart.h"
#include "adapters/cobs/UartAdapter.h"
#include "cobs/Cobs.h"
#include "../../lib/integration/serial/Profile.hpp"
#include "ServerLoop.hpp"
#if TELEMETRY_NUCLEO_DAMAGE_ONE_IN
#include "BadLine.hpp"
#endif

struct Diagnostics {
	std::uint32_t magic, version, loops, rxPackets, replies, refused;
	std::uint32_t txFailures, uartRxOverrun, uartRxErrors, uartTxErrors, uartRestarts;
	std::uint32_t pushes; // since version 2
};

extern "C" {
volatile Diagnostics telemetry_h7s_diagnostics{0x54484e37, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
}

namespace {
using Link = cobs::Endpoint<wire::Pool<4, 1>, telemetry::integration::serial::FrameFormat>;
/* Ordinary .bss = AXI SRAM 0x24000000. Keep the complete Uart and COBS pool
   here: they contain the DMA buffers and must never be moved to DTCM. */
Uart<256, 8> serial;
Link link;
#if TELEMETRY_NUCLEO_DAMAGE_ONE_IN
nucleo_demo::DamagingAdapter<Uart<256, 8>, Link, TELEMETRY_NUCLEO_DAMAGE_ONE_IN> adapter{serial,
                                                                                         link};
#else
cobs::UartAdapter adapter{serial, link};
#endif
nucleo_demo::ServerLoop server{serial, link};
volatile bool txFailed = false;
} // namespace

int main()
{
	// The only place that reads the chip's own area. ST's HAL wants that area read
	// uncached, so this comes before board_init(), which switches the caches on.
	// First which board this is: the chip's number, 96 bits, another one in every
	// chip. For another chip change this line.
	const std::array<std::uint32_t, 3> chipNumber{HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2()};
	if (!nucleo_demo::identify(std::as_bytes(std::span(chipNumber))))
		Error_Handler();
	nucleo_demo::readCalibration(); // of the chip's thermometer, for my_device
	board_init();
	serial.setTxHandler([](bool ok) noexcept {
		if (!ok)
			txFailed = true;
	});
	if (!serial.init(&huart3) || !adapter.bind())
		Error_Handler();
	nucleo_demo::begin();
	bool pushing = false; // what is sent next is a push and no reply
	for (;;) {
		const auto now = HAL_GetTick();
		adapter.proceed(now); // RX handlers run here; CRC/COBS never runs in ISR.
		telemetry_h7s_diagnostics.loops = telemetry_h7s_diagnostics.loops + 1;
		if (txFailed) {
			txFailed = false;
			telemetry_h7s_diagnostics.txFailures = telemetry_h7s_diagnostics.txFailures + 1;
			// A failed TX is never replayed. Uart retains its lease until an
			// actual stop; endpoint.poll() then reclaims the encoded block.
		}
		nucleo_demo::poll(now);
		const auto action = server.step(now);
		if (action == nucleo_demo::Action::Capacity)
			Error_Handler();
		if (action == nucleo_demo::Action::Dispatched || action == nucleo_demo::Action::Refused)
			telemetry_h7s_diagnostics.rxPackets = telemetry_h7s_diagnostics.rxPackets + 1;
		if (action == nucleo_demo::Action::Sent && !pushing)
			telemetry_h7s_diagnostics.replies = telemetry_h7s_diagnostics.replies + 1;
		if constexpr (nucleo_demo::pushFields != 0) {
			if (action == nucleo_demo::Action::Sent && pushing)
				telemetry_h7s_diagnostics.pushes = telemetry_h7s_diagnostics.pushes + 1;
			if (action == nucleo_demo::Action::Pushed)
				pushing = true;
			else if (action != nucleo_demo::Action::Busy)
				pushing = false;
		}
		if (action == nucleo_demo::Action::Refused)
			telemetry_h7s_diagnostics.refused = telemetry_h7s_diagnostics.refused + 1;
		if (action == nucleo_demo::Action::TxFailed)
			telemetry_h7s_diagnostics.txFailures = telemetry_h7s_diagnostics.txFailures + 1;
		const auto stats = serial.stats();
		telemetry_h7s_diagnostics.uartRxOverrun = stats.rx_overrun;
		telemetry_h7s_diagnostics.uartRxErrors = stats.rx_errors;
		telemetry_h7s_diagnostics.uartTxErrors = stats.tx_errors;
		telemetry_h7s_diagnostics.uartRestarts = stats.restarts;
	}
}
