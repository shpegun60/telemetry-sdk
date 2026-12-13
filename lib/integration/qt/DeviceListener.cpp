/*
 * @file DeviceListener.cpp
 * @brief The socket side of a device served from a computer.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 */
#include <integration/qt/DeviceListener.hpp>

#include <QtCore/QByteArray>
#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <algorithm>
#include <utility>

namespace telemetry::integration::qt {

struct DeviceListener::Impl {
	// What is held of a client's bytes not yet taken by the server, here and
	// in the socket; the rest waits in the network.
	static constexpr qsizetype heldBytes = 16 * 1024;

	DeviceListener& owner;
	const Port port;
	QTcpServer listener;
	QPointer<QTcpSocket> socket;
	QTimer timer;
	QElapsedTimer clock;
	QByteArray pending;
	bool pumping = false, again = false;
	// The server is running the Model's functions: a request's, or the getters
	// of a push.
	bool inside = false;
	// The socket was still writing its last frame at the timer's last tick.
	bool late = false;
	// Why the connection ends, when that came while it did.
	QString ended;

	Impl(DeviceListener& target, Port served) : owner(target), port(served)
	{
		clock.start();
		timer.setTimerType(Qt::PreciseTimer);
		timer.setInterval(defaultPollMs);
		QObject::connect(&timer, &QTimer::timeout, &owner, [this] {
			tick();
		});
		QObject::connect(&listener, &QTcpServer::newConnection, &owner, [this] {
			accept();
		});
	}

	void accept()
	{
		while (auto* candidate = listener.nextPendingConnection()) {
			// A client that left and came back at once may be heard of in the
			// wrong order: what the system knows of the old connection, its
			// end included, is taken before the new one is turned away.
			for (int look = 0; look < 4 && socket && !pumping; ++look)
				if (!socket->waitForReadyRead(0))
					break;
			if (socket) {
				candidate->abort();
				candidate->deleteLater();
				Q_EMIT owner.clientRefused();
				continue;
			}
			socket = candidate;
			candidate->setReadBufferSize(heldBytes);
			candidate->setSocketOption(QAbstractSocket::LowDelayOption, 1);
			// A client whose computer vanished leaves the device free again,
			// once the system's probes go unanswered.
			candidate->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
			pending.clear();
			port.accept(port.server);
			QObject::connect(candidate, &QTcpSocket::readyRead, &owner, [this] {
				pump();
			});
			QObject::connect(candidate, &QTcpSocket::bytesWritten, &owner, [this](qint64) {
				pump();
			});
			QObject::connect(candidate, &QTcpSocket::disconnected, &owner, [this] {
				retire(DeviceListener::tr("The client closed the connection."));
			});
			timer.start();
			Q_EMIT owner.clientConnected();
			// Its first bytes may have come before the signals were connected,
			// and it may have left already.
			if (socket == candidate && candidate->state() != QAbstractSocket::ConnectedState)
				retire(DeviceListener::tr("The client closed the connection."));
			else
				pump();
		}
	}

	// The connection is over; nothing of it stays. While the server is inside
	// the Model's functions - one may run an event loop, or end the connection
	// itself - it ends right after.
	void retire(const QString& reason)
	{
		if (!socket)
			return;
		if (inside) {
			if (ended.isEmpty())
				ended = reason;
			return;
		}
		auto* old = socket.data();
		socket.clear();
		QObject::disconnect(old, nullptr, &owner, nullptr);
		old->abort();
		old->deleteLater();
		timer.stop();
		late = false;
		pending.clear();
		port.close(port.server);
		Q_EMIT owner.clientDisconnected(reason);
	}

	// A call into the server that may run the Model's functions; false when
	// the connection ended meanwhile.
	template<class Call>
	bool enter(Call&& call)
	{
		inside = true;
		call();
		inside = false;
		if (ended.isEmpty())
			return true;
		retire(std::exchange(ended, {}));
		return false;
	}

