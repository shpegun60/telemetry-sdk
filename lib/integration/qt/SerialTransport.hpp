/*
 * @file SerialTransport.hpp
 * @brief Qt SerialPort and existing COBS endpoint for the application owner loop.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A LinkTransport over a serial line (SerialLink) and the COBS profile's framer
 * (LineFramer). The exchange rules are LinkTransport's; this class says where
 * to connect, how long an exchange may take on that line, which profile to ask
 * the device for, and in words for a person what did not work.
 *
 * The port has a thread of its own: open() returns at once whatever its driver
 * does, and an open that takes longer than 8 s is given up. A port that is gone,
 * or cannot be used, is said by transportError(). After close() a port that was
 * open is free for whoever opens it next, unless its driver takes longer than
 * 0.1 s to let it go.
 */
#ifndef TELEMETRY_INTEGRATION_QT_SERIAL_TRANSPORT_HPP
#define TELEMETRY_INTEGRATION_QT_SERIAL_TRANSPORT_HPP
#pragma once

#include <integration/qt/LinkTransport.hpp>
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <cstddef>
#include <cstdint>

namespace telemetry::integration::qt {
class SerialLink;
struct SerialSeam;

class SerialTransport final : public LinkTransport {
public:
	explicit SerialTransport(QObject* parent = nullptr);
	~SerialTransport() override;
	// Where it connects; then open(). With Opening::encoded(session) the device's
	// Encoded profile is admitted: written to session.bin when the device lists
	// it (the profile TCP serves), else the session the device's read-many.bin
	// names (the older epoch profile), else the Descriptor alone. The session to
	// use is the one readManyCapability() names; epochSession() says whether the
	// device chose it.
	void setTarget(const QString& port, qint32 baud = 115200);
	QString target() const override;
	void open(Opening opening) override;
	void close() override;
	bool stage(telemetry::client::Packet packet) override;
	bool sendStaged() override;
	QString unanswered() const override;
	// Selected SDK serial framing limits and absolute airtime budget. The
	// canonical COBS/CRC profile stays private to the implementation/firmware.
	static std::size_t maxBodyBytes() noexcept;
	static std::uint32_t minBaudRate() noexcept;
	static std::uint32_t maxBaudRate() noexcept;
	static std::uint32_t exchangeTimeoutMs(std::size_t requestBody, std::size_t responseBody,
	                                       std::uint32_t baud, std::uint32_t marginMs) noexcept;
	bool epochSession() const noexcept override;
	// The port takes a frame in one write; a smaller limit (for tests) makes it
	// accept less, which fails the exchange.
	void setWriteChunkBytes(int bytes) noexcept override;
	// Explicit deadline for future exchanges that carry no request of their own;
	// overrides automatic airtime budgeting. Zero restores the automatic budget.
	void setTimeout(int milliseconds) noexcept override;
	QString refusal(const telemetry::client::Packet& packet) const override;

protected:
	int discoveryExchangeTimeoutMs(std::size_t requestBytes) const noexcept override;
	int packetTimeoutMs(const telemetry::client::Packet& packet) const noexcept override;
	// The time of the bytes at the line's rate, and 250 ms. May still change.
	int doubtMs(std::size_t requestBytes, std::size_t replyBytes,
	            std::size_t pushBytes) const noexcept override;
	// A delimiter. May still change.
	QByteArray frameBreak() const override;

private:
	friend struct SerialSeam; // the ports of a check
	void noReply();

	SerialLink& serial_;
	// Where a session opens it, and where the present connection is: the airtime
	// budget and the words follow the latter.
	QString targetPort_, port_;
	qint32 targetBaud_ = 115200, baud_ = 115200;
	int timeoutMs_ = 0; // Zero selects the automatic baud-aware budget.
	// While the device is found out: from each request sent, and before the
	// transport's own deadline, which knows nothing of what came so far.
	QTimer answer_;
	// Afterwards: how long ago a request went that is not answered yet, and its own
	// limit, zero when it has none.
	QElapsedTimer asked_;
	std::uint32_t limitMs_ = 0;
	bool heard_ = false;  // a byte came: ever while discovering, else since the request
	bool listed_ = false; // the device's list of files is in
};
} // namespace telemetry::integration::qt
#endif // TELEMETRY_INTEGRATION_QT_SERIAL_TRANSPORT_HPP
