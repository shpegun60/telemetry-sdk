/*
 * @file SerialLink.cpp
 * @brief The serial port as a Link.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#include "SerialLink.hpp"
#include "../serial/Profile.hpp"
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtSerialPort/QSerialPortInfo>

namespace telemetry::integration::qt {
SerialLink::SerialLink(QObject* parent) : Link(parent)
{
	port_.setReadBufferSize(4 * qint64(telemetry::integration::serial::maxBodyBytes));
	QObject::connect(&port_, &QSerialPort::errorOccurred, this,
	                 [this](QSerialPort::SerialPortError error) {
		                 if (!live_)
			                 return;
		                 switch (error) {
		                 case QSerialPort::ReadError:
		                 case QSerialPort::WriteError:
		                 case QSerialPort::ResourceError:
		                 case QSerialPort::UnknownError:
			                 Q_EMIT lost(
			                     QStringLiteral("Serial driver reported a transport error"));
			                 break;
		                 default:
			                 break; // the port's own business
		                 }
	                 });
}

SerialLink::~SerialLink()
{
	close();
}

void SerialLink::setTarget(const QString& port, qint32 baud)
{
	name_ = port;
	baud_ = baud;
}

void SerialLink::setWriteLimit(int bytes) noexcept
{
	port_.writeLimit = bytes > 0 ? bytes : std::numeric_limits<int>::max();
}

QIODevice& SerialLink::device() noexcept
{
	return port_;
}

void SerialLink::open()
{
	namespace profile = telemetry::integration::serial;
	identity_.clear();
	port_.setPortName(name_);
	if (name_.trimmed().isEmpty() || baud_ < qint32(profile::minBaudRate) ||
	    baud_ > qint32(profile::maxBaudRate) || !port_.setBaudRate(baud_) ||
	    !port_.setDataBits(QSerialPort::Data8) || !port_.setParity(QSerialPort::NoParity) ||
	    !port_.setStopBits(QSerialPort::OneStop) ||
	    !port_.setFlowControl(QSerialPort::NoFlowControl) || !port_.open(QIODevice::ReadWrite)) {
		Q_EMIT lost(QStringLiteral("Cannot open serial port: %1").arg(port_.errorString()));
		return;
	}
	const QSerialPortInfo observed{port_};
	auto location = observed.systemLocation();
	if (location.isEmpty())
		location = QFileInfo(name_).canonicalFilePath();
	if (location.isEmpty())
		location = name_;
	const QJsonObject identity{
	    {QStringLiteral("systemLocation"), location},
	    {QStringLiteral("serialNumber"), observed.serialNumber()},
	    {QStringLiteral("vendorId"),
	     observed.hasVendorIdentifier() ? int(observed.vendorIdentifier()) : -1},
	    {QStringLiteral("productId"),
	     observed.hasProductIdentifier() ? int(observed.productIdentifier()) : -1}};
	identity_ = QString::fromUtf8(QJsonDocument(identity).toJson(QJsonDocument::Compact));
	(void)port_.clear(QSerialPort::AllDirections);
	live_ = true;
	// A delimiter terminates any old partial request at the peer.
	if (port_.write("\0", 1) != 1) {
		Q_EMIT lost(QStringLiteral("Cannot synchronize the serial COBS stream"));
		return;
	}
	Q_EMIT opened();
}

void SerialLink::close()
{
	live_ = false;
	// Closed unconditionally, as the transport always did: on a port that never
	// opened it leaves "Device is not open" as the reason a later open reports.
	port_.close();
}

bool SerialLink::quiescent() const noexcept
{
	return !port_.isOpen();
}

QString SerialLink::peer() const
{
	return identity_;
}

bool SerialLink::writesWholeFrames() const noexcept
{
	return true;
}
} // namespace telemetry::integration::qt
