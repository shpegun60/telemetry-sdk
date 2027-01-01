// The device of these checks: something of every kind, and a count for each. MIT.
#ifndef TELEMETRY_TESTS_LOST_ANSWERS_DEVICE_HPP
#define TELEMETRY_TESTS_LOST_ANSWERS_DEVICE_HPP
#pragma once

#include "Line.hpp"
#include <integration/tcp/DeviceServer.hpp>
#include <telemetry/Telemetry.hpp>
#include <array>

namespace lost_answers {
namespace tcp = telemetry::integration::tcp;

// The places of its own files behind the telemetry's five.
inline constexpr resource::FileIndex logFile = 5, settingsFile = 6;
inline constexpr std::size_t logBytes = 64 * 1024, settingsBytes = 2000;

// Byte by byte another than its neighbours, so that a piece in a wrong place shows.
constexpr std::byte logByte(std::size_t at) noexcept
{
	auto value = std::uint32_t(at) * 2654435761u;
	value ^= value >> 15;
	return std::byte(value >> 8);
}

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
	Done done;
};

// A Model is one object for the whole program, and the count belongs to one device:
// whoever serves one says which it is, on the thread that serves it.
std::unique_ptr<Device> makeDevice();
void serving(Device* device) noexcept;
} // namespace lost_answers
#endif
