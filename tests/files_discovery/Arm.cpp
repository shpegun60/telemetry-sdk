/*
 * @file Arm.cpp
 * @brief The portable discovery as a client on a Cortex-M7 runs it: no Qt, no heap, no exceptions.
 * SPDX-License-Identifier: MIT
 *
 * Compiled for the target and read with nm: the object may reference no
 * allocation. The link is the application's; one exchange sends a request
 * and returns the length of its reply.
 */
#include <integration/files/Discovery.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

extern "C" std::size_t telemetry_link_exchange(const std::byte* request, std::size_t size,
                                               std::byte* reply, std::size_t capacity);

namespace {
std::array<std::byte, 4096> descriptor{};
std::array<std::byte, 600> reply{};
telemetry::integration::files::DescriptorDiscovery discovery;
} // namespace

// 0 once admitted; else the refusal's value, or -1 when a request does not fit.
extern "C" int telemetry_discover(std::uint32_t session)
{
	discovery.useBuffer(descriptor);
	discovery.resetSerial(session);
	while (!discovery.complete()) {
		std::array<std::byte, 32> request{};
		const auto built = discovery.request(request);
		if (built.status != resource::protocol::client::BuildStatus::Ok)
			return -1;
		const auto received =
		    telemetry_link_exchange(request.data(), built.written, reply.data(), reply.size());
		if (!discovery.accept(std::span<const std::byte>{reply}.first(
		        received < reply.size() ? received : reply.size())))
			return static_cast<int>(discovery.refusal());
	}
	return 0;
}

extern "C" const std::byte* telemetry_descriptor(std::size_t* size)
{
	*size = discovery.descriptor().size();
	return discovery.descriptor().data();
}
