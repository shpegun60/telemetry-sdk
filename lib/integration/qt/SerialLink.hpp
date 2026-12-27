/*
 * @file SerialLink.hpp
 * @brief A Link over one serial port, opened, read and written on a thread of its own.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * Private to qt_serial_transport. A driver may take seconds to open a port (a
 * Bluetooth one whose device is off) or never come back. So the owner's thread
 * only asks: open() returns at once, what the port does comes back as an event,
 * and an open that takes longer than openLimitMs is given up by the clock.
 *
 * close() comes back with an open port let go, so whoever opens it in the next
 * statement has it: a driver needs a moment for that. It waits closeLimitMs at
 * most, and not at all for a port that is still opening.
 *
 * Every open() has a thread of its own: a port that hangs holds neither the next
 * one nor the link's end. It ends by itself when its driver lets it, and finds
 * nobody to tell then. Opened again, a port waits on
 * its new thread until the one before has let it go. At the end of the
 * application every open port is closed, for which a driver has half a second at
 * most; one that is still opening a port is left to itself.
 *
 * Opening sets the line up (8N1, no flow control), drops what the driver
 * buffered and writes one delimiter, which ends any half request the device may
 * still hold; it neither replays anything nor proves the device forgot its
 * session. What arrives before the first request answers nothing on this
 * connection and is dropped.
 */
#ifndef TELEMETRY_INTEGRATION_QT_SERIAL_LINK_HPP
#define TELEMETRY_INTEGRATION_QT_SERIAL_LINK_HPP
#pragma once

#include "SerialPort.hpp"
#include <integration/qt/Link.hpp>
#include <QtCore/QByteArray>
#include <QtCore/QPointer>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <deque>
#include <functional>
#include <limits>
#include <memory>

namespace telemetry::integration::qt {
class SerialLine;
class SerialThread;
class SerialTransport;

// The owner's side of the port: the pieces received, in order, each with when it
// arrived, and the bytes to write. Those go to the port's thread in the owner's
// next turn, as a QSerialPort sends them: a request handed over and closed in one
// turn never leaves.
class SerialDevice final : public QIODevice {
public:
	SerialDevice();
	bool isSequential() const override;
	qint64 bytesAvailable() const override;
	qint64 bytesToWrite() const override;

private:
	friend class SerialLink;
	friend class SerialThread;
	qint64 readData(char* data, qint64 size) override;
	qint64 writeData(const char* data, qint64 size) override;
	void receive(const QByteArray& bytes, qint64 arrivalNs);
	void written(qint64 bytes);
	void clear();

	struct Piece {
		QByteArray bytes;
		qint64 arrivalNs = 0;
		qsizetype offset = 0;
	};

	std::deque<Piece> pieces_;
	QByteArray outgoing_;
	qint64 available_ = 0, toWrite_ = 0, lastArrival_ = 0;
	int writeLimit_ = std::numeric_limits<int>::max();
	bool asked_ = false;
	// Set by the link: hands the port's thread what is to be written.
	std::function<void(QByteArray)> write_;
};

class SerialLink final : public Link {
public:
	using Make = std::function<std::unique_ptr<SerialPort>()>;
	// Less than the transport's own 10 s, so the reason is this one's.
	static constexpr int openLimitMs = 8000;
	// How long close() waits for the driver to let an open port go.
	static constexpr int closeLimitMs = 100;

	explicit SerialLink(QObject* parent = nullptr);
	~SerialLink() override;
	void setTarget(const QString& port, qint32 baud);
	// Ports that are not the computer's, for this link alone and for a check. make runs
	// on the port's thread.
	void setPorts(Make make, int openLimit = openLimitMs);
	// A port that accepts fewer bytes than offered, for a check; zero or less
	// takes whatever is offered.
	void setWriteLimit(int bytes) noexcept;
	QIODevice& device() noexcept override;
	void open() override;
	void close() override;
	// True as soon as it is closed here. A driver may be longer about letting the
	// port go; nothing the port still reports is taken.
	bool quiescent() const noexcept override;
	// The port as it was found when last opened (location, serial number,
	// vendor and product), a compact JSON object; kept after close().
	QString peer() const override;
	bool writesWholeFrames() const noexcept override;
	qint64 lastArrivalNs() const noexcept override;

	// Waits until every port that was closed is let go, at most this long. False
	// when a driver still holds one.
	static bool waitUntilClosed(int milliseconds);

private:
	friend class SerialLine;
	friend class SerialThread;
	void lose(const SerialProblem& problem);

	SerialDevice device_;
	QTimer openLimit_;
	Make make_; // empty: the ports of the computer
	// What the link and the thread of the present port share; none when closed.
	std::shared_ptr<SerialLine> line_;
	// The thread deletes itself when it has ended.
	QPointer<QThread> thread_;
	QString name_, identity_;
	qint32 baud_ = 115200;
	bool open_ = false, opening_ = false;
};

// What a check needs of a transport and its frozen header does not say.
struct SerialSeam {
	// To give it ports that are not the computer's.
	static SerialLink& link(SerialTransport& transport) noexcept;
	// How long finding out what the device is may take in all.
	static int discoveryMs(qint32 baud) noexcept;
};
} // namespace telemetry::integration::qt
#endif
