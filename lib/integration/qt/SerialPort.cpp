/*
 * @file SerialPort.cpp
 * @brief The computer's serial port, over Qt SerialPort.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#include "SerialPort.hpp"
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtSerialPort/QSerialPort>
#include <QtSerialPort/QSerialPortInfo>

namespace telemetry::integration::qt {
namespace {
SerialProblem openProblem(const QSerialPort& port, const QString& name)
{
	switch (port.error()) {
		case QSerialPort::DeviceNotFoundError:
			return {SerialFault::Absent, {}};
		case QSerialPort::PermissionError: {
			// Windows refuses a second opener so; elsewhere so is refused, too, who is
			// not in the port's group, which the file's own rights tell apart.
#ifndef Q_OS_WIN
			const QFileInfo file(serialPortPath(name));
			if (file.exists() && !(file.isReadable() && file.isWritable()))
				return {SerialFault::NotPermitted, file.group()};
#else
			Q_UNUSED(name);
#endif
			return {SerialFault::Taken, {}};
		}
		case QSerialPort::UnsupportedOperationError:
			return {SerialFault::BadRate, {}};
		default:
			return {SerialFault::Failed, port.errorString()};
	}
}

class ComputerPort final : public SerialPort {
public:
	ComputerPort()
	{
		QObject::connect(&port_, &QSerialPort::errorOccurred, this,
		                 [this](QSerialPort::SerialPortError error) {
			                 if (open_)
				                 happened(error);
		                 });
	}

	~ComputerPort() override
	{
		close();
	}

	SerialProblem open(const QString& name, qint32 baud) override
	{
		port_.setPortName(name);
		if (!port_.setBaudRate(baud))
			return {SerialFault::BadRate, {}};
		if (!port_.setDataBits(QSerialPort::Data8) || !port_.setParity(QSerialPort::NoParity) ||
		    !port_.setStopBits(QSerialPort::OneStop) ||
		    !port_.setFlowControl(QSerialPort::NoFlowControl) || !port_.open(QIODevice::ReadWrite))
			return openProblem(port_, name);
		const QSerialPortInfo observed{port_};
		auto location = observed.systemLocation();
		if (location.isEmpty())
			location = QFileInfo(name).canonicalFilePath();
		if (location.isEmpty())
			location = name;
		const QJsonObject identity{
		    {QStringLiteral("systemLocation"), location},
		    {QStringLiteral("serialNumber"), observed.serialNumber()},
		    {QStringLiteral("vendorId"),
		     observed.hasVendorIdentifier() ? int(observed.vendorIdentifier()) : -1},
		    {QStringLiteral("productId"),
		     observed.hasProductIdentifier() ? int(observed.productIdentifier()) : -1}};
		identity_ = QString::fromUtf8(QJsonDocument(identity).toJson(QJsonDocument::Compact));
		(void)port_.clear(QSerialPort::AllDirections);
		open_ = true;
		return {};
	}

	void close() override
	{
		open_ = false;
		if (port_.isOpen())
			port_.close();
	}

	QIODevice& device() override
	{
		return port_;
	}

	void flush() override
	{
		(void)port_.flush();
	}

	QString identity() const override
	{
		return identity_;
	}

private:
	void happened(QSerialPort::SerialPortError error)
	{
		switch (error) {
			case QSerialPort::NoError:
			case QSerialPort::TimeoutError:
			case QSerialPort::NotOpenError:
				return; // the port's own business
			// A device pulled out: a resource gone, or on Windows, by some drivers,
			// an access refused.
			case QSerialPort::ResourceError:
			case QSerialPort::PermissionError:
			case QSerialPort::DeviceNotFoundError:
				fail({SerialFault::Gone, {}});
				return;
			default:
				fail(QSerialPortInfo(port_.portName()).isNull()
				         ? SerialProblem{SerialFault::Gone, {}}
				         : SerialProblem{SerialFault::Stopped, port_.errorString()});
		}
	}

	// Once: a driver may report one loss many times.
	void fail(const SerialProblem& problem)
	{
		open_ = false;
		Q_EMIT failed(problem);
	}

	QSerialPort port_;
	QString identity_;
	bool open_ = false;
};
} // namespace

SerialPort::~SerialPort() = default;

void SerialPort::flush()
{}

std::unique_ptr<SerialPort> computerSerialPort()
{
	return std::make_unique<ComputerPort>();
}

QString serialPortPath(const QString& typed)
{
	auto name = typed.trimmed();
#ifdef Q_OS_WIN
	if (name.startsWith(QLatin1StringView("\\\\.\\")))
		name.remove(0, 4);
	return name.toUpper();
#else
	if (!name.isEmpty() && !name.contains(QLatin1Char('/')))
		name.prepend(QLatin1StringView("/dev/"));
	const auto real = QFileInfo(name).canonicalFilePath();
	return real.isEmpty() ? name : real;
#endif
}
} // namespace telemetry::integration::qt
