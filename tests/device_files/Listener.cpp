// A device served from a computer (qt::DeviceListener): what a client's bytes
// and a slow or leaving client may do to it. One server behind a real port -
// the DeviceServer a firmware uses, and a scripted one that records how it is
// asked: requests in pieces and several at once, the reply before the push, a
// client that does not read, a second client, a client after a client, bytes
// that are no request, a connection ended while a request runs. MIT.
#include <integration/qt/DeviceListener.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Wire.hpp>
#include <telemetry/Telemetry.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <vector>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;

namespace {
unsigned checks = 0;
const char* journey = "";

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Listener check %u failed at line %d, in %s\n", checks, line, journey);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

bool await(const std::function<bool()>& done, int milliseconds = 10000)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return done();
}

void pass(int milliseconds)
{
	(void)await(
	    [] {
		    return false;
	    },
	    milliseconds);
}

// A client the device has taken; with served false, one it may turn away at
// once - sooner than a look at its state would see it connected.
std::unique_ptr<QTcpSocket> connectTo(const qt::DeviceListener& listener, bool served = true)
{
	auto socket = std::make_unique<QTcpSocket>();
	bool connected = false;
	QObject::connect(socket.get(), &QTcpSocket::connected, socket.get(), [&] {
		connected = true;
	});
	socket->connectToHost(QHostAddress::LocalHost, listener.port());
	CHECK(await([&] {
		return connected && (!served || listener.connected());
	}));
	QObject::disconnect(socket.get(), &QTcpSocket::connected, nullptr, nullptr);
	return socket;
}

// A server that takes "r" as a request whose reply is "R" and its number, and
// pushes "P" when a test says one is due; "x" is no request. It keeps every
// rule DeviceListener must keep, and fails the test that breaks one.
struct Scripted {
	std::deque<QByteArray> replies;
	QByteArray out;
	unsigned accepts = 0, closes = 0, requests = 0, pushesDue = 0, pushesMade = 0,
	         pushesSkipped = 0;
	qsizetype pushBytes = 1;
	bool isClosed = true, inside = false;
	std::function<void()> running; // what a Model's function does
	std::function<void()> reading; // what a getter does while a push is made

	void accept()
	{
		CHECK(!inside);
		++accepts;
		isClosed = false;
		replies.clear();
		out.clear();
	}

	tcp::FeedResult receive(std::span<const std::byte> bytes)
	{
		CHECK(!isClosed && !bytes.empty() && !inside);
		if (!replies.empty() || !out.isEmpty())
			return {tcp::Status::Blocked, 0};
		// "r" ends a request; anything else but "x" is a part of one.
		for (std::size_t at = 0; at < bytes.size(); ++at) {
			if (bytes[at] == std::byte{'x'})
				return {tcp::Status::Invalid, at};
			if (bytes[at] == std::byte{'r'}) {
				inside = true;
				if (running)
					running();
				inside = false;
				replies.push_back("R" + QByteArray::number(++requests));
				return {tcp::Status::Ready, at + 1};
			}
		}
		return {tcp::Status::NeedMore, bytes.size()};
	}

	std::span<const std::byte> outgoing(std::uint32_t, bool writable)
	{
		CHECK(!isClosed && !inside);
		if (out.isEmpty() && replies.empty() && pushesDue > 0) {
			--pushesDue;
			inside = true;
			if (reading)
				reading();
			inside = false;
			if (!writable) {
				++pushesSkipped;
				return {};
			}
			++pushesMade;
			out = QByteArray(pushBytes, 'P');
		} else if (out.isEmpty() && !replies.empty() && writable) {
			out = replies.front();
			replies.pop_front();
		}
		if (!writable)
			return {};
		return {reinterpret_cast<const std::byte*>(out.constData()),
		        static_cast<std::size_t>(out.size())};
	}

	void sent()
	{
		CHECK(!out.isEmpty());
		// What was sent is not kept: the listener may not look at it again.
		out.clear();
	}

	void close()
	{
		CHECK(!inside);
		++closes;
		isClosed = true;
	}

	bool closed() const
	{
		return isClosed;
	}
};

static_assert(qt::ServesDevice<Scripted>);

// What the listener said, in order.
struct Heard {
	unsigned connected = 0, refused = 0;
	QStringList reasons;

