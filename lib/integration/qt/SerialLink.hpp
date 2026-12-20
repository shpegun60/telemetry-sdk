/*
 * @file SerialLink.hpp
 * @brief A Link over one QSerialPort: 8N1, no flow control, a frame in one write.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * Private to qt_serial_transport. open() sets the line up, drops what the
 * driver buffered and writes one delimiter, which ends any half request the
 * device may still hold; it neither replays anything nor proves the device
 * forgot its session. opened() follows at once. The port's errors that mean
 * bytes or the device may be lost (read, write, resource, unknown) end the
 * connection through lost().
 */
#ifndef TELEMETRY_INTEGRATION_QT_SERIAL_LINK_HPP
#define TELEMETRY_INTEGRATION_QT_SERIAL_LINK_HPP
#pragma once

#include <integration/qt/Link.hpp>
#include <QtSerialPort/QSerialPort>
#include <limits>

namespace telemetry::integration::qt {
// The port, able to accept fewer bytes than offered: Qt does from 6.10 with a
// write-buffer limit, and the checks force the same boundary on any version.
class SerialPort final : public QSerialPort {
public:
	int writeLimit = std::numeric_limits<int>::max();

protected:
	qint64 writeData(const char* data, qint64 size) override
	{
		return QSerialPort::writeData(data, size < writeLimit ? size : qint64(writeLimit));
	}
};

class SerialLink final : public Link {
public:
	explicit SerialLink(QObject* parent = nullptr);
	~SerialLink() override;
	void setTarget(const QString& port, qint32 baud);
	// Zero or less takes whatever is offered.
	void setWriteLimit(int bytes) noexcept;
	QIODevice& device() noexcept override;
	void open() override;
	void close() override;
	bool quiescent() const noexcept override;
	// The port as it was found when last opened (location, serial number,
	// vendor and product), a compact JSON object; kept after close().
	QString peer() const override;
	bool writesWholeFrames() const noexcept override;

private:
	SerialPort port_;
	QString name_, identity_;
	qint32 baud_ = 115200;
	bool live_ = false;
};
} // namespace telemetry::integration::qt
#endif
