// A Modbus RTU master, as small as a comparison needs: it reads input registers and
// takes each pair of them for an f32, the high word first. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_RTU_HPP
#define TELEMETRY_TESTS_WIRE_COST_RTU_HPP
#pragma once

#include <integration/qt/SerialPort.hpp>
#include <QtCore/QElapsedTimer>
#include <QtCore/QString>
#include <cstdint>
#include <functional>
#include <memory>

namespace wire_cost {
// Public methods:
// - open(): The port, as the SDK's own transport opens it; false and problem() else.
// - read(): So many values from this register on, in one request; false when no whole and right answer came.
class RtuMaster {
public:
	// The most values that one request brings: 125 registers, and a value has two.
	static constexpr std::uint16_t mostValues = 62;

	bool open(const QString& port, int baud);
	bool read(std::uint16_t firstRegister, std::uint16_t values,
	          const std::function<void(std::uint16_t at, std::uint32_t raw)>& each);

	const QString& problem() const noexcept
	{
		return problem_;
	}

private:
	std::unique_ptr<telemetry::integration::qt::SerialPort> port_;
	QElapsedTimer silent_; // since the last byte of the last answer
	std::int64_t silenceNs_ = 0;
	QString problem_;
};
} // namespace wire_cost
#endif
