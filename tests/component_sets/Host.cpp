/*
 * @file Host.cpp
 * @brief A portable host from <telemetry/Host.hpp> alone: every part it names, made and linked.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Built by run.py as an installed-package consumer linking Telemetry::host:
 * the Encoded backend, the async DeviceClient and the DynamicClient over it,
 * a Subscriber and a watch by paths are made, and their first calls answer as
 * they must before a device is admitted. It prints "Host set: N checks, 0 failures".
 */
#include <telemetry/Host.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace cl = telemetry::client;
namespace en = telemetry::integration::encoded;
namespace dy = telemetry::integration::dynamic;
namespace rm = telemetry::integration::read_many;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Host set check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

std::uint32_t now = 0;
} // namespace

int main()
{
	std::array<std::byte, 1024> tx{}, rx{};
	const cl::Clock clock{nullptr, +[](void*) noexcept {
		                      return now;
	                      }};
	en::EncodedBackend backend{tx, rx, clock};
	dy::DynamicClient<4, 1024, 256> client{backend, clock};
	// Nothing is admitted yet: a path does not resolve, and says why.
	CHECK(client.endpoint("dev/Value").status == dy::PathStatus::NotAdmitted);
	CHECK(client.pending() == 0);

	en::Subscriber subscriber;
	CHECK(!subscriber.running());
	rm::WatchPaths paths;
	CHECK(paths
	          .resolve(telemetry::runtime::RuntimeSchema{},
	                   std::array<std::string_view, 1>{"dev/Value"})
	          .status == dy::PathStatus::NotAdmitted);
	std::printf("Host set: %u checks, 0 failures\n", checks);
	return 0;
}
