/*
 * @file Arm.cpp
 * @brief The generated (Static) client by path, linked for a Cortex-M7.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A client on another microcontroller is what the generated client is for.
 * arm.py compiles this root with the ARM compiler, links it with no start
 * files and no heap, and holds the image to its rules: no allocation, no path
 * text, and the typed client's code and stack within their budgets. The board
 * provides the admitted client and its transport's backend; this root measures
 * the typed operations by path - a read, a write, a Command and a Service -
 * and their completions, not the backend's construction or a firmware image.
 * Nothing runs on a target here.
 */
#include <tree_api/ClientBindings.hpp>

#include <cstdint>

namespace {
volatile std::uint32_t observed = 0;
} // namespace

using Client = tree_api::client::DeviceClient<>;

extern "C" void client_handles_arm_entry(Client& client, std::uint32_t now) noexcept
{
	tree_api::client::Device<Client> device{client};
	(void)device.read<"adc/channel1/Gain">([](const auto& r) noexcept {
		if (r.succeeded())
			observed = observed + static_cast<std::uint32_t>(r.value() * 1000.0f);
	});
	(void)device.write<"adc/channel1/Gain">(1.5f);
	(void)device.call<"adc/Reset">([](const auto& r) noexcept {
		if (r.executed())
			observed = observed + 2u;
	});
	const tree_api::types::adc::Reference reference{2.0f};
	(void)device.call<"adc/Calibrate">(reference, [](const auto& r) noexcept {
		if (r.hasValue())
			observed = observed + 3u;
	});
	client.process(now);
}
