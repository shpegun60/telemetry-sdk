/*
 * @file SessionTransport.hpp
 * @brief What a ConnectionSession needs of its transport, whatever the medium.
 * @author Ruslan Kovtun (shpegun60)
 * SPDX-License-Identifier: MIT
 *
 * A transport is given where it connects before the session takes it, and
 * opens when the session says so, under the Opening it asks the device for:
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
// What open() asks the device for. Made only by the two functions below; there
// is no conversion from an integer, so open(0) does not compile.
class Opening {
public:
	// The Descriptor alone; nothing is written to the device.
	[[nodiscard]] static Opening descriptorOnly() noexcept
	{
		return Opening{0, true};
	}

	// The Encoded profile under a nonzero session; zero ends in transportError().
	[[nodiscard]] static Opening encoded(quint32 session) noexcept
	{
		return Opening{session, false};
	}

	[[nodiscard]] bool isDescriptorOnly() const noexcept
	{
		return descriptorOnly_;
	}

	// Zero for descriptorOnly().
	[[nodiscard]] quint32 session() const noexcept
	{
		return session_;
	}

private:
	Opening(quint32 session, bool descriptorOnly) noexcept
	    : session_(session), descriptorOnly_(descriptorOnly)
	{}

	quint32 session_ = 0;
	bool descriptorOnly_ = true;
};

class SessionTransport : public DeviceTransport {
	Q_OBJECT
public:
	explicit SessionTransport(QObject* parent = nullptr) : DeviceTransport(parent)
	{}

	// Where it connects, as recovery compares peers: "tcp:10.0.0.5:5577",
	// "serial:COM6". Empty while it names none, and then it is not opened.
	[[nodiscard]] virtual QString target() const = 0;
	// Opens and reads the Descriptor, and with Opening::encoded() admits the
	// Encoded profile under its session. What follows is told by the signals.
	virtual void open(Opening opening) = 0;
	// What discovery found of the optional profiles, each empty or not as the
	// device lists them (ReadMany and Batch are independent); empty until
	// ready(). A caller that requires ReadMany checks it after ready.
	[[nodiscard]] virtual QByteArray readManyCapability() const = 0;
	[[nodiscard]] virtual QByteArray batchCapability() const = 0;

	// Asked by the session when a request has ended without an answer in its time,
	// and the connection has to end with it: what to say of that, as the medium
	// knows it. Empty leaves it to the session. May still change.
	[[nodiscard]] virtual QString unanswered() const
	{
		return {};
	}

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
