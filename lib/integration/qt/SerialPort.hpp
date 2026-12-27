/*
 * @file SerialPort.hpp
 * @brief One serial port as SerialLink needs it, and why it did not open or stopped.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * Private to qt_serial_transport. A port is made, opened, used and destroyed on
 * the thread that SerialLink gives it, where a driver may take seconds.
 * computerSerialPort() is the computer's, over Qt SerialPort; a check gives the
 * link ports of its own (SerialSeam in SerialLink.hpp).
 */
#ifndef TELEMETRY_INTEGRATION_QT_SERIAL_PORT_HPP
#define TELEMETRY_INTEGRATION_QT_SERIAL_PORT_HPP
#pragma once

#include <QtCore/QIODevice>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <memory>

namespace telemetry::integration::qt {
// Why a port did not open, or stopped. SerialWords says each to a person.
enum class SerialFault {
	None,
	Absent,       // no such port on this computer
	Taken,        // another program has it
	NotPermitted, // this user may not open it (Linux); detail: the group that may
	BadRate,      // the port refuses this baud rate
	Slow,         // it did not open in time
	Failed,       // it did not open; detail: the system's reason
	Gone,         // it was open, and its device went away
	Stopped       // it was open, and failed; detail: the system's reason
};

struct SerialProblem {
	SerialFault fault = SerialFault::None;
	QString detail;
};

// 8 data bits, no parity, 1 stop bit, no flow control.
class SerialPort : public QObject {
	Q_OBJECT
public:
	~SerialPort() override;
	virtual SerialProblem open(const QString& name, qint32 baud) = 0;
	virtual void close() = 0;
	// What is read and written while it is open.
	virtual QIODevice& device() = 0;
	// Hands the driver what was written so far, without waiting for it.
	virtual void flush();
	// Which port and adapter this is, for a reconnect to know it again.
	virtual QString identity() const = 0;

Q_SIGNALS:
	// It was open and is not usable any more.
	void failed(telemetry::integration::qt::SerialProblem problem);
};

std::unique_ptr<SerialPort> computerSerialPort();
// The one spelling of a port on this system, whatever was typed: "com6" and
// "\\.\COM6" are COM6 on Windows, "ttyACM0" is /dev/ttyACM0 elsewhere.
QString serialPortPath(const QString& typed);
} // namespace telemetry::integration::qt
#endif
