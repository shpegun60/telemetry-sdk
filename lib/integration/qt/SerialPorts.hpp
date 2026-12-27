/*
 * @file SerialPorts.hpp
 * @brief The serial ports of this computer, looked for without holding the program up.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * May still change.
 *
 * Asking the system for its ports asks every driver, and one may take seconds or
 * never answer. So look() returns at once, and changed() says that there is
 * something new. Nothing looks by itself: a program asks when it shows the ports,
 * and again every two seconds, say, while it does.
 *
 *     SerialPorts ports;
 *     connect(&ports, &SerialPorts::changed, this, [&] { show(ports.ports()); });
 *     ports.look();
 */
#ifndef TELEMETRY_INTEGRATION_QT_SERIAL_PORTS_HPP
#define TELEMETRY_INTEGRATION_QT_SERIAL_PORTS_HPP
#pragma once

#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <memory>

namespace telemetry::integration::qt {
class SerialPorts final : public QObject {
	Q_OBJECT
public:
	struct Port {
		QString name;        // "COM6", "/dev/ttyACM0": what SerialTransport::setTarget() takes
		QString description; // "STMicroelectronics STLink Virtual COM Port", or empty
		bool usb = false;    // on a USB adapter or board, as a device usually is
		bool operator==(const Port&) const = default;
	};

	explicit SerialPorts(QObject* parent = nullptr);
	~SerialPorts() override;
	// Looks for the ports on a thread of its own. While a driver holds one look,
	// the next is let in after 5 seconds, then 10, 20 and so on; until then this
	// does nothing. An answer that comes late counts unless a later look has one.
	//
	// waitMs: how long the caller waits for the answer, at most; then ports() has
	// what is there now and changed() has come, if there was reason to. Not at all by
	// itself. For a caller that needs the list in its next line; a look takes some
	// 10 ms where no driver is slow.
	void look(int waitMs = 0);
	// The ports found last: those on USB first, then by name, COM9 before COM10.
	// None before the first changed().
	QList<Port> ports() const;
	// The one spelling of a port, whatever was typed: "com6", " COM6 " and
	// "\\.\COM6" are COM6 on Windows; "ttyACM0" is /dev/ttyACM0 elsewhere, its case
	// kept.
	static QString portName(const QString& typed);

Q_SIGNALS:
	// Other ports than before; after the first look in any case, with none too.
	void changed();

private:
	struct Impl;
	const std::unique_ptr<Impl> d;
};
} // namespace telemetry::integration::qt
#endif
