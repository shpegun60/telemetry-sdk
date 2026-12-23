/* A DeviceServer with the buffers a check names, on stdin and stdout: one line of
 * hexadecimal is one message the host sends, the answer is the reply, or "closed" when
 * the device closed the connection instead. MIT. */
#include "../device_files/LimitsDevice.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace dev = limits_device;
namespace tcp = telemetry::integration::tcp;

static int digit(char value) noexcept
{
	if (value >= '0' && value <= '9')
		return value - '0';
	if (value >= 'a' && value <= 'f')
		return value - 'a' + 10;
	return -1;
}

template<class Row>
static void readsOf(const char* name, const Row& row)
{
	std::printf(",\"%s\":[", name);
	for (std::size_t i = 0; i < row.size(); ++i)
		std::printf("%s%u", i ? "," : "", row[i].reads);
	std::putchar(']');
}

template<class Device>
static void state(const Device& device)
{
	std::printf("{\"requests\":%u,\"accepted\":%u,\"closed\":%s,\"largestRequest\":%zu,"
	            "\"largestReply\":%zu,\"steps\":[",
	            device.requests, device.accepted, device.closed() ? "true" : "false",
	            device.largestRequest, device.largestReply);
	for (std::size_t i = 0; i < dev::steps.count && i < dev::steps.number.size(); ++i)
		std::printf("%s%u", i ? "," : "", dev::steps.number[i]);
	std::putchar(']');
	readsOf("words", dev::words);
	readsOf("flags", dev::flags);
	readsOf("halves", dev::halves);
	std::printf(",\"whole\":%u}\n", dev::whole.reads);
}

template<class Device>
static bool exchange(Device& device, std::span<const std::byte> message)
{
	while (!message.empty()) {
		const auto fed = device.receive(message);
		message = message.subspan(fed.consumed);
		bool replied = false;
		for (auto out = device.outgoing(0, true); !out.empty(); out = device.outgoing(0, true)) {
			for (const auto byte : out)
				std::printf("%02x", std::to_integer<unsigned>(byte));
			device.sent();
			replied = true;
		}
		if (device.closed()) {
			std::puts("closed");
			return true;
		}
		// One message is one whole request.
		if (!replied || !message.empty())
			return false;
	}
	std::putchar('\n');
	return true;
}

template<std::size_t RxBytes, std::size_t TxBytes>
static int serve()
{
	const auto device = std::make_unique<dev::Device<RxBytes, TxBytes>>();
	if (device->server.fault() != tcp::DeviceServerFault::None)
		return 2;
	static std::array<char, 16449> line;
	static std::array<std::byte, 8192> input;
	while (std::fgets(line.data(), static_cast<int>(line.size()), stdin)) {
		auto size = std::strlen(line.data());
		while (size && (line[size - 1] == '\r' || line[size - 1] == '\n'))
			line[--size] = '\0';
		if (std::strcmp(line.data(), "state") == 0) {
			state(*device);
		} else if (std::strcmp(line.data(), "accept") == 0) {
			dev::restart();
			device->accept();
			device->largestRequest = device->largestReply = 0;
			std::puts("{}");
		} else {
			if (!size || size % 2)
				return 3;
			for (std::size_t i = 0; i < size / 2; ++i) {
				const auto high = digit(line[2 * i]), low = digit(line[2 * i + 1]);
				if (high < 0 || low < 0)
					return 3;
				input[i] = std::byte((high << 4) | low);
			}
			if (!exchange(*device, std::span<const std::byte>{input}.first(size / 2)))
				return 4;
		}
		std::fflush(stdout);
	}
	return std::ferror(stdin) ? 5 : 0;
}

int main(int argc, char** argv)
{
	if (argc != 2)
		return 2;
	if (std::strcmp(argv[1], "128/256") == 0)
		return serve<128, 256>();
	if (std::strcmp(argv[1], "512/2048") == 0)
		return serve<512, 2048>();
	return 2;
}
