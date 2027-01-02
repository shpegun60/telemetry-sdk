// Device-pushed values through a ConnectionSession over real TCP, against the
// native server with its profile and a SubscriptionEndpoint: subscribe.bin
// read as the connection becomes ready, a watch written before any read,
// pushes beside Field reads, the renewal past the first lease, Changed with a
// heartbeat, the stop, a Field the device refuses, the connection's end, and
// a device without subscribe.bin; then the same by paths, each push decoded,
// every refusal said in words; and a push this session did not ask for,
// handed on and counted (SUB-2). MIT.
#include <integration/encoded/Subscription.hpp>
#include <integration/qt/ConnectionSession.hpp>
#include <integration/tcp/EncodedProfile.hpp>
#include <integration/tcp/Server.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <wire/ListWire.hpp>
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
#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <vector>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace en = telemetry::integration::encoded;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace lw = telemetry::protocol::encoded::lists;
namespace cl = telemetry::client;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Watch check %u failed at line %d\n", checks, line);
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

void settle(int milliseconds)
{
	(void)await(
	    [] {
		    return false;
	    },
	    milliseconds);
}

struct Pair {
	std::uint16_t low;
	std::uint16_t high;
};

std::uint32_t value = 42;
std::uint16_t count = 0;
Pair pair{1, 2};
constexpr telemetry::Model model{telemetry::group("test", telemetry::field("Value", value),
                                                  telemetry::field("Count", count),
                                                  telemetry::field("Pair", pair))};
constexpr telemetry::descriptor::Descriptor descriptor{model};
constexpr auto packed = telemetry::descriptor::packDescriptor<descriptor>();
constexpr auto valueId = telemetry::idOf<model, "test/Value">();
constexpr auto countId = telemetry::idOf<model, "test/Count">();
constexpr auto pairId = telemetry::idOf<model, "test/Pair">();

// The device as an application builds it: the profile's files, subscribe.bin
// beside them when it pushes, the server, and a loop that pumps the endpoint
// between replies. One connection per Device.
enum class Offers {
	Ids,
	Nothing,
	Later,    // a form that no SDK has yet
	LaterList // a list, with a mode and bytes that no SDK has yet, and it takes none
};

template<Offers offers>
class Device {
	static constexpr std::array<std::byte, 40> later{std::byte{'T'}, std::byte{'S'}, std::byte{'B'},
	                                                 std::byte{'9'}};
	static constexpr auto laterList = [] {
		std::array<std::byte, 36> bytes{};
		lw::writeCapability(std::span(bytes).template first<lw::capabilityBytes>(),
		                    {1, 0x83, 40, 10, 500, 60000, 400, 112, 0});
		bytes.back() = std::byte{1};
		return bytes;
	}();

public:
	QTcpServer listener;
	QPointer<QTcpSocket> socket;
	QTimer loop;
	QElapsedTimer clock;
	alignas(32) std::array<std::byte, model.maxScratch()> scratch{};
	telemetry::Workspace workspace{scratch};
	std::array<std::byte, sw::defaultPushBytes> pushBuffer{};
	alignas(32) std::array<std::byte, 256> pushScratch{};
	telemetry::Workspace pushWorkspace{pushScratch};
	en::SubscriptionEndpoint endpoint{model.view(), pushBuffer, pushWorkspace};
	tcp::EncodedProfile profile{std::span<const std::byte>(packed), descriptor.fingerprint()};

	static inline const resource::BytesFile laterFile{offers == Offers::LaterList
	                                                      ? std::span<const std::byte>{laterList}
	                                                      : std::span<const std::byte>{later}};

	static auto table(tcp::EncodedProfile& profile, en::SubscriptionEndpoint& endpoint)
	{
		if constexpr (offers == Offers::Ids)
			return resource::filesystem(profile.systemFiles(), endpoint.file());
		else if constexpr (offers != Offers::Nothing)
			return resource::filesystem(profile.systemFiles(), resource::file(sw::path, laterFile));
		else
			return resource::filesystem(profile.systemFiles());
	}

	decltype(table(profile, endpoint)) files = table(profile, endpoint);
	std::unique_ptr<tcp::Server> server;
	std::array<std::byte, 8192> rx{}, tx{};
	QByteArray pending;
	unsigned pushes = 0;

