/*
 * @file TcpLink.hpp
 * @brief A Link over one QTcpSocket, read on a thread of its own.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * The socket lives on a reader thread, which takes bytes as they arrive -
 * however long the owner's thread is busy - and stamps each piece with its
 * arrival (steadyNowNs()). The transport reads and writes device() on the
 * owner's thread as before: the pieces in order, and lastArrivalNs() says
 * when the piece its last read ended in arrived, so a reply is timed by its
 * bytes and not by when the owner got round to them (PL-2 b). Writes go to
 * the reader thread; bytesWritten() follows when the socket wrote them.
 *
 * The reader holds at most readBufferBytes not yet read by the transport and
 * takes no more until the transport reads: the bound the socket's own read
 * buffer gave before. close() drops everything at once; whatever the reader
 * still reports from before is dropped by its generation.
 */
#ifndef TELEMETRY_INTEGRATION_QT_TCP_LINK_HPP
#define TELEMETRY_INTEGRATION_QT_TCP_LINK_HPP
#pragma once

#include <integration/qt/Link.hpp>
#include <QtCore/QByteArray>
#include <QtCore/QIODevice>
#include <QtCore/QThread>
#include <atomic>
#include <deque>
#include <functional>

namespace telemetry::integration::qt {
class TcpLinkReader;

namespace detail {
// The owner's release of bytes it has read from the unread count; true when the
// reader had stopped at its bound before this release and must be told to take
// the rest. One atomic step: the count before the subtraction is the answer, so a
// reader that fills to the bound while the owner is releasing is never missed.
inline bool releaseUnread(std::atomic<qint64>& unread, qint64 bound, qint64 bytes) noexcept
{
	const auto before = unread.fetch_sub(bytes);
	return bound > 0 && before >= bound;
}
} // namespace detail

// The owner thread's side of the socket: the pieces the reader received, in
// order, each with its arrival, and the writes handed to the reader.
class TcpLinkDevice final : public QIODevice {
public:
	explicit TcpLinkDevice(QObject* parent = nullptr);
	~TcpLinkDevice() override;
	bool isSequential() const override;
	qint64 bytesAvailable() const override;
	qint64 bytesToWrite() const override;
	// When the piece the last read ended in arrived; 0 before any.
	qint64 lastArrivalNs() const noexcept;

private:
	friend class TcpLink;
	friend class TcpLinkReader;
	qint64 readData(char* data, qint64 maxSize) override;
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
	qint64 available_ = 0, toWrite_ = 0, lastArrival_ = 0;
	// Set by the link: hands a write to the reader, reports bytes read.
	std::function<void(QByteArray)> write_;
	std::function<void(qint64)> consumed_;
};

class TcpLink final : public Link {
	Q_OBJECT
public:
	// readBufferBytes bounds what the reader holds unread; zero leaves it unbounded.
	explicit TcpLink(qint64 readBufferBytes, QObject* parent = nullptr);
	~TcpLink() override;
	void setTarget(const QString& host, quint16 port);
	QIODevice& device() noexcept override;
	void open() override;
	void close() override;
	bool quiescent() const noexcept override;
	QString peer() const override;
	qint64 lastArrivalNs() const noexcept override;

private:
	friend class TcpLinkReader;
	TcpLinkDevice device_;
	QThread thread_;
	TcpLinkReader* reader_ = nullptr;
	QString host_, peer_;
	quint16 port_ = 0;
	quint64 generation_ = 0;
	bool open_ = false, opening_ = false;
};
} // namespace telemetry::integration::qt
#endif
