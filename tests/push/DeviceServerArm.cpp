// The DeviceServer on a Cortex-M7, as firmware builds it: one static object
// made at start, and the steps a network task calls. run.py --arm-cxx compiles
// it without exceptions or RTTI and refuses any reference to the heap. MIT.
#include <integration/tcp/DeviceServer.hpp>
#include <telemetry/Telemetry.hpp>
#include <cstddef>
#include <cstdint>

namespace {
std::uint32_t counter = 1;
float temperature = 20.5f;
std::uint16_t mode = 2;
constexpr telemetry::Model model{telemetry::group("plant", telemetry::field("Counter", counter),
                                                  telemetry::field("Temperature", temperature),
                                                  telemetry::field("Mode", mode))};

telemetry::integration::tcp::DeviceServer<model, {.pushFields = 32}> server;
} // namespace

extern "C" {
void deviceAccept()
{
	server.accept();
}

std::size_t deviceReceive(const std::byte* bytes, std::size_t size)
{
	return server.receive({bytes, size}).consumed;
}

std::size_t deviceOutgoing(std::uint32_t nowMs, bool writable, const std::byte** bytes)
{
	const auto out = server.outgoing(nowMs, writable);
	*bytes = out.data();
	return out.size();
}

void deviceSent()
{
	server.sent();
}

unsigned deviceFault()
{
	return static_cast<unsigned>(server.fault());
}
}