	Device()
	{
		CHECK(listener.listen(QHostAddress::LocalHost, 0));
		QObject::connect(&listener, &QTcpServer::newConnection, &listener, [this] {
			auto* candidate = listener.nextPendingConnection();
			socket = candidate;
			server = std::make_unique<tcp::Server>(model.view(), workspace, profile, files.view(),
			                                       rx, tx);
			QObject::connect(candidate, &QTcpSocket::readyRead, &listener, [this] {
				read();
			});
		});
		clock.start();
		QObject::connect(&loop, &QTimer::timeout, &listener, [this] {
			pump();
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

	void read()
	{
		pending += socket->readAll();
		while (!pending.isEmpty()) {
			// A subscription belongs to the session it is written on; with a
			// profile that is known before the first Encoded request.
			endpoint.bind(server->session());
			const auto result =
			    server->receive({reinterpret_cast<const std::byte*>(pending.constData()),
			                     static_cast<std::size_t>(pending.size())});
			pending.remove(0, static_cast<qsizetype>(result.consumed));
			if (result.status == tcp::Status::NeedMore)
				break;
			CHECK(result.status == tcp::Status::Ready);
			const auto bytes = server->reply();
			socket->write(reinterpret_cast<const char*>(bytes.data()),
			              static_cast<qint64>(bytes.size()));
			server->releaseReply();
		}
	}

	// Between replies: every reply is written as it is made, so none waits.
	void pump()
	{
		if (!server || !socket)
			return;
		if (server->closed() || socket->state() != QAbstractSocket::ConnectedState) {
			endpoint.end();
			return;
		}
		endpoint.bind(server->session());
		const auto frame = endpoint.pump(static_cast<std::uint32_t>(clock.elapsed()), true);
		if (frame.empty())
			return;
		socket->write(reinterpret_cast<const char*>(frame.data()),
		              static_cast<qint64>(frame.size()));
		++pushes;
	}
};

using State = qt::ConnectionSession::WatchState;

void connectTo(qt::ConnectionSession& session, quint16 port)
{
	CHECK(session.connectTcpReference(QStringLiteral("127.0.0.1"), port));
	CHECK(await([&] {
		return session.ready() || !session.lastError().isEmpty();
	}));
	CHECK(session.ready());
}

void watching()
{
	Device<Offers::Ids> device;
	qt::ConnectionSession session;
	unsigned changes = 0;
	QObject::connect(&session, &qt::ConnectionSession::watchChanged, &session, [&] {
		++changes;
	});
	connectTo(session, device.listener.serverPort());
	CHECK(await([&] {
		return session.pushSupported();
	}));
	const auto capability = session.pushCapability();
	CHECK(capability && capability->maxItems == sw::defaultMaxItems &&
	      capability->minPeriodMs == 10 && capability->pushBytes == sw::defaultPushBytes &&
	      capability->modes == (sw::modeEvery | sw::modeChanged));

	// Watches the capability does not take: nothing is sent.
	const qt::ConnectionSession::WatchOptions every{sw::Mode::Every, 20, 0, 4000};
	const auto sink = [](const en::PushEvent&, qint64) {
	};
	const std::array<std::uint32_t, 1> one{valueId};
	std::array<std::uint32_t, 33> many{};
	for (std::size_t i = 0; i < many.size(); ++i)
		many[i] = valueId + static_cast<std::uint32_t>(i);
	const std::array<std::uint32_t, 2> twice{valueId, valueId};
	CHECK(!session.watch({}, every, sink));
	CHECK(!session.watch(one, every, {}));
	CHECK(!session.watch(one, {sw::Mode::Every, 5, 0, 4000}, sink));     // below the period
	CHECK(!session.watch(one, {sw::Mode::Every, 20, 0, 2000}, sink));    // a lease under 3 s
	CHECK(!session.watch(one, {sw::Mode::Every, 20, 0, 70000}, sink));   // above the lease
	CHECK(!session.watch(many, every, sink));                            // more than 32
	CHECK(!session.watch(twice, every, sink));                           // an id twice
	CHECK(!session.watch(one, {sw::Mode::Changed, 20, 10, 4000}, sink)); // a heartbeat < period
	CHECK(session.watchState() == State::Off && changes == 0 && !device.endpoint.active());
	// Each said in words, as a clause that fits after a colon.
	QString problem;
	CHECK(!session.watch({}, every, sink, &problem) &&
	      problem == QStringLiteral("no Field to watch"));
	CHECK(!session.watch(one, every, {}, &problem) &&
	      problem == QStringLiteral("no callback to give the values to"));
	CHECK(!session.watch(one, {sw::Mode::Every, 5, 0, 4000}, sink, &problem) &&
	      problem == QStringLiteral("a period of 5 ms: the device's shortest is 10 ms"));
	CHECK(!session.watch(one, {sw::Mode::Every, 20, 0, 2000}, sink, &problem) &&
	      problem == QStringLiteral("a lease of 2000 ms: it is 3000 to 60000 ms here"));
	CHECK(!session.watch(many, every, sink, &problem) &&
	      problem == QStringLiteral("33 Fields: the device pushes at most 32 in one watch"));
	CHECK(!session.watch(twice, every, sink, &problem) &&
	      problem == QStringLiteral("Field %1 is named twice").arg(valueId));
	CHECK(!session.watch(one, {sw::Mode::Changed, 20, 10, 4000}, sink, &problem) &&
	      problem == QStringLiteral("a heartbeat of 10 ms: it is at least the period, 20 ms"));
	CHECK(session.watchState() == State::Off && changes == 0);

	// Watched before any read: the profile's session is the device's at once.
	unsigned taken = 0, stamped = 0;
	std::uint32_t last = 0;
	CHECK(session.watch(one, every, [&](const en::PushEvent& event, qint64 arrivalNs) {
		for (const auto item : event.items)
			if (item.id == valueId && item.payload.size() == 4)
				std::memcpy(&last, item.payload.data(), 4);
		stamped += arrivalNs > 0;
		++taken;
	}));
	CHECK(session.watchState() == State::Starting && changes == 1);
	CHECK(await([&] {
		return taken >= 3;
	}));
	CHECK(session.watchState() == State::Running && changes == 2 && device.endpoint.active() &&
	      device.endpoint.items().size() == 1 && last == 42 && stamped == taken);
	value = 43;
	CHECK(await([&] {
		return last == 43;
	}));

	// Requests share the connection: each completes with its own reply.
	unsigned reads = 0, readsOk = 0;
	for (int i = 0; i < 5; ++i) {
		CHECK(session.readFieldValue(
		    valueId, [&](const telemetry::integration::dynamic::DynamicResult& result) noexcept {
			    const auto read = result.value.get<std::uint32_t>();
			    readsOk += result.operation.succeeded() && read && read.value == 43;
		    }));
		++reads;
		settle(15);
	}
	CHECK(await([&] {
		return readsOk == reads;
	}));

	// The renewal at half the lease keeps it past the first lease.
	settle(4500);
	const auto before = taken;
	settle(300);
	CHECK(device.endpoint.active() && taken > before && session.watchState() == State::Running);

	// The session owns subscribe.bin: a write from outside is refused.
	CHECK(session.protocolFile(QStringLiteral("/telemetry/subscribe.bin")));
	const auto index = static_cast<std::uint32_t>(
	    session.discoveredPaths().indexOf(QStringLiteral("/telemetry/subscribe.bin")));
	std::array<std::byte, 64> request{};
	const std::array<std::byte, 4> body{};
	CHECK(resource::protocol::client::makeWrite(request, index, 0, body, true).status ==
	      resource::protocol::client::BuildStatus::Ok);
	CHECK(session
	          .submitResource(request, 16,
	                          [](const cl::ResultView&) noexcept {
	                          })
	          .status == cl::Status::ReadOnly);

	// Changed replaces Every: everything first, then only what changed, and a
	// heartbeat when nothing did.
	std::vector<std::vector<std::uint32_t>> carried;
	unsigned heartbeats = 0;
	const std::array<std::uint32_t, 2> two{valueId, countId};
	CHECK(session.watch(two, {sw::Mode::Changed, 20, 300, 4000},
	                    [&](const en::PushEvent& event, qint64) {
		                    if (event.heartbeat) {
			                    ++heartbeats;
			                    return;
		                    }
		                    std::vector<std::uint32_t> ids;
		                    for (const auto item : event.items)
			                    ids.push_back(item.id);
		                    carried.push_back(ids);
	                    }));
	CHECK(await([&] {
		return !carried.empty();
	}));
	CHECK((carried.front() == std::vector<std::uint32_t>{valueId, countId}));
	count = 9;
	CHECK(await([&] {
		return carried.size() >= 2;
	}));
	CHECK((carried.back() == std::vector<std::uint32_t>{countId}));
	CHECK(await([&] {
		return heartbeats >= 1;
	}));
	CHECK(session.watchState() == State::Running && device.endpoint.items().size() == 2);

	// The stop: the device ends it, and no callback runs after it.
	session.stopWatching();
	CHECK(session.watchState() == State::Off);
	const auto heard = carried.size() + heartbeats;
	CHECK(await([&] {
		return !device.endpoint.active();
	}));
	count = 10;
	settle(400);
	CHECK(carried.size() + heartbeats == heard);

	// A Field the device cannot push is refused by the device, and said so.
	const std::array<std::uint32_t, 1> structOnly{pairId};
	CHECK(session.watch(structOnly, every, sink));
	CHECK(await([&] {
		return session.watchState() == State::Refused;
	}));
	CHECK(!session.watchProblem().isEmpty() && !device.endpoint.active());

	// Watched again after a refusal; the connection's end ends it.
	const auto takenBefore = taken;
	CHECK(session.watch(one, every, [&](const en::PushEvent&, qint64) {
		++taken;
	}));
	CHECK(await([&] {
		return session.watchState() == State::Running && taken > takenBefore;
	}));
	CHECK(session.watchProblem().isEmpty());
	session.disconnect();
	CHECK(await([&] {
		return session.watchState() == State::Off;
	}));
	CHECK(!session.pushSupported() && !session.pushCapability());
}

using Options = qt::ConnectionSession::WatchOptions;
using Values = telemetry::integration::read_many::WatchValues;

// The same watch by the Fields' paths, each push decoded and its values named
// by the position of their paths.
void watchingByPath()
{
	Device<Offers::Ids> device;
	qt::ConnectionSession session;
	connectTo(session, device.listener.serverPort());
	CHECK(await([&] {
		return session.pushSupported();
	}));
	const auto ignore = [](const Values&, qint64) {
	};

	// Paths that cannot be watched are refused before anything is sent, the
	// path named in the words every client uses.
	QString problem;
	CHECK(!session.watch(QStringList{QStringLiteral("test/Count"), QStringLiteral("test/Valu")},
	                     Options::every(20), ignore, &problem));
	CHECK(problem == QStringLiteral("No endpoint at path \"test/Valu\""));
	CHECK(!session.watch(QStringList{QStringLiteral("test/Pair")}, Options::every(20), ignore,
	                     &problem));
	CHECK(problem == QStringLiteral("\"test/Pair\" is not pushed: watch() takes a whole Field "
	                                "of a number, a bool or an enum"));
	CHECK(!session.watch(QStringList{QStringLiteral("test/Pair.low")}, Options::every(20), ignore,
	                     &problem));
	CHECK(problem.startsWith(QStringLiteral("\"test/Pair.low\" is not pushed")));
	CHECK(!session.watch(QStringList{QStringLiteral("test/Value"), QStringLiteral("test/Value")},
	                     Options::every(20), ignore, &problem));
	CHECK(problem == QStringLiteral("\"test/Value\" names a Field the watch already holds"));
	CHECK(!session.watch(QStringList{}, Options::every(20), ignore, &problem) &&
	      problem == QStringLiteral("no Field to watch"));
	CHECK(!session.watch(QStringList{QStringLiteral("test/Value")}, Options::every(20), {},
	                     &problem) &&
	      problem == QStringLiteral("no callback to give the values to"));
	// A path that resolves still meets the device's capability.
	CHECK(!session.watch(QStringList{QStringLiteral("test/Value")}, Options::every(5), ignore,
	                     &problem) &&
	      problem == QStringLiteral("a period of 5 ms: the device's shortest is 10 ms"));
	CHECK(session.watchState() == State::Off && !device.endpoint.active());

	// Every, in the paths' order: each value decoded at the position of its path.
	value = 42;
	count = 5;
	unsigned pushes = 0, inOrder = 0;
	std::uint32_t seenValue = 0;
	std::uint16_t seenCount = 0;
	CHECK(session.watch(
	    QStringList{QStringLiteral("test/Count"), QStringLiteral("test/Value")}, Options::every(20),
	    [&](const Values& values, qint64 arrivalNs) {
		    std::size_t expected = 0;
		    bool ordered = values.size() == 2 && arrivalNs > 0;
		    for (const auto& item : values) {
			    ordered = ordered && item.index == expected++ && item.hasValue();
			    if (item.index == 0)
				    seenCount = item.value.get<std::uint16_t>().value;
			    if (item.index == 1)
				    seenValue = item.value.get<std::uint32_t>().value;
		    }
		    inOrder += ordered;
		    ++pushes;
	    },
	    &problem));
	CHECK(problem.isEmpty() && session.watchState() == State::Starting);
	CHECK(await([&] {
		return pushes >= 3;
	}));
	CHECK(inOrder == pushes && seenValue == 42 && seenCount == 5 &&
	      session.watchState() == State::Running);
	CHECK(device.endpoint.items().size() == 2 && device.endpoint.items()[0] == countId &&
	      device.endpoint.items()[1] == valueId);
	value = 44;
	CHECK(await([&] {
		return seenValue == 44;
	}));

	// A refused watch leaves the one running alone.
	CHECK(!session.watch(QStringList{QStringLiteral("test/Nothing")}, Options::every(20), ignore,
	                     &problem));
	const auto before = pushes;
	CHECK(await([&] {
		return pushes > before;
	}));
	CHECK(session.watchState() == State::Running && device.endpoint.items().size() == 2);

	// Changed replaces it: everything first, then only what changed, still
	// named by its path.
	std::vector<std::vector<std::size_t>> carried;
	unsigned heartbeats = 0;
	CHECK(session.watch(QStringList{QStringLiteral("test/Value"), QStringLiteral("test/Count")},
	                    Options::changed(20, 300), [&](const Values& values, qint64) {
		                    if (values.heartbeat) {
			                    ++heartbeats;
			                    return;
		                    }
		                    std::vector<std::size_t> indices;
		                    for (const auto& item : values) {
			                    indices.push_back(item.index);
			                    if (item.index == 1)
				                    seenCount = item.value.get<std::uint16_t>().value;
		                    }
		                    carried.push_back(indices);
	                    }));
	CHECK(await([&] {
		return !carried.empty();
	}));
	CHECK((carried.front() == std::vector<std::size_t>{0, 1}));
	count = 6;
	CHECK(await([&] {
		return carried.size() >= 2;
	}));
	CHECK((carried.back() == std::vector<std::size_t>{1}) && seenCount == 6);
	CHECK(await([&] {
		return heartbeats >= 1;
	}));

	// The stop ends it; once disconnected, a watch says why it cannot start.
	session.stopWatching();
	CHECK(session.watchState() == State::Off);
	CHECK(await([&] {
		return !device.endpoint.active();
	}));
	session.disconnect();
	CHECK(await([&] {
		return !session.ready();
	}));
	CHECK(!session.watch(QStringList{QStringLiteral("test/Value")}, Options::every(20), ignore,
	                     &problem) &&
	      problem == QStringLiteral("not connected to a device"));
	value = 42;
	count = 0;
}

void withoutPush()
{
	Device<Offers::Nothing> device;
	qt::ConnectionSession session;
	connectTo(session, device.listener.serverPort());
	settle(300);
	const std::array<std::uint32_t, 1> one{valueId};
	CHECK(!session.pushSupported() && !session.pushCapability());
	CHECK(!session.watch(one, {}, [](const en::PushEvent&, qint64) {
	}));
	QString problem;
	CHECK(!session.watch(
	          QStringList{QStringLiteral("test/Value")}, Options::every(20),
	          [](const Values&, qint64) {
	          },
	          &problem) &&
	      problem == QStringLiteral("the device does not push values (it lists no subscribe.bin)"));
	CHECK(session.watchState() == State::Off && session.pushProblem() == problem);
	session.disconnect();
	CHECK(session.pushProblem() == QStringLiteral("not connected to a device"));
}

// A device newer than this program: it says so, to who waits and to who asks.
void laterForm()
{
	Device<Offers::Later> device;
	qt::ConnectionSession session;
	bool told = false;
	QObject::connect(&session, &qt::ConnectionSession::admissionChanged, &session, [&] {
		told = told || session.pushProblem().contains(QStringLiteral("does not know"));
	});
	connectTo(session, device.listener.serverPort());
	CHECK(await([&] {
		return told;
	}));
	QString problem;
	const auto sink = [](const Values&, qint64) {
	};
	CHECK(!session.pushSupported() &&
	      !session.watch(QStringList{QStringLiteral("test/Value")}, Options::every(20), sink,
	                     &problem) &&
	      problem == QStringLiteral("the device pushes values in a form that this program does not "
	                                "know: build it with a newer SDK"));
	const std::array<std::uint32_t, 1> one{valueId};
	QString byIds;
	CHECK(!session.watch(
	          one, {sw::Mode::Every, 20, 0, 4000},
	          [](const en::PushEvent&, qint64) {
	          },
	          &byIds) &&
	      byIds == problem);
}

// A list with a mode and bytes that this program does not know: it has the rest, and never says
// that it has those. A list that the device refuses ends the watch alone.
void laterList()
{
	Device<Offers::LaterList> device;
	qt::ConnectionSession session;
	connectTo(session, device.listener.serverPort());
	CHECK(await([&] {
		return session.pushSupported();
	}));
	const auto offered = session.listCapability();
	CHECK(session.pushProblem().isEmpty() && offered && offered->modes == 3 &&
	      offered->maxItems == 40 && session.pushCapability()->modes == 3);
	QString problem;
	CHECK(session.watch(
	    QStringList{QStringLiteral("test/Value")}, Options::every(20),
	    [](const Values&, qint64) {
	    },
	    &problem));
	CHECK(await([&] {
		return session.watchState() == State::Refused;
	}));
	CHECK(session.ready() && session.watchProblem().contains(QStringLiteral("refused")));
}

// A push frame as another session's subscription would make it: one Field,
// a four-byte value, little-endian as the wire is.
std::vector<std::byte> foreignPush(std::uint32_t pushSession, std::uint32_t sequence,
                                   std::uint32_t id, std::uint32_t value, std::uint16_t length = 4)
{
	std::vector<std::byte> frame(telemetry::protocol::encoded::headerBytes + 2 + 8 + length);
	CHECK(sw::writePushHeader(frame, pushSession, sequence,
	                          static_cast<std::uint32_t>(2 + 8 + length)));
	auto* body = frame.data() + telemetry::protocol::encoded::headerBytes;
	const auto put = [](std::byte* at, std::uint64_t number, std::size_t bytes) {
		for (std::size_t i = 0; i < bytes; ++i)
			at[i] = std::byte(static_cast<unsigned char>(number >> (8 * i)));
	};
	put(body, 1, 2);      // one item
	put(body + 2, id, 4); // its id
	body[6] = std::byte{0};
	body[7] = std::byte{0};
	put(body + 8, length, 2);
	put(body + 10, value, length);
	return frame;
}

// SUB-2: a push this session did not ask for - with no watch, and another
// session's beside a running one - is counted and handed on with its items
// and their ids; one that is not well formed is neither; a new connection
// counts again from 0.
void unsolicited()
{
	Device<Offers::Ids> device;
	qt::ConnectionSession session;
	unsigned said = 0;
	QObject::connect(&session, &qt::ConnectionSession::unsolicitedPushed, &session, [&] {
		++said;
	});
	std::vector<std::pair<std::uint32_t, std::uint32_t>> seen; // id, value
	std::uint32_t lastSession = 0, lastSequence = 0;
	session.setUnsolicitedPushCallback([&](const qt::ConnectionSession::UnsolicitedPush& push,
	                                       qint64) {
		lastSession = push.session;
		lastSequence = push.sequence;
		for (const auto item : push.items) {
			std::uint32_t value = 0;
			std::memcpy(&value, item.payload.data(), std::min(sizeof value, item.payload.size()));
			seen.emplace_back(item.id, value);
		}
	});
	connectTo(session, device.listener.serverPort());
	CHECK(await([&] {
		return session.pushSupported();
	}));
	CHECK(session.unsolicitedPushes() == 0);
	const auto send = [&](const std::vector<std::byte>& frame) {
		device.socket->write(reinterpret_cast<const char*>(frame.data()),
		                     static_cast<qint64>(frame.size()));
	};
	// No watch: another session's push is handed on.
	send(foreignPush(77, 5, valueId, 0x01020304u));
	CHECK(await([&] {
		return session.unsolicitedPushes() == 1 && seen.size() == 1;
	}));
	CHECK(said == 1 && lastSession == 77 && lastSequence == 5 && seen[0].first == valueId &&
	      seen[0].second == 0x01020304u);
	// Not well formed (a value of three bytes): neither counted nor handed on,
	// and the connection stays.
	send(foreignPush(77, 6, valueId, 7, 3));
	settle(150);
	CHECK(session.unsolicitedPushes() == 1 && seen.size() == 1 && session.ready());
	// A running watch keeps its own pushes; another session's still goes on.
	unsigned own = 0;
	const std::array<std::uint32_t, 1> one{valueId};
	CHECK(session.watch(one, {sw::Mode::Every, 20, 0, 4000}, [&](const en::PushEvent&, qint64) {
		++own;
	}));
	CHECK(await([&] {
		return session.watchState() == State::Running && own >= 2;
	}));
	CHECK(session.unsolicitedPushes() == 1);
	send(foreignPush(78, 1, countId, 9));
	CHECK(await([&] {
		return session.unsolicitedPushes() == 2 && seen.size() == 2;
	}));
	CHECK(lastSession == 78 && seen[1].first == countId && seen[1].second == 9 && said == 2);
	session.stopWatching();
	// Without a callback the push is still counted.
	session.setUnsolicitedPushCallback({});
	send(foreignPush(79, 1, valueId, 1));
	CHECK(await([&] {
		return session.unsolicitedPushes() == 3;
	}));
	CHECK(seen.size() == 2);
	// A new connection counts again from 0.
	session.disconnect();
	CHECK(await([&] {
		return !session.ready();
	}));
	CHECK(session.unsolicitedPushes() == 0);
}

// A slot of watchChanged that stops or replaces the watch as it turns Running,
// while the first push may be handed over before the write's reply (A2 F2):
// twenty connections, so both orders of that race are met.
void reactingToRunning()
{
	for (const bool replace : {false, true})
		for (int round = 0; round != 20; ++round) {
			Device<Offers::Ids> device;
			qt::ConnectionSession session;
			connectTo(session, device.listener.serverPort());
			CHECK(await([&] {
				return session.pushSupported();
			}));
			unsigned pushes = 0;
			bool reacted = false;
			const std::array<std::uint32_t, 1> ids{valueId};
			const qt::ConnectionSession::WatchOptions every{sw::Mode::Every, 20, 0, 4000};
			const auto callback = [&](const en::PushEvent&, qint64) {
				++pushes;
			};
			QObject::connect(&session, &qt::ConnectionSession::watchChanged, &session, [&] {
				if (!reacted && session.watchState() == State::Running) {
					reacted = true;
					if (replace)
						CHECK(session.watch(ids, every, callback));
					else
						session.stopWatching();
				}
			});
			CHECK(session.watch(ids, every, callback));
			CHECK(await(
			    [&] {
				    return reacted;
			    },
			    3000));
			settle(60);
			session.disconnect();
			CHECK(await([&] {
				return !session.ready();
			}));
		}
}

// A watchChanged slot that deletes the session: watch() and stopWatching()
// touch nothing of it afterwards (A2 F6; use after free, seen by a sanitizer).
void deletedFromWatchChanged()
{
	for (const bool stop : {false, true}) {
		Device<Offers::Ids> device;
		auto* session = new qt::ConnectionSession;
		connectTo(*session, device.listener.serverPort());
		CHECK(await([&] {
			return session->pushSupported();
		}));
		QPointer<qt::ConnectionSession> guard(session);
		const std::array<std::uint32_t, 1> ids{valueId};
		const qt::ConnectionSession::WatchOptions every{sw::Mode::Every, 20, 0, 4000};
		const auto callback = [](const en::PushEvent&, qint64) {
		};
		if (stop) {
			CHECK(session->watch(ids, every, callback));
			CHECK(await([&] {
				return session->watchState() == State::Running;
			}));
			QObject::connect(session, &qt::ConnectionSession::watchChanged, session, [&] {
				delete session;
			});
			session->stopWatching();
		} else {
			QObject::connect(session, &qt::ConnectionSession::watchChanged, session, [&] {
				delete session;
			});
			CHECK(session->watch(ids, every, callback));
		}
		CHECK(!guard);
		settle(60);
	}
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	watching();
	watchingByPath();
	withoutPush();
	laterForm();
	laterList();
	unsolicited();
	reactingToRunning();
	deletedFromWatchChanged();
	std::printf("Watch: %u checks, 0 failures\n", checks);
	return 0;
}
