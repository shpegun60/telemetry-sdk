/*
 * @file SerialTransport.cpp
 * @brief The COBS serial profile as a LinkTransport.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * The port is a SerialLink and the frames a LineFramer under LinkTransport.
 * Here is what is the line's own: the time an exchange takes at its rate, and
 * which words fit what came of it. tests/serial_trace holds the trace that
 * proves the serial behaviour is unchanged.
 */
#include <integration/qt/SerialTransport.hpp>
#include "SerialLink.hpp"
#include "SerialWords.hpp"
#include "../serial/LineFramer.hpp"
#include "../serial/Profile.hpp"
#include <telemetry/type/WireTypes.hpp>
#include <wire/EncodedWire.hpp>
#include <algorithm>
#include <limits>

namespace telemetry::integration::qt {
namespace {
namespace profile = telemetry::integration::serial;
namespace encoded = telemetry::protocol::encoded;

// A device's own time to answer, beside the time its bytes take.
constexpr std::uint32_t answerMs = 5000;
// The transport's deadline behind the answer's, for the case that timer is late.
constexpr int backstopMs = 1000;
// Beside the time of its bytes, before an answer is doubted and a probe sent: what the
// port's driver and this program take. Nobody has to know how slow a device is, for a
// probe too many costs 76 bytes.
constexpr std::uint32_t doubtMarginMs = 250;

// The serial wording of the failures LinkTransport words for TCP. What cannot be
// understood is a stranger's, until the device has listed its files: then the
// port and the baud rate are right, whatever comes.
LinkTransport::Options options(const QString& port, qint32 baud, bool listed)
{
	LinkTransport::Options options;
	options.discoveryTimeoutMs = SerialSeam::discoveryMs(baud);
	// The transport's text for a lost exchange is this and " exchange timed out".
	options.medium = SerialWords::stoppedAnswering(port);
	options.deviceListsProfiles = true;
	options.sharedLine = true;
	auto& texts = options.texts;
	const auto wrong =
	    listed ? SerialWords::wrongAnswer(port) : SerialWords::notTelemetry(port, baud);
	texts.discoveryTimeout =
	    listed ? SerialWords::fellSilent(port) : SerialWords::noAnswer(port, baud);
	texts.unsolicitedResource = wrong;
	texts.resourceNotAtBoundary = wrong;
	texts.invalidDiscoveryReply = wrong;
	texts.invalidEncodedReply = SerialWords::wrongAnswer(port);
	texts.unsolicitedFrame = SerialWords::wrongAnswer(port);
	texts.malformedFrame = wrong;
	// A program's mistakes, no person's.
	texts.cannotBuildResource = QStringLiteral("Cannot build serial Resource request");
	texts.zeroSession = QStringLiteral("Encoded serial discovery requires a nonzero session");
	const auto unsent = SerialWords::notSent(port);
	texts.resourceWriteRefused = unsent;
	texts.frameWriteRefused = unsent;
	return options;
}

// The automatic budget; at least 1, since 0 would read as a refusal. A line
// rate the profile accepts never gives the formula zero.
int airtimeMs(std::size_t requestBytes, std::size_t responseBytes, qint32 baud) noexcept
{
	return std::max(1,
	                static_cast<int>(profile::exchangeTimeoutMs(
	                    requestBytes, responseBytes, static_cast<std::uint32_t>(baud), answerMs)));
}
} // namespace

SerialLink& SerialSeam::link(SerialTransport& transport) noexcept
{
	return transport.serial_;
}

// As long as its requests may take, for the largest descriptor there can be. A
// device that stops answering is found by the time of the one request.
int SerialSeam::discoveryMs(qint32 baud) noexcept
{
	constexpr qint64 replies = telemetry::Limits::maxDescriptorBytes / profile::maxBodyBytes + 1;
	const qint64 each = airtimeMs(profile::maxBodyBytes, profile::maxBodyBytes, baud);
	return static_cast<int>(std::min<qint64>(replies * each, std::numeric_limits<int>::max()));
}

SerialTransport::SerialTransport(QObject* parent)
    : LinkTransport(std::make_unique<SerialLink>(), std::make_unique<profile::LineFramer>(),
                    options({}, 115200, false), parent),
      serial_(static_cast<SerialLink&>(link()))
{
	answer_.setSingleShot(true);
	// A coarse timer may be 5 % late: 2 s at 1200 baud, past the transport's deadline.
	answer_.setTimerType(Qt::PreciseTimer);
	QObject::connect(&answer_, &QTimer::timeout, this, [this] {
		noReply();
	});
	auto& device = link().device();
	QObject::connect(&device, &QIODevice::readyRead, this, [this] {
		heard_ = true;
		// The transport has read this before us, one reply of the discovery at most.
		if (listed_ || discoveredPaths().isEmpty())
			return;
		listed_ = true;
		setOptions(options(port_, baud_, true));
	});
	// A request of the discovery went out: its answer is due.
	QObject::connect(&device, &QIODevice::bytesWritten, this, [this, &device] {
		if (device.bytesToWrite() == 0 && !ready() && !filesOnly())
			answer_.start(timeoutMs_ != 0 ? timeoutMs_
			                              : airtimeMs(1, profile::maxBodyBytes, baud_));
	});
	// The descriptor is in, or there is none to have: the discovery is over.
	QObject::connect(this, &LinkTransport::descriptorReceived, &answer_, &QTimer::stop);
	QObject::connect(this, &LinkTransport::filesOnlyReached, &answer_, &QTimer::stop);
	QObject::connect(this, &LinkTransport::transportError, &answer_, &QTimer::stop);
	QObject::connect(this, &LinkTransport::packetReceived, this, [this] {
		asked_.invalidate();
	});
}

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

void SerialTransport::setTarget(const QString& port, qint32 baud)
{
	targetPort_ = port.trimmed();
	targetBaud_ = baud;
}

QString SerialTransport::target() const
{
	return targetPort_.isEmpty() ? QString{} : QStringLiteral("serial:%1").arg(targetPort_);
}

void SerialTransport::open(Opening opening)
{
	port_ = targetPort_;
	baud_ = targetBaud_;
	// Of the opening before, whose request may still wait for its answer.
	answer_.stop();
	asked_.invalidate();
	heard_ = listed_ = false;
	setOptions(options(port_, baud_, false));
	serial_.setTarget(port_, baud_);
	discover(opening);
}

void SerialTransport::close()
{
	answer_.stop();
	asked_.invalidate();
	LinkTransport::close();
}

bool SerialTransport::stage(telemetry::client::Packet packet)
{
	const auto limit = packet.timeoutMs;
	if (!LinkTransport::stage(std::move(packet)))
		return false;
	limitMs_ = limit;
	return true;
}

bool SerialTransport::sendStaged()
{
	if (!LinkTransport::sendStaged())
		return false;
	heard_ = false;
	asked_.start();
	return true;
}

QString SerialTransport::unanswered() const
{
	switch (lost()) {
		case Lost::Nothing:
			break;
		case Lost::Value:
			return SerialWords::losesAnswers(port_, QStringLiteral("a value"));
		case Lost::Values:
			return SerialWords::losesAnswers(port_, QStringLiteral("a set of values"));
		case Lost::File:
			return SerialWords::losesAnswers(port_, QStringLiteral("a file"));
		case Lost::Pushes:
			return SerialWords::losesAnswers(port_, QStringLiteral("a subscription"));
	}
	if (gaveUp() || silent())
		return SerialWords::fellSilent(port_);
	// A request may end before its time, given up by the program: then the device is
	// not to blame. The session's clock began a moment before this one.
	const auto early = std::min(limitMs_ / 10, 100U);
	if (limitMs_ == 0 || !asked_.isValid() || !asked_.hasExpired(limitMs_ - early))
		return {};
	return heard_ ? SerialWords::stoppedAnswering(port_) + QStringLiteral(" exchange timed out")
	              : SerialWords::fellSilent(port_);
}

// Nothing came in the time that a reply of the discovery takes: what it means
// depends on what the device has said before.
void SerialTransport::noReply()
{
	if (ready() || filesOnly())
		return;
	if (listed_)
		reportLater(SerialWords::fellSilent(port_));
	else
		reportLater(heard_ ? SerialWords::notTelemetry(port_, baud_)
		                   : SerialWords::noAnswer(port_, baud_));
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
	// Not LinkTransport's: that would bound the opening of the port, too, and
	// every exchange here has its time from this class.
	timeoutMs_ = std::clamp(milliseconds, 0, 60000);
}

QString SerialTransport::refusal(const telemetry::client::Packet& packet) const
{
	return packetTimeoutMs(packet) == 0 ? SerialWords::tooLarge(profile::maxBodyBytes) : QString{};
}

int SerialTransport::discoveryExchangeTimeoutMs(std::size_t requestBytes) const noexcept
{
	return (timeoutMs_ != 0 ? timeoutMs_ : airtimeMs(requestBytes, profile::maxBodyBytes, baud_)) +
	       backstopMs;
}

int SerialTransport::doubtMs(std::size_t requestBytes, std::size_t replyBytes,
                             std::size_t pushBytes) const noexcept
{
	const auto baud = static_cast<std::uint32_t>(baud_);
	const auto exchange = profile::exchangeTimeoutMs(requestBytes, replyBytes, baud, doubtMarginMs);
	const auto push = pushBytes == 0 ? 0 : profile::exchangeTimeoutMs(pushBytes, 0, baud, 0);
	return static_cast<int>(exchange == 0 ? 0 : exchange + push);
}

QByteArray SerialTransport::frameBreak() const
{
	return QByteArray(1, '\0');
}

int SerialTransport::packetTimeoutMs(const telemetry::client::Packet& packet) const noexcept
{
	if (packet.bytes.size() > profile::maxBodyBytes)
		return 0;
	std::size_t responseBytes = profile::maxBodyBytes;
	// An Encoded request says how large its reply is; a Resource one may fill the frame.
	if (packet.reply == telemetry::client::ReplyFrame::Encoded) {
		const auto parsed = encoded::parse(packet.bytes);
		if (!parsed || parsed.header.reply ||
		    parsed.header.expectedResponseBytes > profile::maxBodyBytes - encoded::headerBytes)
			return 0;
		responseBytes = encoded::headerBytes + parsed.header.expectedResponseBytes;
	}
	return timeoutMs_ != 0 ? timeoutMs_ : airtimeMs(packet.bytes.size(), responseBytes, baud_);
}
} // namespace telemetry::integration::qt