	explicit Heard(qt::DeviceListener& listener)
	{
		QObject::connect(&listener, &qt::DeviceListener::clientConnected, &listener, [this] {
			++connected;
		});
		QObject::connect(&listener, &qt::DeviceListener::clientRefused, &listener, [this] {
			++refused;
		});
		QObject::connect(&listener, &qt::DeviceListener::clientDisconnected, &listener,
		                 [this](const QString& reason) {
			                 reasons << reason;
		                 });
	}
};

QByteArray take(QTcpSocket& socket, qsizetype size)
{
	QByteArray got;
	(void)await([&] {
		got += socket.readAll();
		return got.size() >= size;
	});
	return got;
}

void ports()
{
	journey = "ports";
	Scripted server;
	qt::DeviceListener listener{server};
	CHECK(!listener.listening() && !listener.connected() && listener.port() == 0);
	CHECK(listener.listen() && listener.listening() && listener.port() != 0);
	// Open already: not opened again.
	CHECK(!listener.listen());
	// The port is taken: said, not served.
	Scripted other;
	qt::DeviceListener second{other};
	CHECK(!second.listen(listener.port()) && !second.listening() &&
	      !second.errorString().isEmpty());
	// Closed, and open again.
	const auto port = listener.port();
	listener.close();
	CHECK(!listener.listening() && second.listen(port) && second.port() == port);
	CHECK(server.accepts == 0 && server.closes == 0);
}

// A request in pieces, and several in one write: each answered once, in order.
void pieces()
{
	journey = "pieces";
	Scripted server;
	qt::DeviceListener listener{server};
	const Heard heard{listener};
	CHECK(listener.listen());
	const auto client = connectTo(listener);
	CHECK(await([&] {
		      return listener.connected();
	      }) &&
	      heard.connected == 1 && server.accepts == 1);
	for (const char byte : {'a', 'b', 'c'}) {
		client->write(&byte, 1);
		client->flush();
		pass(15);
	}
	CHECK(client->bytesAvailable() == 0 && server.requests == 0);
	client->write("r");
	CHECK(take(*client, 2) == "R1");
	client->write("rarrbbr");
	CHECK(take(*client, 8) == "R2R3R4R5");
	// Far more than the listener holds of a client's bytes: 200 KB of requests.
	QByteArray many, expected;
	for (int n = 6; n < 206; ++n) {
		many += QByteArray(1000, 'a') + "r";
		expected += "R" + QByteArray::number(n);
	}
	client->write(many);
	CHECK(take(*client, expected.size()) == expected && server.requests == 205);
}

// The reply goes first, and a push that is due follows without a request.
void order()
{
	journey = "order";
	Scripted server;
	qt::DeviceListener listener{server};
	CHECK(listener.listen());
	const auto client = connectTo(listener);
	server.running = [&] {
		server.pushesDue = 1;
	};
	client->write("r");
	CHECK(take(*client, 3) == "R1P");
	server.running = nullptr;
	server.pushesDue = 1;
	CHECK(take(*client, 1) == "P");
	// poll() asks at once, with the timer far off.
	listener.setPollInterval(60000);
	server.pushesDue = 1;
	listener.poll();
	CHECK(server.pushesMade == 3 && take(*client, 1) == "P");
}

// A client that does not read: frames stop going to it, pushes are skipped,
// requests wait; once it reads, everything sent comes whole and in order. How
// many frames go before is the system's: Windows takes a whole 4 MB frame into
// its own buffer.
void slow()
{
	journey = "slow";
	Scripted server;
	server.pushBytes = 4 * 1024 * 1024;
	qt::DeviceListener listener{server};
	const Heard heard{listener};
	CHECK(listener.listen());
	const auto client = connectTo(listener);
	client->setReadBufferSize(4096);
	CHECK(await([&] {
		return listener.connected();
	}));
	server.pushesDue = 1;
	CHECK(await([&] {
		return server.pushesMade == 1;
	}));
	server.pushesDue = 20;
	CHECK(await([&] {
		return server.pushesDue == 0;
	}));
	const auto made = server.pushesMade;
	CHECK(made <= 4 && made + server.pushesSkipped == 21 && heard.reasons.isEmpty());
	client->write("rrr");
	pass(50);
	CHECK(server.requests <= 1);
	client->setReadBufferSize(0);
	const auto pushed = server.pushBytes * qsizetype(made);
	const auto got = take(*client, pushed + 6);
	CHECK(got.size() == pushed + 6 && got.endsWith("PR1R2R3") && got.count('P') == pushed);
}

