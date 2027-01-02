/*
 * As much of a web server as this example needs, on Qt Network: files, and WebSockets that carry
 * whole binary messages, each with a device of its own behind it. A firmware has this from its web
 * server, Mongoose for one: what stays is a Device for each WebSocket, and its two calls.
 *
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
#ifndef TELEMETRY_EXAMPLES_WEB_WATCH_WEB_SOCKET_HPP
#define TELEMETRY_EXAMPLES_WEB_WATCH_WEB_SOCKET_HPP
#pragma once

#include <integration/tcp/Framing.hpp>

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QTimer>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>

namespace web_watch {
// What is behind one WebSocket, with the calls of Page.hpp.
class Device {
public:
	using CanSend = std::function<bool()>;
	using Send = std::function<void(std::span<const std::byte>)>;
	virtual ~Device() = default;
	virtual telemetry::integration::tcp::Status came(std::span<const std::byte> message) = 0;
	virtual void turn(std::uint32_t nowMs, const CanSend& canSend, const Send& send) = 0;
};

using MakeDevice = std::function<std::unique_ptr<Device>()>;

class Connection : public QObject {
public:
	Connection(QTcpSocket* socket, const QStringList& roots, const MakeDevice& make,
	           const QElapsedTimer& clock)
	    : QObject(socket), socket_(*socket), roots_(roots), make_(make), clock_(clock)
	{
		connect(socket, &QTcpSocket::readyRead, this, [this] {
			bytes_ += socket_.readAll();
			turn();
		});
		connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
	}

	// Every few milliseconds, and as bytes come: what goes, and message after message what came.
	void turn()
	{
		do {
			if (device_)
				device_->turn(
				    static_cast<std::uint32_t>(clock_.elapsed()),
				    [this] {
					    return socket_.bytesToWrite() == 0;
				    },
				    [this](std::span<const std::byte> out) {
					    write(2,
					          {reinterpret_cast<const char*>(out.data()), qsizetype(out.size())});
				    });
		} while (device_ ? message() : request());
	}

private:
	// ---- HTTP: a file, or the change to a WebSocket ----
	bool request()
	{
		const auto end = bytes_.indexOf("\r\n\r\n");
		if (end < 0)
			return false;
		const auto lines = bytes_.first(end).split('\n');
		bytes_.remove(0, end + 4);
		QByteArray key;
		for (const auto& line : lines)
			if (line.toLower().startsWith("sec-websocket-key:"))
				key = line.sliced(18).trimmed();
		if (!key.isEmpty()) {
			const auto accept =
			    QCryptographicHash::hash(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11",
			                             QCryptographicHash::Sha1)
			        .toBase64();
			socket_.write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
			              "Connection: Upgrade\r\nSec-WebSocket-Accept: " +
			              accept + "\r\n\r\n");
			device_ = make_();
			return true;
		}
		const auto words = lines.front().split(' ');
		auto path =
		    QString::fromUtf8(words.size() > 1 ? words[1] : QByteArray("/")).section(u'?', 0, 0);
		if (path == QStringLiteral("/"))
			path = QStringLiteral("/index.html");
		for (const auto& root : roots_) {
			// Of the SDK's folder its JavaScript, and nothing else.
			if (&root != &roots_.front() && !path.startsWith(QStringLiteral("/web/")) &&
			    !path.startsWith(QStringLiteral("/lib/client/web/")))
				continue;
			const auto name = QDir::cleanPath(root + path);
			QFile file(name);
			if (!name.startsWith(root + u'/') || !file.open(QIODevice::ReadOnly))
				continue;
			const auto type = QFileInfo(name).suffix() == QStringLiteral("html")
			                      ? "text/html"
			                      : "text/javascript";
			const auto body = file.readAll();
			socket_.write("HTTP/1.1 200 OK\r\nContent-Type: " + QByteArray(type) +
			              "; charset=utf-8\r\nCache-Control: no-store\r\nContent-Length: " +
			              QByteArray::number(body.size()) + "\r\n\r\n" + body);
			return true;
		}
		socket_.write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
		return true;
	}

	// ---- One message of a browser: whole, and masked as the standard has it ----
	bool message()
	{
		const auto at = [this](qsizetype i) {
			return static_cast<quint8>(bytes_[i]);
		};
		if (bytes_.size() < 6)
			return false;
		qsizetype size = at(1) & 127, head = 2;
		if (size == 126) {
			size = at(2) << 8 | at(3);
			head = 4;
		} else if (size == 127) { // 64 KiB and more: not for a device
			socket_.disconnectFromHost();
			return false;
		}
		if (bytes_.size() < head + 4 + size)
			return false;
		const int code = at(0) & 15;
		QByteArray body = bytes_.sliced(head + 4, size);
		for (qsizetype i = 0; i < size; ++i)
			body[i] = static_cast<char>(body[i] ^ bytes_[head + i % 4]);
		using telemetry::integration::tcp::Status;
		auto took = Status::Ready;
		if (code == 2)
			took =
			    device_->came(std::as_bytes(std::span(body.constData(), std::size_t(body.size()))));
		if (took == Status::Blocked)
			return false; // it stays here until an answer has gone
		bytes_.remove(0, head + 4 + size);
		if (took != Status::Ready) {
			socket_.disconnectFromHost();
			return false;
		}
		if (code == 8) {
			write(8, body.first(qMin<qsizetype>(body.size(), 2)));
			socket_.disconnectFromHost();
			return false;
		}
		if (code == 9)
			write(10, body);
		return true;
	}

	void write(int code, QByteArrayView body)
	{
		QByteArray head(1, static_cast<char>(0x80 | code));
		if (body.size() < 126) {
			head += static_cast<char>(body.size());
		} else {
			head += char(126);
			head += static_cast<char>(body.size() >> 8);
			head += static_cast<char>(body.size());
		}
		socket_.write(head);
		socket_.write(body.data(), body.size());
	}

	QTcpSocket& socket_;
	const QStringList& roots_;
	const MakeDevice& make_;
	const QElapsedTimer& clock_;
	QByteArray bytes_;
	std::unique_ptr<Device> device_;
};

// For this computer only. Files are looked for in the folders given, in their order.
class Server : public QTcpServer {
public:
	Server(QStringList roots, MakeDevice make) : roots_(std::move(roots)), make_(std::move(make))
	{
		clock_.start();
		connect(this, &QTcpServer::newConnection, this, [this] {
			auto* socket = nextPendingConnection();
			auto* connection = new Connection(socket, roots_, make_, clock_);
			connect(&turn_, &QTimer::timeout, connection, &Connection::turn);
		});
		turn_.start(5);
	}

private:
	QStringList roots_;
	MakeDevice make_;
	QElapsedTimer clock_;
	QTimer turn_;
};
} // namespace web_watch
#endif
