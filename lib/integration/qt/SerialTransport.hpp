/*
 * @file SerialTransport.hpp
 * @brief Qt SerialPort and existing COBS endpoint for the application owner loop.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A LinkTransport over a serial line (SerialLink) and the COBS profile's framer
 * (CobsFramer). The exchange rules are LinkTransport's; this class says where
 * to connect, how long an exchange may take on that line, and which profile to
 * ask the device for.
 */
#ifndef TELEMETRY_INTEGRATION_QT_SERIAL_TRANSPORT_HPP
#define TELEMETRY_INTEGRATION_QT_SERIAL_TRANSPORT_HPP
#pragma once

#include <integration/qt/LinkTransport.hpp>
#include <cstddef>
#include <cstdint>

namespace telemetry::integration::qt {
class SerialLink;

class SerialTransport final : public LinkTransport {
public:
	explicit SerialTransport(QObject* parent = nullptr);
	~SerialTransport() override;
	void connectTo(const QString& port, qint32 baud = 115200);
	// The same, admitting the device's Encoded profile under requestedSession:
	// written to session.bin when the device lists it (the profile TCP serves),
	// else the session the device's read-many.bin names (the older epoch
	// profile), else the Descriptor alone. A zero session is refused with
	// transportError(). The session to use is the one readManyCapability()
	// names; epochSession() says whether the device chose it.
	void connectToWithEncoded(const QString& port, qint32 baud, quint32 requestedSession);
	// For a session: where it connects, then open() under the session's ID.
	void setTarget(const QString& port, qint32 baud = 115200);
	QString target() const override;
	void open(quint32 requestedSession) override;
	// Selected SDK serial framing limits and absolute airtime budget. The
	// canonical COBS/CRC profile stays private to the implementation/firmware.
	static std::size_t maxBodyBytes() noexcept;
	static std::uint32_t minBaudRate() noexcept;
	static std::uint32_t maxBaudRate() noexcept;
	static std::uint32_t exchangeTimeoutMs(std::size_t requestBody, std::size_t responseBody,
	                                       std::uint32_t baud, std::uint32_t marginMs) noexcept;
	// Opt-in configuration for the next connect; ordinary Inspector discovery
	// remains Descriptor-only. The returned capability is owned and ready-gated.
	void setReadManyDiscovery(bool enabled) noexcept;
	bool epochSession() const noexcept;
	// The port takes a frame in one write; a smaller limit (for tests) makes it
	// accept less, which fails the exchange.
	void setWriteChunkBytes(int bytes) noexcept override;
	// Explicit absolute deadline for future exchanges; overrides automatic airtime budgeting.
	void setTimeout(int milliseconds) noexcept override;

protected:
	int discoveryExchangeTimeoutMs(std::size_t requestBytes) const noexcept override;
	int packetTimeoutMs(const telemetry::client::Packet& packet) const noexcept override;

private:
	void connectPort(const QString& port, qint32 baud, quint32 requestedSession);

	SerialLink& serial_;
	// Where a session opens it, and the line rate the airtime budget follows.
	QString targetPort_;
	qint32 targetBaud_ = 115200, baud_ = 115200;
	int timeoutMs_ = 0; // Zero selects the automatic baud-aware budget.
	bool readMany_ = false;
};
} // namespace telemetry::integration::qt
#endif // TELEMETRY_INTEGRATION_QT_SERIAL_TRANSPORT_HPP
