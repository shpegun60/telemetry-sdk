/*
 * @file DeviceListener.hpp
 * @brief A device served from a computer: a TCP port for a tcp::DeviceServer, on Qt Network.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * tcp::DeviceServer knows the protocol and owns no socket; a firmware brings
 * its own (lwIP, a UART). On a computer - an emulator, a simulator, a test -
 * this is that part: it listens, accepts, feeds the server what arrives and
 * sends what it gives.
 *
 *   tcp::DeviceServer<model, {.pushFields = 32}> server;
 *   qt::DeviceListener listener{server};
 *   if (!listener.listen(5577))
 *       qWarning() << listener.errorString();
 *
 * One client at a time, as the server has one session and one Workspace: a
 * second connection is closed at once (clientRefused()) and the first is not
 * touched. Each accepted client starts over - server.accept() - with no
 * session, no subscription and no bytes of the one before.
 *
 * A reply goes before a push, and neither is given to the socket while it
 * still has bytes of the last one to write. A client that reads slowly costs
 * one frame of memory: its requests wait in the network, and once a frame is
 * not written in a whole poll interval the server is told: a push that is due
 * waits, and when its whole period passes so, the client sees it missed by the
 * sequence. Bytes that are no request end the connection.
 *
 * The server is borrowed and outlives the listener. It need not be a
 * DeviceServer: anything with the same six calls is served (ServesDevice), so
 * an application may put its own object around one - to count, to delay, to
 * write a trace. Everything runs on the listener's thread; the Model's own
 * functions are called there too. One that ends the connection, or runs an
 * event loop in which the client leaves, finishes first. In a slot of the
 * listener's own signals delete it with deleteLater().
 */
#ifndef TELEMETRY_INTEGRATION_QT_DEVICE_LISTENER_HPP
#define TELEMETRY_INTEGRATION_QT_DEVICE_LISTENER_HPP
#pragma once

#include <integration/tcp/Framing.hpp>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtNetwork/QHostAddress>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace telemetry::integration::qt {

// What DeviceListener serves: the stream side of tcp::DeviceServer.
template<class Server>
concept ServesDevice =
    requires(Server& server, std::span<const std::byte> bytes, std::uint32_t nowMs) {
	    server.accept();
	    { server.receive(bytes) } -> std::convertible_to<tcp::FeedResult>;
	    { server.outgoing(nowMs, true) } -> std::convertible_to<std::span<const std::byte>>;
	    server.sent();
	    server.close();
	    { server.closed() } -> std::convertible_to<bool>;
    };

// Public methods:
// - DeviceListener(): Serve this server, borrowed, once listen() opens a port.
// - listen()/close(): Open a TCP port, this computer's only by default; stop serving.
// - port()/listening()/errorString(): The port in use, whether it is open, and why it is not.
// - connected()/disconnectClient(): The one client, and ending its connection.
// - poll(): Send what the server has to send now, without waiting for the timer.
class DeviceListener final : public QObject {
	Q_OBJECT
public:
	// How often the server is asked for a push that fell due, in milliseconds.
	static constexpr int defaultPollMs = 5;

	template<ServesDevice Server>
	explicit DeviceListener(Server& server, QObject* parent = nullptr)
	    : DeviceListener(portOf(server), parent)
	{}

	~DeviceListener() override;

	// Port 0 takes a free one: port() says which. Another address - any
	// interface's, QHostAddress::Any - lets other computers in: the protocol
	// has no login, so that is the application's decision.
	bool listen(quint16 port = 0, const QHostAddress& address = QHostAddress::LocalHost);
	void close();
	[[nodiscard]] bool listening() const;
	[[nodiscard]] quint16 port() const;
	[[nodiscard]] QString errorString() const;

	[[nodiscard]] bool connected() const;
	void disconnectClient();

	// Before listen(), or between clients.
	void setPollInterval(int milliseconds);
	// For an application that makes a push due itself, or delayed a reply.
	void poll();

Q_SIGNALS:
	void clientConnected();
	// reason is in words: the client left, the application ended it, or what
	// the client sent was no request.
	void clientDisconnected(const QString& reason);
	// A second client came while one was served.
	void clientRefused();

private:
	struct Port {
		void* server;
		void (*accept)(void*);
		tcp::FeedResult (*receive)(void*, std::span<const std::byte>);
		std::span<const std::byte> (*outgoing)(void*, std::uint32_t, bool);
		void (*sent)(void*);
		void (*close)(void*);
		bool (*closed)(void*);
	};

	template<class Server>
	static Port portOf(Server& server) noexcept
	{
		return {std::addressof(server),
		        [](void* at) {
			        static_cast<Server*>(at)->accept();
		        },
		        [](void* at, std::span<const std::byte> bytes) -> tcp::FeedResult {
			        return static_cast<Server*>(at)->receive(bytes);
		        },
		        [](void* at, std::uint32_t nowMs, bool writable) -> std::span<const std::byte> {
			        return static_cast<Server*>(at)->outgoing(nowMs, writable);
		        },
		        [](void* at) {
			        static_cast<Server*>(at)->sent();
		        },
		        [](void* at) {
			        static_cast<Server*>(at)->close();
		        },
		        [](void* at) -> bool {
			        return static_cast<Server*>(at)->closed();
		        }};
	}

	DeviceListener(Port port, QObject* parent);

	struct Impl;
	std::unique_ptr<Impl> d;
};

} // namespace telemetry::integration::qt
#endif
