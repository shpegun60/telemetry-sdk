/*
 * @file SerialPort.cpp
 * @brief The computer's serial ports, over Qt SerialPort.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#include "SerialPort.hpp"
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMutex>
#include <QtCore/QStringList>
#include <QtSerialPort/QSerialPort>
#include <QtSerialPort/QSerialPortInfo>
#include <utility>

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

QList<SerialPorts::Port> portsOfThisComputer()
{
	QList<SerialPorts::Port> ports;
	for (const auto infos = QSerialPortInfo::availablePorts(); const auto& info : infos) {
		// The driver's description is often enough ("STMicroelectronics STLink Virtual
		// COM Port"); the maker is added when it is not in it.
		QStringList words;
		if (const auto maker = info.manufacturer().trimmed();
		    !maker.isEmpty() && !info.description().contains(maker, Qt::CaseInsensitive))
			words += maker;
		if (const auto description = info.description().trimmed(); !description.isEmpty())
			words += description;
		ports.append({onWindows ? serialPortName(info.portName()) : info.systemLocation(),
		              words.join(QLatin1Char(' ')), info.hasVendorIdentifier()});
	}
	return ports;
}

struct Replaced {
	QMutex mutex;
	SerialComputer other;
};

// Never destroyed: a thread that a driver holds may outlive everything else.
Replaced& replaced()
{
	static auto& one = *new Replaced;
	return one;
}
} // namespace

SerialPort::~SerialPort() = default;

void SerialPort::flush()
{}

SerialComputer SerialComputer::own()
{
	return {&portsOfThisComputer, []() -> std::unique_ptr<SerialPort> {
		        return std::make_unique<ComputerPort>();
	        }};
}

SerialComputer SerialComputer::current()
{
	auto computer = own();
	const QMutexLocker locker(&replaced().mutex);
	if (const auto& other = replaced().other; other.list)
		computer.list = other.list;
	if (const auto& other = replaced().other; other.make)
		computer.make = other.make;
	return computer;
}

void SerialComputer::replace(SerialComputer other)
{
	const QMutexLocker locker(&replaced().mutex);
	replaced().other = std::move(other);
}

QString serialPortName(const QString& typed, bool windows)
{
	auto name = typed.trimmed();
	if (windows) {
		if (name.startsWith(QLatin1StringView("\\\\.\\")))
			name.remove(0, 4);
		return name.toUpper();
	}
	if (!name.isEmpty() && !name.contains(QLatin1Char('/')))
		name.prepend(QLatin1StringView("/dev/"));
	return name;
}

QString serialPortPath(const QString& typed)
{
	const auto name = serialPortName(typed);
	const auto real = onWindows ? QString{} : QFileInfo(name).canonicalFilePath();
	return real.isEmpty() ? name : real;
}
} // namespace telemetry::integration::qt
