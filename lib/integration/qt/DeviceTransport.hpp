/*
 * @file DeviceTransport.hpp
 * @brief Application transport boundary for the application owner loop.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_INTEGRATION_QT_DEVICE_TRANSPORT_HPP
#define TELEMETRY_INTEGRATION_QT_DEVICE_TRANSPORT_HPP
#pragma once

#include <client/Backend.hpp>
#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <chrono>

namespace telemetry::integration::qt {
// When a reply's last byte arrived, in steady-clock nanoseconds - the clock
// Telemetry.UX's WatchTimestamp reads, so a reading is placed at its arrival
// and not when the GUI thread got round to it (PL-2 b). Zero: not known.
inline qint64 steadyNowNs() noexcept
{
	return std::chrono::duration_cast<std::chrono::nanoseconds>(
	           std::chrono::steady_clock::now().time_since_epoch())
	    .count();
}

class DeviceTransport : public QObject {
	Q_OBJECT
public:
	explicit DeviceTransport(QObject* parent = nullptr) : QObject(parent)
	{}

	~DeviceTransport() override = default;
	virtual void close() = 0;
	virtual bool ready() const noexcept = 0;
	virtual bool canStage() const noexcept = 0;
	virtual bool stage(telemetry::client::Packet packet) = 0;
	virtual bool sendStaged() = 0;
	virtual void discardStaged() = 0;
	virtual bool locallyQuiescent() const noexcept = 0;
	virtual QString peerAddress() const = 0;
	virtual void setWriteChunkBytes(int bytes) noexcept = 0;
	// The longest an exchange that carries no request of its own waits for its
	// reply; zero is the transport's automatic budget. A packet's own timeoutMs
	// decides how long its exchange waits.
	virtual void setTimeout(int milliseconds) noexcept = 0;

	// Whether the device chose the session it is used under (the older epoch
	// profile, over serial); meaningful once ready().
	virtual bool epochSession() const noexcept
	{
		return false;
	}

	// Why the medium can never carry this packet, in words; empty when it can.
	// A packet that is only waiting for its turn is not refused.
	virtual QString refusal(const telemetry::client::Packet&) const
	{
		return {};
	}

	// The exchange on its way will not be answered: the device is silent, or the line lost
	// the answer each time it was asked for. The session ends the request with Timeout
	// then, and not only at its own limit. May still change.
	[[nodiscard]] virtual bool gaveUp() const noexcept
	{
		return false;
	}

	// Whether packets marked ReplyFrame::Resource can be sent after discovery,
	// for the device's files. A transport that cannot frame them refuses them.
	virtual bool supportsResourceReplies() const noexcept
	{
		return false;
	}

Q_SIGNALS:
	void descriptorReceived(QByteArray bytes);
	void packetAccepted(quint32 session, quint32 requestId);
	// arrivalNs: when its last byte arrived (steadyNowNs()); 0 when not known.
	void packetReceived(QByteArray bytes, quint32 session, quint32 requestId, qint64 arrivalNs);
	// A device's push (DevicePushedValues.md): never a reply, so it never
	// reaches the request client; the owner hands it to its Subscriber.
	void pushReceived(QByteArray bytes, qint64 arrivalNs);
	void transportError(QString message);
	// The medium lost an answer, or the request for it, which the transport found out and
	// asked for again. Once for each. May still change.
	void answerLost();
};
} // namespace telemetry::integration::qt
#endif
