// The devices whose wire is counted: each a real tcp::DeviceServer over a Model of
// its own, as an application builds one, behind one face so that the lines need
// not know which it is. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_DEVICES_HPP
#define TELEMETRY_TESTS_WIRE_COST_DEVICES_HPP
#pragma once

#include <integration/tcp/DeviceServer.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>

namespace wire_cost {
namespace tcp = telemetry::integration::tcp;
using Input = std::span<const std::byte>;

// What a line calls. The names are those of DeviceServer, so a DeviceListener
// serves one of these as it does the server itself.
class Device {
public:
	virtual ~Device() = default;
	virtual void accept() = 0;
	virtual tcp::FeedResult receive(Input bytes) = 0;
	virtual tcp::FeedResult receiveFrame(Input frame) = 0;
	virtual Input outgoing(std::uint32_t nowMs, bool writable) = 0;
	virtual void sent() = 0;
	virtual void close() = 0;
	virtual bool closed() const = 0;
	virtual std::size_t descriptorBytes() const = 0;
};

// The buffers of the two kinds of device. The serial line's frames hold 2,048
// bytes, and the NUCLEO's example has buffers of that; the client's demo device
// has 8,192 over TCP. Each pushes as many Fields as its frame has room for.
inline constexpr std::size_t serialBytes = 2048, tcpBytes = 8192;

enum class Line {
	Serial,
	Tcp
};

// What the watched device holds, by name. The program finds all of it in the
// device's description, as any program does.
namespace watched {
inline constexpr std::size_t groups = 6, groupFields = 50, scalars = groups * groupFields;
inline constexpr std::size_t structs = 19, members = 16, elements = 1024, steps = 20;
inline constexpr std::size_t fileBytes = 64 * 1024;
inline constexpr const char* readFile = "/logs/record.bin";
inline constexpr const char* writeFile = "/config/record.bin";

// What the scalar at this place reads, so that a false value is seen.
constexpr float value(std::size_t at) noexcept
{
	return 1.0f + float(at) * 0.5f;
}
} // namespace watched

// 300 f32 Fields, 19 structs of 16 f32, one f32[1024], a value to write, twenty
// more for a Batch, a Command, a file to read and one to write.
std::unique_ptr<Device> makeWatched(Line line);
// 100 or 1,000 f32 Fields with units, an identity, and a Modbus map or none.
std::unique_ptr<Device> makeHundred(Line line, bool modbusMap);
std::unique_ptr<Device> makeThousand(Line line, bool modbusMap);

// "Value00", "Value01": names made by the compiler, for a Model borrows its names.
template<std::size_t Count>
struct Names {
	static_assert(Count <= 100);
	char text[Count][8]{};

	consteval Names(const char (&prefix)[6])
	{
		for (std::size_t i = 0; i < Count; ++i) {
			for (std::size_t c = 0; c < 5; ++c)
				text[i][c] = prefix[c];
			text[i][5] = char('0' + i / 10);
			text[i][6] = char('0' + i % 10);
		}
	}
};

// A DeviceServer behind Device's face, with the files it borrows: Kept makes the
// server of its files, and lives as long.
template<const auto& model, tcp::DeviceServerOptions options, class Kept>
class Serving final : public Device {
	using Server = tcp::DeviceServer<model, options>;
	Kept kept_;
	Server server_ = kept_.template serve<Server>();

public:
	void accept() override
	{
		server_.accept();
	}

	tcp::FeedResult receive(Input bytes) override
	{
		return server_.receive(bytes);
	}

	tcp::FeedResult receiveFrame(Input frame) override
	{
		return server_.receiveFrame(frame);
	}

	Input outgoing(std::uint32_t nowMs, bool writable) override
	{
		return server_.outgoing(nowMs, writable);
	}

	void sent() override
	{
		server_.sent();
	}

	void close() override
	{
		server_.close();
	}

	bool closed() const override
	{
		return server_.closed();
	}

	std::size_t descriptorBytes() const override
	{
		return Server::packedDescriptor.size();
	}
};
} // namespace wire_cost
#endif
