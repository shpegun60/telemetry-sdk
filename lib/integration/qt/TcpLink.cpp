/*
 * @file TcpLink.cpp
 * @brief A Link over one QTcpSocket, read on a thread of its own.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 */
#include <integration/qt/DeviceTransport.hpp>
#include <integration/qt/TcpLink.hpp>
#include <QtNetwork/QTcpSocket>
#include <algorithm>
#include <atomic>

namespace telemetry::integration::qt {
// Everything here runs on the reader thread, but for unread, which the
// owner's thread lowers as the transport reads.
class TcpLinkReader final : public QObject {
public:
	TcpLinkReader(qint64 bound, TcpLink* owner)
	    : socket(new QTcpSocket(this)), bound(bound), owner(owner)
	{
		socket->setReadBufferSize(bound);
		QObject::connect(socket, &QTcpSocket::connected, this, [this] {
			// A request is one write here, sent at once: no wait for the ACK of
			// the one before (Nagle), which a reader on its own thread would meet
			// whenever a request's pieces reach it in two turns.
			socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
			const auto peer = socket->peerAddress().toString();
			post([peer](TcpLink& link, quint64) {
				link.peer_ = peer;
				link.opening_ = false;
				link.open_ = true;
				Q_EMIT link.opened();
			});
		});
		QObject::connect(socket, &QTcpSocket::readyRead, this, [this] {
			take(steadyNowNs());
		});
		QObject::connect(socket, &QTcpSocket::bytesWritten, this, [this](qint64 bytes) {
			post([bytes](TcpLink& link, quint64) {
				link.device_.written(bytes);
			});
		});
		// Qt reports a peer's close as an error first and a disconnection second;
		// both reach the transport in that order, which closes on the first.
		QObject::connect(socket, &QTcpSocket::disconnected, this, [this] {
			lost(QStringLiteral("TCP peer disconnected"));
		});
		QObject::connect(socket, &QTcpSocket::errorOccurred, this,
		                 [this](QAbstractSocket::SocketError error) {
			                 lost(!heard && error == QAbstractSocket::RemoteHostClosedError
			                          ? closedUnheard()
			                          : socket->errorString());
		                 });
	}

	void connectTo(const QString& host, quint16 port, quint64 to)
	{
		generation = to;
		socket->abort();
		unread = 0;
		heard = false;
		outgoing.clear();
		socket->connectToHost(host, port);
	}

	void abort(quint64 to)
	{
		generation = to;
		socket->abort();
		unread = 0;
		outgoing.clear();
	}

	// The transport writes a request in pieces (as small as one byte); they
	// reach the socket as one write once every piece already sent here is in,
	// as the socket's own buffer gathered them on the owner's thread before.
	// One small write per piece would meet Nagle and a delayed ACK: 40 ms an
	// exchange on Linux.
	void write(const QByteArray& bytes, quint64 from)
	{
		if (from != generation)
			return;
		const bool first = outgoing.isEmpty();
		outgoing += bytes;
		if (first)
			QMetaObject::invokeMethod(
			    this,
			    [this, from] {
				    if (from == generation && !outgoing.isEmpty())
					    (void)socket->write(outgoing);
				    outgoing.clear();
			    },
			    Qt::QueuedConnection);
	}

	// Takes what has arrived, as far as the bound allows; the rest waits in the
	// socket until the transport reads.
	void take(qint64 arrivalNs)
	{
		while (socket->bytesAvailable() > 0) {
			const auto room = bound > 0 ? bound - unread.load() : socket->bytesAvailable();
			if (room <= 0)
				return;
			const auto bytes = socket->read(std::min(room, socket->bytesAvailable()));
			if (bytes.isEmpty())
				return;
			heard = true;
			unread += bytes.size();
			post([bytes, arrivalNs](TcpLink& link, quint64) {
				link.device_.receive(bytes, arrivalNs);
			});
		}
	}

	QTcpSocket* socket;
	QByteArray outgoing;
	const qint64 bound;
	std::atomic<qint64> unread{0};
	// Whether a byte has come on this connection.
	bool heard = false;

private:
	// The far end took the connection and closed it without a word. That is how a
	// device that serves another program answers (DeviceListener does), and from
	// here nothing tells it from the rest that the words name.
	static QString closedUnheard()
	{
		return QStringLiteral(
		    "Another program is using this device, it seems: the device closed the connection "
		    "before any answer. Disconnect that program and connect again. If there is none, the "
		    "device may be restarting or still hold an earlier connection, or this port is not a "
		    "Telemetry device's.");
	}

	void lost(const QString& reason)
	{
		post([reason](TcpLink& link, quint64) {
			link.open_ = link.opening_ = false;
			Q_EMIT link.lost(reason);
		});
	}

	// Runs on the owner's thread, unless the link moved on since.
	template<class F>
	void post(F&& what)
	{
		QMetaObject::invokeMethod(
		    owner,
		    [owner = owner, from = generation, what = std::forward<F>(what)]() {
			    if (owner->generation_ == from)
				    what(*owner, from);
		    },
		    Qt::QueuedConnection);
	}

