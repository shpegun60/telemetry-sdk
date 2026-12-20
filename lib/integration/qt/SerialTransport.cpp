/*
 * @file SerialTransport.cpp
 * @brief The COBS serial profile as a LinkTransport.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * This is SerialTransport's former implementation with its timers, staging and
 * bootstrap loop gone: the port is a SerialLink and the frames a CobsFramer
 * under LinkTransport. tests/serial_trace holds the trace that proves the
 * serial behaviour is unchanged.
 */
#include <integration/qt/SerialTransport.hpp>
#include <integration/qt/SerialLink.hpp>
#include <integration/serial/CobsFramer.hpp>
#include <integration/serial/Profile.hpp>
#include <wire/EncodedWire.hpp>
#include <algorithm>

namespace telemetry::integration::qt {
namespace {
namespace profile = telemetry::integration::serial;
namespace encoded = telemetry::protocol::encoded;

// The serial wording of the failures LinkTransport words for TCP.
LinkTransport::Options options()
{
	LinkTransport::Options options;
	options.discoveryTimeoutMs = 180000;
	options.medium = QStringLiteral("Serial");
	auto& texts = options.texts;
	texts.discoveryTimeout = QStringLiteral("Serial Descriptor discovery timed out");
	texts.unsolicitedResource = QStringLiteral("Unsolicited serial Resource reply");
	// A stump of a frame left on the line is an unsolicited reply here.
	texts.resourceNotAtBoundary = QStringLiteral("Unsolicited serial Resource reply");
	texts.cannotBuildResource = QStringLiteral("Cannot build serial Resource request");
	texts.invalidDiscoveryReply = QStringLiteral("Invalid serial Descriptor discovery reply");
	texts.invalidEncodedReply = QStringLiteral("Invalid serial Encoded reply");
	texts.resourceWriteRefused = QStringLiteral("Serial Resource transmission refused or incomplete");
	texts.frameWriteRefused = QStringLiteral("Serial frame transmission refused or incomplete");
	return options;
}

// The automatic budget; at least 1, since 0 would read as a refusal. A line
// rate the profile accepts never gives the formula zero.
int airtimeMs(std::size_t requestBytes, std::size_t responseBytes, qint32 baud) noexcept
{
	return std::max(1, static_cast<int>(profile::exchangeTimeoutMs(
	                       requestBytes, responseBytes, static_cast<std::uint32_t>(baud), 5000)));
}
} // namespace

SerialTransport::SerialTransport(QObject* parent)
    : LinkTransport(std::make_unique<SerialLink>(), std::make_unique<profile::CobsFramer>(),
                    options(), parent),
      serial_(static_cast<SerialLink&>(link()))
{}

SerialTransport::~SerialTransport() = default;

std::size_t SerialTransport::maxBodyBytes() noexcept
{
	return profile::maxBodyBytes;
}

std::uint32_t SerialTransport::minBaudRate() noexcept
{
	return profile::minBaudRate;
}

std::uint32_t SerialTransport::maxBaudRate() noexcept
{
	return profile::maxBaudRate;
}

std::uint32_t SerialTransport::exchangeTimeoutMs(std::size_t requestBody, std::size_t responseBody,
                                                 std::uint32_t baud,
                                                 std::uint32_t marginMs) noexcept
{
	return profile::exchangeTimeoutMs(requestBody, responseBody, baud, marginMs);
}

void SerialTransport::connectTo(const QString& name, qint32 baud)
{
	connectPort(name, baud, 0);
}

void SerialTransport::connectToWithEncoded(const QString& name, qint32 baud,
                                           quint32 requestedSession)
{
	if (!requestedSession) {
		reportLater(QStringLiteral("Encoded serial discovery requires a nonzero session"));
		return;
	}
	connectPort(name, baud, requestedSession);
}

void SerialTransport::setTarget(const QString& port, qint32 baud)
{
	targetPort_ = port.trimmed();
	targetBaud_ = baud;
}

QString SerialTransport::target() const
{
	return targetPort_.isEmpty() ? QString{} : QStringLiteral("serial:%1").arg(targetPort_);
}

void SerialTransport::open(quint32 requestedSession)
{
	connectToWithEncoded(targetPort_, targetBaud_, requestedSession);
}

void SerialTransport::connectPort(const QString& name, qint32 baud, quint32 requestedSession)
{
	baud_ = baud;
	serial_.setTarget(name, baud);
	discoverSerial(requestedSession, readMany_);
}

void SerialTransport::setReadManyDiscovery(bool enabled) noexcept
{
	readMany_ = enabled;
}

bool SerialTransport::epochSession() const noexcept
{
	return LinkTransport::epochSession();
}

void SerialTransport::setWriteChunkBytes(int bytes) noexcept
{
	serial_.setWriteLimit(bytes);
}

void SerialTransport::setTimeout(int milliseconds) noexcept
{
	timeoutMs_ = std::clamp(milliseconds, 1, 60000);
	LinkTransport::setTimeout(milliseconds);
}

int SerialTransport::discoveryExchangeTimeoutMs(std::size_t requestBytes) const noexcept
{
	return timeoutMs_ != 0 ? timeoutMs_
	                       : airtimeMs(requestBytes, profile::maxBodyBytes, baud_);
}

int SerialTransport::packetTimeoutMs(const telemetry::client::Packet& packet) const noexcept
{
	std::size_t responseBytes = profile::maxBodyBytes;
	// An Encoded request says how large its reply is; a Resource one may fill the frame.
	if (packet.reply == telemetry::client::ReplyFrame::Encoded) {
		if (packet.bytes.size() > profile::maxBodyBytes)
			return 0;
		const auto parsed = encoded::parse(packet.bytes);
		if (!parsed || parsed.header.reply ||
		    parsed.header.expectedResponseBytes > profile::maxBodyBytes - encoded::headerBytes)
			return 0;
		responseBytes = encoded::headerBytes + parsed.header.expectedResponseBytes;
	}
	return timeoutMs_ != 0 ? timeoutMs_ : airtimeMs(packet.bytes.size(), responseBytes, baud_);
}
} // namespace telemetry::integration::qt