// One client at a time: a second is turned away and the first not touched;
// the next one, after it leaves, starts over.
void oneOwner()
{
	journey = "oneOwner";
	Scripted server;
	qt::DeviceListener listener{server};
	const Heard heard{listener};
	CHECK(listener.listen());
	auto first = connectTo(listener);
	first->write("a"); // half a request, which the next client must not finish
	CHECK(await([&] {
		return listener.connected();
	}));
	const auto second = connectTo(listener, false);
	CHECK(await([&] {
		return second->state() == QAbstractSocket::UnconnectedState;
	}));
	CHECK(heard.refused == 1 && heard.connected == 1 && heard.reasons.isEmpty() &&
	      server.accepts == 1);
	first->write("r");
	CHECK(take(*first, 2) == "R1");
	first->disconnectFromHost();
	CHECK(await([&] {
		return !listener.connected();
	}));
	CHECK(heard.reasons.size() == 1 && server.closes == 1 && server.isClosed &&
	      listener.listening());
	const auto third = connectTo(listener);
	CHECK(await([&] {
		      return listener.connected();
	      }) &&
	      server.accepts == 2 && heard.connected == 2);
	third->write("r");
	CHECK(take(*third, 2) == "R2");
	// The application ends it, and stops serving.
	listener.disconnectClient();
	CHECK(!listener.connected() && listener.listening() && server.closes == 2 &&
	      heard.reasons.size() == 2);
	CHECK(await([&] {
		return third->state() == QAbstractSocket::UnconnectedState;
	}));
	const auto fourth = connectTo(listener);
	CHECK(await([&] {
		return listener.connected();
	}));
	listener.close();
	CHECK(!listener.connected() && !listener.listening() && server.closes == 3);
	CHECK(await([&] {
		return fourth->state() == QAbstractSocket::UnconnectedState;
	}));
}

// A client that leaves and comes back at once: the system may tell of its new
// connection before the end of the old one. It is let in every time.
void comesBack()
{
	journey = "comesBack";
	Scripted server;
	qt::DeviceListener listener{server};
	const Heard heard{listener};
	CHECK(listener.listen());
	for (unsigned round = 1; round <= 50; ++round) {
		auto client = connectTo(listener);
		client->write("r");
		CHECK(take(*client, 2).startsWith("R"));
		if (round % 2)
			client->abort();
		else
			client->close();
		// Made by the system alone: the listener has not run since.
		QTcpSocket next;
		next.connectToHost(QHostAddress::LocalHost, listener.port());
		CHECK(next.waitForConnected(5000));
		next.write("r");
		CHECK(take(next, 2).startsWith("R"));
		next.disconnectFromHost();
		CHECK(await([&] {
			return !listener.connected();
		}));
	}
	CHECK(heard.refused == 0 && heard.connected == 100 && server.accepts == 100 &&
	      server.closes == 100);
}

// Bytes that are no request end the connection, and the device serves on.
void refusal()
{
	journey = "refusal";
	Scripted server;
	qt::DeviceListener listener{server};
	const Heard heard{listener};
	CHECK(listener.listen());
	const auto client = connectTo(listener);
	client->write("rx");
	CHECK(await([&] {
		return client->state() == QAbstractSocket::UnconnectedState;
	}));
	CHECK(!listener.connected() && server.closes == 1 && heard.reasons.size() == 1 &&
	      heard.reasons.first().contains(QStringLiteral("no request")));
	const auto next = connectTo(listener);
	next->write("r");
	CHECK(take(*next, 2) == "R2");
	// The server ended the connection itself.
	server.isClosed = true;
	CHECK(await([&] {
		      return !listener.connected();
	      }) &&
	      heard.reasons.size() == 2);
}

