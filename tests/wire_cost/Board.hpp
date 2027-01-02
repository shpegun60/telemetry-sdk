// A device at the far end of a line of this program's own, and the tap on that
// line: every byte each way, every exchange and every push is counted where the
// bytes are handed over. The device's clock stands still unless it is told to go
// on, so a push falls due when a scenario says so and never by chance. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_BOARD_HPP
#define TELEMETRY_TESTS_WIRE_COST_BOARD_HPP
#pragma once

#include "Devices.hpp"
#include <integration/qt/SessionTransport.hpp>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <vector>

namespace wire_cost {
// What went over the line, framing included.
struct Count {
	std::uint64_t toDevice = 0, fromDevice = 0;
	unsigned exchanges = 0, pushes = 0;

	std::uint64_t bytes() const noexcept
	{
		return toDevice + fromDevice;
	}

	friend Count operator-(const Count& now, const Count& before) noexcept
	{
		return {now.toDevice - before.toDevice, now.fromDevice - before.fromDevice,
		        now.exchanges - before.exchanges, now.pushes - before.pushes};
	}
};

// One request and its reply, by what it asked.
struct Exchange {
	enum class Kind {
		List,
		Stat,
		Read,
		Write,
		Save,
		Values // of the Encoded protocol: a read, a write, a Command, ReadMany, Batch
	};
	Kind kind = Kind::Values;
	std::uint32_t file = 0; // by its place in the device's list
	std::uint64_t toDevice = 0, fromDevice = 0;
	// By the clock of a line that takes its time: when the reply was there.
	double answeredMs = 0;
};

// Bytes on a bad line: each is replaced by another one with this likelihood. The
// same seed damages the same bytes of the same traffic.
class Damage {
public:
	Damage(double likelihood, std::uint64_t seed) noexcept;
	// How many of these bytes were damaged.
	unsigned apply(std::span<std::byte> bytes) noexcept;

private:
	std::mt19937_64 random_;
	std::uint64_t limit_;
};

class Board {
public:
	virtual ~Board() = default;
	Board(const Board&) = delete;
	Board& operator=(const Board&) = delete;
	// A way to this device, for one connection.
	virtual std::unique_ptr<telemetry::integration::qt::SessionTransport> transport() = 0;
	// The device's clock goes on, and what falls due is pushed. On a line that takes its time
	// the computer's goes on with it: for so long it asks nothing.
	virtual void pass(std::uint32_t milliseconds) = 0;
	// From here on the clock goes on by itself, as it would with these bytes on a UART
	// of this rate: each way by itself, for it sends and receives at once, and this
	// long for each exchange before the device has the request.
	virtual void passWithTheLine(double baud, double exchangeMs) = 0;
	// By that clock: when the computer had the last reply.
	virtual double lineMs() const = 0;
	virtual Count count() const = 0;
	// Since the last time this was asked.
	virtual std::vector<Exchange> exchanges() = 0;
	virtual std::size_t descriptorBytes() const = 0;

protected:
	Board() = default;
};

std::unique_ptr<Board> makeTcpBoard(std::unique_ptr<Device> device);

class SerialBoard : public Board {
public:
	// From here on each way has damage of its own; none ends it.
	virtual void setDamage(std::optional<Damage> toDevice, std::optional<Damage> fromDevice) = 0;
	// Bytes damaged so far.
	virtual unsigned damagedToDevice() const = 0;
	virtual unsigned damagedFromDevice() const = 0;
	// One byte of the next reply, and no other.
	virtual void damageNextReply() = 0;
};

std::unique_ptr<SerialBoard> makeSerialBoard(std::unique_ptr<Device> device);
} // namespace wire_cost
#endif
