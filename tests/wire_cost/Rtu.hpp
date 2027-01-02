// A Modbus RTU master, as small as a comparison needs: it reads input registers and
// takes each pair of them for an f32, the high word first. And how a good master asks for
// values that do not lie in a row. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_RTU_HPP
#define TELEMETRY_TESTS_WIRE_COST_RTU_HPP
#pragma once

#include <integration/qt/SerialPort.hpp>
#include <QtCore/QByteArray>
#include <QtCore/QElapsedTimer>
#include <QtCore/QString>
#include <cstdint>
#include <memory>
#include <vector>

namespace wire_cost {
// One request: so many registers from this one on, and the values wanted of them.
struct RtuRequest {
	std::uint16_t first = 0, registers = 0;
	std::vector<std::size_t> places; // among the registers asked for
};

// The fewest milliseconds for values at these registers, which grow: a value goes into the request
// before it as long as 125 registers hold both and the registers between them cost less time than
// another request with its frame and its two silences.
std::vector<RtuRequest> rtuRequests(const std::vector<std::uint16_t>& registers, int baud);
// One for each value, as who reads them one by one asks.
std::vector<RtuRequest> rtuSingles(const std::vector<std::uint16_t>& registers);
// The most milliseconds that a round of them takes: the bytes, two silences for each request, and
// 5 ms of the board and the computer, which take some 0.3.
double rtuRoundMs(const std::vector<RtuRequest>& requests, int baud);

// Public methods:
// - open(): The port, as the SDK's own transport opens it; false and problem() else.
// - read(): These registers, in one request; false when no whole and right answer came.
// - value(): The two registers from this one on, of the last answer.
class RtuMaster {
public:
	static constexpr std::uint16_t mostRegisters = 125;

	bool open(const QString& port, int baud);
	bool read(const RtuRequest& request);
	std::uint32_t value(std::uint16_t at) const noexcept;

	const QString& problem() const noexcept
	{
		return problem_;
	}

private:
	std::unique_ptr<telemetry::integration::qt::SerialPort> port_;
	QElapsedTimer silent_; // since the last byte of the last answer
	std::int64_t silenceNs_ = 0;
	QByteArray answer_;
	std::uint16_t first_ = 0; // the register that the last answer begins with
	QString problem_;
};
} // namespace wire_cost
#endif