// The connection ends while the server runs a request: from the Model's own
// function, or because the client left while that function ran an event loop.
// The server is closed after the request, never inside it (Scripted checks).
void insideRequest()
{
	journey = "insideRequest";
	Scripted server;
	qt::DeviceListener listener{server};
	const Heard heard{listener};
	CHECK(listener.listen());
	auto client = connectTo(listener);
	server.running = [&] {
		listener.disconnectClient();
		CHECK(listener.connected());
	};
	client->write("rr");
	CHECK(await([&] {
		return !listener.connected();
	}));
	CHECK(server.requests == 1 && server.closes == 1 && heard.reasons.size() == 1);
	client = connectTo(listener);
	CHECK(await([&] {
		return listener.connected();
	}));
	server.running = [&] {
		client->abort();
		pass(50);
	};
	client->write("rr");
	CHECK(await([&] {
		return !listener.connected();
	}));
	CHECK(server.requests == 2 && server.closes == 2 && heard.reasons.size() == 2);
	server.running = nullptr;
	client = connectTo(listener);
	client->write("r");
	CHECK(take(*client, 2) == "R3");
}

// The same while a push is made: its values are read by the Model's getters.
// With a client that does not read, the listener also asks from its timer.
void insidePush()
{
	journey = "insidePush";
	for (const bool slow : {false, true}) {
		Scripted server;
		server.pushBytes = slow ? 16 * 1024 * 1024 : 1;
		qt::DeviceListener listener{server};
		const Heard heard{listener};
		CHECK(listener.listen());
		const auto start = [&] {
			auto client = connectTo(listener);
			if (slow) {
				client->setReadBufferSize(4096);
				server.reading = nullptr;
				const auto skipped = server.pushesSkipped;
				server.pushesDue = 50;
				CHECK(await([&] {
					return server.pushesSkipped > skipped;
				}));
			}
			return client;
		};
		// The getter ends the connection.
		auto client = start();
		server.reading = [&] {
			listener.disconnectClient();
			CHECK(listener.connected());
		};
		server.pushesDue = 1;
		CHECK(await([&] {
			return !listener.connected();
		}));
		CHECK(server.closes == 1 && heard.reasons.size() == 1);
		// The client leaves while the getter runs an event loop.
		client = start();
		server.reading = [&] {
			client->abort();
			pass(50);
		};
		server.pushesDue = 1;
		CHECK(await([&] {
			return !listener.connected();
		}));
		CHECK(server.closes == 2 && heard.reasons.size() == 2);
		// And the device serves on.
		server.reading = nullptr;
		server.pushesDue = 0;
		server.pushBytes = 1;
		client = connectTo(listener);
		client->write("r");
		CHECK(take(*client, 2).startsWith("R"));
	}
}

// Gone with a client connected: the client is let go, the server closed.
void gone()
{
	journey = "gone";
	Scripted server;
	std::unique_ptr<QTcpSocket> client;
	{
		qt::DeviceListener listener{server};
		CHECK(listener.listen());
		client = connectTo(listener);
		CHECK(await([&] {
			return listener.connected();
		}));
	}
	CHECK(server.closes == 1);
	CHECK(await([&] {
		return client->state() == QAbstractSocket::UnconnectedState;
	}));
}

std::uint32_t value = 42;
constexpr telemetry::Model model{telemetry::group("test", telemetry::field("Value", value))};

// The DeviceServer itself, its discovery sent a byte at a time and then twice
// in one write: the same replies, whole, in order.
void device()
{
	journey = "device";
	static tcp::DeviceServer<model> server{};
	qt::DeviceListener listener{server};
	CHECK(listener.listen());
	const auto client = connectTo(listener);
	// LIST from the first file: the operation, then zeros.
	QByteArray request(qsizetype(resource::protocol::wire::listRequestSize), '\0');
	request[0] = char(resource::protocol::Op::List);
	for (const char byte : request) {
		client->write(&byte, 1);
		client->flush();
		pass(2);
	}
	CHECK(await([&] {
		return client->bytesAvailable() > 0;
	}));
	pass(30);
	const auto one = client->readAll();
	CHECK(one.size() > 8 && one.contains("/telemetry/descriptor.bin"));
	client->write(request + request);
	CHECK(take(*client, 2 * one.size()) == one + one);
	client->write("garbage, not a request at all");
	CHECK(await([&] {
		      return !listener.connected();
	      }) &&
	      server.closed());
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	ports();
	pieces();
	order();
	slow();
	oneOwner();
	comesBack();
	refusal();
	insideRequest();
	insidePush();
	gone();
	device();
	std::printf("Listener: %u checks, 0 failures\n", checks);
	return 0;
}