	// A frame not written in a whole interval is one the client does not keep
	// up with: the server is told, and skips a push falling due. Not sooner: a
	// push that merely met a reply on its way would be skipped for nothing.
	void tick()
	{
		if (socket && !pumping && socket->bytesToWrite() != 0 && std::exchange(late, true)) {
			pumping = true;
			(void)enter([this] {
				(void)port.outgoing(port.server, static_cast<std::uint32_t>(clock.elapsed()),
				                    false);
			});
			pumping = false;
		}
		pump();
	}

	// Gives the socket the next frame, when it has written the last one whole:
	// the reply first, else a push that is due. True when a frame went.
	bool send()
	{
		if (socket->bytesToWrite() != 0)
			return false;
		late = false;
		std::span<const std::byte> out;
		if (!enter([&] {
			    out = port.outgoing(port.server, static_cast<std::uint32_t>(clock.elapsed()), true);
		    }))
			return false;
		if (out.empty())
			return false;
		// The socket takes a copy of the whole frame or fails.
		const auto size = static_cast<qint64>(out.size());
		const bool taken = socket->write(reinterpret_cast<const char*>(out.data()), size) == size;
		port.sent(port.server);
		if (!taken)
			retire(DeviceListener::tr("The connection failed: %1").arg(socket->errorString()));
		return taken;
	}

	// Serves what can be served now. A signal's handler, or a Model's function
	// that runs an event loop, may come back here: it is served after.
	void pump()
	{
		if (pumping) {
			again = true;
			return;
		}
		pumping = true;
		do {
			again = false;
			while (socket && serve()) {
			}
		} while (again);
		pumping = false;
	}

	// One step: a frame sent or a request taken. False when there is nothing
	// more to do until the network or the timer says so.
	bool serve()
	{
		if (port.closed(port.server)) {
			retire(DeviceListener::tr("The device ended the connection."));
			return false;
		}
		if (send())
			return true;
		if (!socket)
			return false;
		if (pending.size() < heldBytes && socket->bytesAvailable() > 0)
			pending += socket->read(heldBytes - pending.size());
		if (pending.isEmpty())
			return false;
		tcp::FeedResult fed;
		if (!enter([&] {
			    fed = port.receive(port.server,
			                       {reinterpret_cast<const std::byte*>(pending.constData()),
			                        static_cast<std::size_t>(pending.size())});
		    }))
			return false;
		const auto taken = std::min(static_cast<qsizetype>(fed.consumed), pending.size());
		pending.remove(0, taken);
		switch (fed.status) {
			case tcp::Status::Ready:
				return true;
			case tcp::Status::NeedMore:
				return taken > 0 && (!pending.isEmpty() || socket->bytesAvailable() > 0);
			case tcp::Status::Blocked:
				// A reply waits for the socket; bytesWritten() comes back here.
				return false;
			default:
				retire(DeviceListener::tr("The client sent bytes that are no request."));
				return false;
		}
	}
};

DeviceListener::DeviceListener(Port port, QObject* parent)
    : QObject(parent), d(std::make_unique<Impl>(*this, port))
{}

DeviceListener::~DeviceListener()
{
	// No signal from an object going away.
	if (auto* socket = d->socket.data()) {
		QObject::disconnect(socket, nullptr, this, nullptr);
		d->socket.clear();
		d->port.close(d->port.server);
		socket->abort();
	}
}

bool DeviceListener::listen(quint16 port, const QHostAddress& address)
{
	if (d->listener.isListening())
		return false;
	return d->listener.listen(address, port);
}

void DeviceListener::close()
{
	d->listener.close();
	d->retire(tr("The device stopped serving."));
}

bool DeviceListener::listening() const
{
	return d->listener.isListening();
}

quint16 DeviceListener::port() const
{
	return d->listener.serverPort();
}

QString DeviceListener::errorString() const
{
	return d->listener.errorString();
}

bool DeviceListener::connected() const
{
	return !d->socket.isNull();
}

void DeviceListener::disconnectClient()
{
	d->retire(tr("The device ended the connection."));
}

void DeviceListener::setPollInterval(int milliseconds)
{
	d->timer.setInterval(std::max(1, milliseconds));
}

void DeviceListener::poll()
{
	d->pump();
}

} // namespace telemetry::integration::qt
