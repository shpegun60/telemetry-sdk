/*
 * @file SerialPort.hpp
 * @brief One serial port as SerialLink needs it, and why it did not open or stopped.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * Private to qt_serial_transport. A port is made, opened, used and destroyed on
 * the thread that SerialLink gives it, where a driver may take seconds. The
 * ports of the computer are a SerialComputer: this one's over Qt SerialPort, or
 * those that a check puts in their place.
 */
#ifndef TELEMETRY_INTEGRATION_QT_SERIAL_PORT_HPP
#define TELEMETRY_INTEGRATION_QT_SERIAL_PORT_HPP
#pragma once

#include <integration/qt/SerialPorts.hpp>
#include <QtCore/QIODevice>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <functional>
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

// The serial ports of a computer.
struct SerialComputer {
	// Those present, in any order. Called on a thread of its own, more than one at a
	// time when a driver holds the first.
	std::function<QList<SerialPorts::Port>()> list;
	// A closed port. Called on the thread that it is for.
	std::function<std::unique_ptr<SerialPort>()> make;

	// This computer.
	static SerialComputer own();
	// The one in use: this computer, unless a check has put another in its place.
	static SerialComputer current();
	// From here on, for every transport and every list of the program. What it
	// leaves empty is this computer's, so {} puts this computer back.
	static void replace(SerialComputer other);
};

// SerialPorts::portName(), by the rule of this system or of the other kind.
#ifdef Q_OS_WIN
inline constexpr bool onWindows = true;
#else
inline constexpr bool onWindows = false;
#endif
QString serialPortName(const QString& typed, bool windows = onWindows);
// What tells one port from another: its name, and behind a link the device itself.
QString serialPortPath(const QString& typed);
} // namespace telemetry::integration::qt
#endif
