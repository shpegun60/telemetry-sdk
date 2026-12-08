// A Model served by one DeviceServer over real TCP, the way firmware builds it:
// one object made once, serving connection after connection (accept()), read
// by the Qt ConnectionSession - the application's own file after the
// telemetry's, Field reads, pushes between replies, the subscription ended
// with its connection - and why a Server or a DeviceServer built wrong
// answers nothing (fault()). MIT.
#include <integration/qt/ConnectionSession.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <resource/BytesFile.hpp>
#include <telemetry/Telemetry.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <new>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace en = telemetry::integration::encoded;
namespace sw = telemetry::protocol::encoded::subscribe;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "DeviceServer check %u failed at line %d\n", checks, line);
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

std::uint32_t value = 42;
std::uint16_t count = 7;
constexpr telemetry::Model model{
    telemetry::group("test", telemetry::field("Value", value), telemetry::field("Count", count))};
constexpr auto valueId = telemetry::idOf<model, "test/Value">();

// The application's own file, after the telemetry's.
constexpr std::array<std::byte, 12> eventBytes{std::byte{'b'}, std::byte{'o'},  std::byte{'o'},
                                               std::byte{'t'}, std::byte{','},  std::byte{'o'},
                                               std::byte{'k'}, std::byte{'\n'}, std::byte{'r'},
                                               std::byte{'u'}, std::byte{'n'},  std::byte{'\n'}};
const resource::BytesFile events{eventBytes};

using Served = tcp::DeviceServer<model, {.files = 1, .pushFields = 32}>;

// The device: one DeviceServer made once, a listener, and a loop that sends
// what the server gives - a reply first, else a due push.
struct Device {
	QTcpServer listener;
	QPointer<QTcpSocket> socket;
	QTimer loop;
	QElapsedTimer clock;
	Served server{resource::file("/logs/events.csv", events)};
	QByteArray pending;
	unsigned accepted = 0, pushes = 0, replies = 0;

	Device()
	{
		CHECK(server.fault() == tcp::DeviceServerFault::None);
		CHECK(listener.listen(QHostAddress::LocalHost, 0));
		QObject::connect(&listener, &QTcpServer::newConnection, &listener, [this] {
			auto* candidate = listener.nextPendingConnection();
			if (socket)
				socket->abort();
			socket = candidate;
			pending.clear();
			server.accept();
			// A new connection starts with no session and nothing to send.
			CHECK(!server.closed() && server.session() == 0 &&
			      server.outgoing(static_cast<std::uint32_t>(clock.elapsed())).empty());
			++accepted;
			QObject::connect(candidate, &QTcpSocket::readyRead, &listener, [this] {
				read();
			});
			QObject::connect(candidate, &QTcpSocket::disconnected, &listener, [this] {
				server.close();
			});
		});
		clock.start();
		QObject::connect(&loop, &QTimer::timeout, &listener, [this] {
			flush();
		});
		loop.start(5);
	}

	~Device()
	{
		loop.stop();
		if (socket) {
			QObject::disconnect(socket, nullptr, &listener, nullptr);
			socket->abort();
		}
	}

	bool live() const
	{
		return socket && socket->state() == QAbstractSocket::ConnectedState;
	}

	void flush()
	{
		while (live()) {
			const auto out = server.outgoing(static_cast<std::uint32_t>(clock.elapsed()));
			if (out.empty())
				return;
			// The same bytes come back until sent().
			CHECK(server.outgoing(static_cast<std::uint32_t>(clock.elapsed())).data() ==
			      out.data());
			const bool push =
			    out.size() > 5 && out[5] == std::byte{sw::pushFlags} && out[0] == std::byte{0x54};
			socket->write(reinterpret_cast<const char*>(out.data()),
			              static_cast<qint64>(out.size()));
			server.sent();
			push ? ++pushes : ++replies;
		}
	}

	void read()
	{
		if (!live())
			return;
		pending += socket->readAll();
		while (!pending.isEmpty()) {
			flush();
			const auto fed =
			    server.receive({reinterpret_cast<const std::byte*>(pending.constData()),
			                    static_cast<std::size_t>(pending.size())});
			pending.remove(0, static_cast<qsizetype>(fed.consumed));
			if (fed.status == tcp::Status::NeedMore)
				break;
			CHECK(fed.status == tcp::Status::Ready);
		}
		flush();
	}
};

void connectTo(qt::ConnectionSession& session, quint16 port)
{
	CHECK(session.connectTcpReference(QStringLiteral("127.0.0.1"), port));
	CHECK(await([&] {
		return session.ready() || !session.lastError().isEmpty();
	}));
	CHECK(session.ready());
}

