/*
 * @file SerialTransport.hpp
 * @brief Qt SerialPort and existing COBS endpoint for the application owner loop.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_INTEGRATION_QT_SERIAL_TRANSPORT_HPP
#define TELEMETRY_INTEGRATION_QT_SERIAL_TRANSPORT_HPP
#pragma once

#include <integration/qt/SessionTransport.hpp>
#include <memory>
#include <cstddef>
#include <cstdint>

namespace telemetry::integration::qt {
class SerialTransport final : public SessionTransport {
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
	QByteArray readManyCapability() const override;
	QByteArray batchCapability() const override;
	bool epochSession() const noexcept;
	void close() override;
	bool ready() const noexcept override;
	bool canStage() const noexcept override;
	bool stage(telemetry::client::Packet packet) override;
	bool sendStaged() override;
	void discardStaged() override;
	bool locallyQuiescent() const noexcept override;
	QString peerAddress() const override;
	void setWriteChunkBytes(int bytes) noexcept override;
	// Explicit absolute deadline for future exchanges; overrides automatic airtime budgeting.
	void setTimeout(int milliseconds) noexcept override;

private:
	void connectPort(const QString& port, qint32 baud, quint32 requestedSession);

	struct Impl;
	std::unique_ptr<Impl> impl_;
};
} // namespace telemetry::integration::qt
#endif // TELEMETRY_INTEGRATION_QT_SERIAL_TRANSPORT_HPP
