/*
 * @file SessionTransport.hpp
 * @brief What a ConnectionSession needs of its transport, whatever the medium.
 * @author Ruslan Kovtun (shpegun60)
 * SPDX-License-Identifier: MIT
 *
 * A transport is given where it connects before the session takes it, and
 * opens when the session says so, under the session it asks the device for:
 *
 *   auto serial = std::make_unique<SerialTransport>();
 *   serial->setTarget(QStringLiteral("COM6"), 115200);
 *   session.connectTransport(std::move(serial));
 *
 * TcpTransport (qt_tcp_transport) and SerialTransport (qt_serial_transport) are
 * the two there are; connectTcpReference() makes the first.
 */
#ifndef TELEMETRY_INTEGRATION_QT_SESSION_TRANSPORT_HPP
#define TELEMETRY_INTEGRATION_QT_SESSION_TRANSPORT_HPP
#pragma once

#include <integration/qt/DescriptorBootstrap.hpp>
#include <integration/qt/DeviceTransport.hpp>
#include <QtCore/QStringList>

namespace telemetry::integration::qt {
class SessionTransport : public DeviceTransport {
	Q_OBJECT
public:
	explicit SessionTransport(QObject* parent = nullptr) : DeviceTransport(parent)
	{}

	// Where it connects, as recovery compares peers: "tcp:10.0.0.5:5577",
	// "serial:COM6". Empty while it names none, and then it is not opened.
	[[nodiscard]] virtual QString target() const = 0;
	// Opens and reads the Descriptor, admitting the Encoded profile under
	// requestedSession (nonzero). What follows is told by the signals.
	virtual void open(quint32 requestedSession) = 0;
	// What discovery found of the optional profiles; empty until ready().
	[[nodiscard]] virtual QByteArray readManyCapability() const = 0;
	[[nodiscard]] virtual QByteArray batchCapability() const = 0;

	// The device's files without its values (Resource replies): only a
	// transport that frames them can come to this.
	[[nodiscard]] virtual bool filesOnly() const noexcept
	{
		return false;
	}

	virtual bool restrictToFiles() noexcept
	{
		return false;
	}

	[[nodiscard]] virtual DescriptorBootstrap::Refusal discoveryRefusal() const noexcept
	{
		return {};
	}

	[[nodiscard]] virtual QStringList discoveredPaths() const
	{
		return {};
	}

	[[nodiscard]] virtual quint64 refusedDescriptorSize() const noexcept
	{
		return 0;
	}

Q_SIGNALS:
	// Discovery ended in filesOnly(); queued after the last discovery reply.
	void filesOnlyReached();
	// The descriptor being read while connecting: bytes so far of its size.
	void discoveryProgressed(quint64 received, quint64 total);
};
} // namespace telemetry::integration::qt
#endif