	TcpLink* owner;
	quint64 generation = 0;
};

TcpLinkDevice::TcpLinkDevice(QObject* parent) : QIODevice(parent)
{
	QIODevice::open(QIODevice::ReadWrite | QIODevice::Unbuffered);
}

TcpLinkDevice::~TcpLinkDevice() = default;

bool TcpLinkDevice::isSequential() const
{
	return true;
}

qint64 TcpLinkDevice::bytesAvailable() const
{
	return available_ + QIODevice::bytesAvailable();
}

qint64 TcpLinkDevice::bytesToWrite() const
{
	return toWrite_;
}

qint64 TcpLinkDevice::lastArrivalNs() const noexcept
{
	return lastArrival_;
}

qint64 TcpLinkDevice::readData(char* data, qint64 maxSize)
{
	qint64 done = 0;
	while (done < maxSize && !pieces_.empty()) {
		auto& piece = pieces_.front();
		const auto count = std::min<qint64>(maxSize - done, piece.bytes.size() - piece.offset);
		std::copy_n(piece.bytes.constData() + piece.offset, count, data + done);
		piece.offset += count;
		done += count;
		lastArrival_ = piece.arrivalNs;
		if (piece.offset == piece.bytes.size())
			pieces_.pop_front();
	}
	available_ -= done;
	if (done > 0 && consumed_)
		consumed_(done);
	return done;
}

qint64 TcpLinkDevice::writeData(const char* data, qint64 size)
{
	if (size <= 0)
		return 0;
	toWrite_ += size;
	if (write_)
		write_(QByteArray(data, size));
	return size;
}

void TcpLinkDevice::receive(const QByteArray& bytes, qint64 arrivalNs)
{
	pieces_.push_back({bytes, arrivalNs, 0});
	available_ += bytes.size();
	Q_EMIT readyRead();
}

void TcpLinkDevice::written(qint64 bytes)
{
	toWrite_ = std::max<qint64>(0, toWrite_ - bytes);
	Q_EMIT bytesWritten(bytes);
}

void TcpLinkDevice::clear()
{
	pieces_.clear();
	available_ = toWrite_ = 0;
}

TcpLink::TcpLink(qint64 readBufferBytes, QObject* parent)
    : Link(parent), reader_(new TcpLinkReader(readBufferBytes, this))
{
	reader_->moveToThread(&thread_);
	QObject::connect(&thread_, &QThread::finished, reader_, &QObject::deleteLater);
	thread_.setObjectName(QStringLiteral("TcpLink reader"));
	thread_.start();
	device_.write_ = [this](QByteArray bytes) {
		QMetaObject::invokeMethod(
		    reader_,
		    [reader = reader_, bytes = std::move(bytes), from = generation_] {
			    reader->write(bytes, from);
		    },
		    Qt::QueuedConnection);
	};
	device_.consumed_ = [this](qint64 bytes) {
		auto* reader = reader_;
		const bool wasFull = detail::releaseUnread(reader->unread, reader->bound, bytes);
		// The reader stopped at its bound: it takes the rest now there is room.
		if (wasFull)
			QMetaObject::invokeMethod(
			    reader,
			    [reader] {
				    reader->take(steadyNowNs());
			    },
			    Qt::QueuedConnection);
	};
}

TcpLink::~TcpLink()
{
	++generation_;
	QMetaObject::invokeMethod(
	    reader_,
	    [reader = reader_] {
		    QObject::disconnect(reader->socket, nullptr, reader, nullptr);
		    reader->socket->abort();
	    },
	    Qt::BlockingQueuedConnection);
	thread_.quit();
	thread_.wait();
}

void TcpLink::setTarget(const QString& host, quint16 port)
{
	host_ = host;
	port_ = port;
}

QIODevice& TcpLink::device() noexcept
{
	return device_;
}

void TcpLink::open()
{
	const auto to = ++generation_;
	device_.clear();
	open_ = false;
	opening_ = true;
	peer_.clear();
	QMetaObject::invokeMethod(
	    reader_,
	    [reader = reader_, host = host_, port = port_, to] {
		    reader->connectTo(host, port, to);
	    },
	    Qt::QueuedConnection);
}

void TcpLink::close()
{
	const auto to = ++generation_;
	device_.clear();
	open_ = opening_ = false;
	QMetaObject::invokeMethod(
	    reader_,
	    [reader = reader_, to] {
		    reader->abort(to);
	    },
	    Qt::QueuedConnection);
}

bool TcpLink::quiescent() const noexcept
{
	return !open_ && !opening_ && device_.bytesToWrite() == 0;
}

QString TcpLink::peer() const
{
	return peer_;
}

qint64 TcpLink::lastArrivalNs() const noexcept
{
	return device_.lastArrivalNs();
}
} // namespace telemetry::integration::qt