// One connection: the files, a read, pushes, then the host leaves.
void serve(Device& device, unsigned round)
{
	qt::ConnectionSession session;
	connectTo(session, device.listener.serverPort());
	CHECK(device.accepted == round);
	const auto paths = session.discoveredPaths();
	CHECK(paths.size() == 6 && paths[0] == QStringLiteral("/telemetry/descriptor.bin") &&
	      paths[1] == QStringLiteral("/telemetry/session.bin") &&
	      paths[4] == QStringLiteral("/telemetry/subscribe.bin") &&
	      paths[5] == QStringLiteral("/logs/events.csv"));
	CHECK(device.server.session() != 0);

	bool readOk = false;
	CHECK(session.readFieldValue(
	    valueId, [&](const telemetry::integration::dynamic::DynamicResult& result) noexcept {
		    const auto read = result.value.get<std::uint32_t>();
		    readOk = result.operation.succeeded() && read && read.value == value;
	    }));
	CHECK(await([&] {
		return readOk;
	}));

	CHECK(await([&] {
		return session.pushSupported();
	}));
	unsigned taken = 0;
	std::uint32_t last = 0;
	const std::array<std::uint32_t, 1> one{valueId};
	CHECK(
	    session.watch(one, {sw::Mode::Every, 20, 0, 4000}, [&](const en::PushEvent& event, qint64) {
		    for (const auto item : event.items)
			    if (item.id == valueId && item.payload.size() == 4)
				    std::memcpy(&last, item.payload.data(), 4);
		    ++taken;
	    }));
	CHECK(await([&] {
		return taken >= 3 && last == value;
	}));
	CHECK(device.server.push().active());
	++value;
	CHECK(await([&] {
		return last == value;
	}));

	session.disconnect();
	CHECK(await([&] {
		return !device.live() && device.server.closed();
	}));
	// The connection's end took its subscription with it.
	CHECK(!device.server.push().active());
}

void connections()
{
	Device device;
	for (unsigned round = 1; round <= 3; ++round)
		serve(device, round);
	CHECK(device.pushes > 0 && device.replies > 0);
}

// Why a Server or a DeviceServer built wrong answers nothing.
void faults()
{
	alignas(32) static std::array<std::byte, model.maxScratch()> scratch{};
	telemetry::Workspace workspace{scratch};
	const auto packed = std::span<const std::byte>(Served::packedDescriptor);
	const auto fingerprint = Served::descriptor.fingerprint();
	tcp::EncodedProfile profile{packed, fingerprint};
	const auto table = resource::filesystem(profile.systemFiles());
	std::array<std::byte, 512> rx{}, tx{};

	const tcp::Server empty(model.view(), workspace, profile, table.view(), resource::Output{}, tx);
	CHECK(empty.closed() && empty.fault() == tcp::ServerFault::EmptyBuffer);
	const tcp::Server overlap(model.view(), workspace, profile, table.view(), rx,
	                          resource::Output(rx).subspan(100));
	CHECK(overlap.closed() && overlap.fault() == tcp::ServerFault::BuffersOverlap);
	const auto misplaced = resource::filesystem(resource::file("/logs/events.csv", events));
	tcp::Server order(model.view(), workspace, profile, misplaced.view(), rx, tx);
	CHECK(order.closed() && order.fault() == tcp::ServerFault::TableOrder);
	// A fault holds: reset() does not open it again.
	order.reset();
	CHECK(order.closed() && order.fault() == tcp::ServerFault::TableOrder);

	// The profile inside the reply buffer.
	alignas(tcp::EncodedProfile) static std::array<std::byte, sizeof(tcp::EncodedProfile) + 64>
	    inside{};
	auto* placed = new (inside.data()) tcp::EncodedProfile{packed, fingerprint};
	const auto placedTable = resource::filesystem(placed->systemFiles());
	const tcp::Server profiled(model.view(), workspace, *placed, placedTable.view(), rx, inside);
	CHECK(profiled.closed() && profiled.fault() == tcp::ServerFault::ProfileInBuffer);
	placed->~EncodedProfile();

	// A Server built right: no fault; reset() serves a new connection.
	tcp::Server good(model.view(), workspace, profile, table.view(), rx, tx);
	CHECK(!good.closed() && good.fault() == tcp::ServerFault::None);
	good.close();
	good.reset();
	CHECK(!good.closed() && good.session() == 0 && good.lastRequestId() == 0);

	// Push limits that make no subscribe.bin: a push frame too small for a body.
	static tcp::DeviceServer<model, {.pushFields = 4, .pushBytes = 33}> small{};
	CHECK(small.closed() && small.fault() == tcp::DeviceServerFault::PushLimits);
	static tcp::DeviceServer<model> plain{};
	CHECK(!plain.closed() && plain.fault() == tcp::DeviceServerFault::None &&
	      plain.files().size() == 4);
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	faults();
	connections();
	std::printf("DeviceServer: %u checks, 0 failures\n", checks);
	return 0;
}
