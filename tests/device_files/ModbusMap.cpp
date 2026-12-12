// The device's Modbus map through a ConnectionSession over real TCP: a
// modbus.bin served by modbus::Server read whole as the connection becomes
// ready and checked against the descriptor, then every way it is not used -
// none listed, an empty file, another descriptor's map, a Field the
// descriptor lacks, a damaged entry, a files-only connection - and the map
// forgotten on disconnect and read again on the next connection. MIT.
#include <integration/modbus/Server.hpp>
#include <integration/qt/ConnectionSession.hpp>
#include <integration/tcp/Server.hpp>
#include <resource/BytesFile.hpp>
#include <resource/FileSystem.hpp>
#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <wire/ModbusMapWire.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <vector>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace files = telemetry::integration::files;
namespace cl = telemetry::client;
namespace mb = telemetry::modbus;
namespace wire = telemetry::protocol::modbus_map;
using State = qt::ConnectionSession::ModbusMapState;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Modbus map check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

std::uint32_t count = 7;
float gain = 1.5f;
bool relay = false;

constexpr telemetry::Model model{
    telemetry::group("bench", telemetry::field("Count", std::cref(count)),
                     telemetry::field("Gain", gain), telemetry::field("Relay", relay))};
constexpr telemetry::descriptor::Descriptor descriptor{model};
constexpr auto packed = telemetry::descriptor::packDescriptor<descriptor>();
constexpr auto map = mb::map<model>();
const resource::BytesFile descriptorFile{packed};

// Runs the owner loop until done or 10 s.
bool runUntil(const std::function<bool()>& done)
{
	QEventLoop loop;
	QTimer poll, limit;
	QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
		if (done())
			loop.quit();
	});
	QObject::connect(&limit, &QTimer::timeout, &loop, &QEventLoop::quit);
	poll.start(0);
	limit.setSingleShot(true);
	limit.start(10000);
	if (!done())
		loop.exec();
	return done();
}

// Turns the owner loop for a while, for what must not happen.
void settle(int milliseconds = 100)
{
	QElapsedTimer elapsed;
	elapsed.start();
	while (elapsed.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
}

class Peer {
public:
	QTcpServer listener;
	QPointer<QTcpSocket> socket;
	std::unique_ptr<tcp::Server> server;
	alignas(32) std::array<std::byte, model.maxScratch()> scratch{};
	telemetry::Workspace workspace{scratch};
	std::array<std::byte, 8192> rx{}, tx{};
	QByteArray pending;

	explicit Peer(resource::FileSystemView table)
	{
		CHECK(listener.listen(QHostAddress::LocalHost, 0));
		QObject::connect(&listener, &QTcpServer::newConnection, &listener, [this, table] {
			auto* candidate = listener.nextPendingConnection();
			socket = candidate;
			pending.clear();
			server = std::make_unique<tcp::Server>(model.view(), workspace, table, rx, tx);
			QObject::connect(candidate, &QTcpSocket::readyRead, &listener, [this, candidate] {
				if (socket == candidate)
					read();
			});
		});
	}

	~Peer()
	{
		if (socket) {
			QObject::disconnect(socket, nullptr, &listener, nullptr);
			socket->abort();
		}
	}

	void read()
	{
		pending += socket->readAll();
		while (!pending.isEmpty()) {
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
};

// The provider's bytes, read in pieces of 7 as a device serves them.
template<class File>
std::vector<std::byte> readAll(File& file)
{
	std::vector<std::byte> out;
	std::array<std::byte, 7> piece{};
	resource::Cursor cursor = 0;
	for (;;) {
		const auto result = file.read(cursor, piece);
		CHECK(result.status == resource::Status::Ok);
		out.insert(out.end(), piece.begin(), piece.begin() + result.written);
		cursor = result.next;
		if (result.eof)
			return out;
	}
}

void put(std::vector<std::byte>& bytes, std::size_t at, std::uint64_t value, std::size_t size)
{
	for (std::size_t i = 0; i < size; ++i)
		bytes[at + i] = std::byte(static_cast<std::uint8_t>(value >> (8 * i)));
}

// The map hash again after an entry was changed on purpose.
void rehash(std::vector<std::byte>& bytes)
{
	std::uint64_t hash = wire::fnvBasis;
	for (std::size_t at = wire::headerBytes; at < bytes.size(); ++at) {
		if ((at - wire::headerBytes) % wire::entryBytes == 15)
			continue;
		hash ^= std::to_integer<std::uint8_t>(bytes[at]);
		hash *= wire::fnvPrime;
	}
	put(bytes, 24, hash, 8);
}

QByteArray asQt(const std::vector<std::byte>& bytes)
{
	return {reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())};
}

struct Watched {
	int announced = 0;
	bool readyOnce = false;
	State whenReady = State::Absent;
};

void watch(qt::ConnectionSession& session, Watched& seen)
{
	QObject::connect(&session, &qt::ConnectionSession::modbusMapChanged, &session, [&seen] {
		++seen.announced;
	});
	QObject::connect(&session, &qt::ConnectionSession::stateChanged, &session, [&session, &seen] {
		if ((session.ready() || session.filesOnly()) && !seen.readyOnce) {
			seen.readyOnce = true;
			seen.whenReady = session.modbusMapState();
		}
	});
}

bool connect(qt::ConnectionSession& session, Peer& peer)
{
	return session.connectTcpReference(QStringLiteral("127.0.0.1"), peer.listener.serverPort());
}

// A map served, read whole and kept until the connection ends; read again on
// the next one. Its file is the protocol's: a write to it never leaves.
void known(mb::Server<map>& device, const std::vector<std::byte>& served)
{
	const auto table =
	    resource::filesystem(resource::file("/telemetry/descriptor.bin", descriptorFile),
	                         resource::file(wire::path, device.file()));
	Peer peer(table.view());
	qt::ConnectionSession session;
	Watched seen;
	watch(session, seen);
	CHECK(session.modbusMapState() == State::Absent && session.modbusMap().isEmpty() &&
	      session.modbusMapProblem().isEmpty());
	CHECK(connect(session, peer));
	CHECK(runUntil([&] {
		return session.modbusMapState() == State::Known;
	}));
	CHECK(session.ready() && seen.whenReady == State::Reading && seen.announced >= 2);
	CHECK(session.modbusMap() == asQt(served) && session.modbusMapProblem().isEmpty());
	const auto bytes = session.modbusMap();
	const std::span<const std::byte> view{reinterpret_cast<const std::byte*>(bytes.constData()),
	                                      static_cast<std::size_t>(bytes.size())};
	wire::Header header;
	CHECK(wire::parse(view, header) == wire::Problem::None && header.entryCount == 3 &&
	      header.fingerprint == descriptor.fingerprint() && header.tcpPort == 502);
	// Count is read only: an input register pair; Gain a holding pair; Relay a coil.
	CHECK(wire::entryAt(view, 0).table == wire::Table::Coil &&
	      wire::entryAt(view, 1).table == wire::Table::Input &&
	      wire::entryAt(view, 1).registers == 2 && !wire::entryAt(view, 1).writable() &&
	      wire::entryAt(view, 2).table == wire::Table::Holding &&
	      wire::entryAt(view, 2).writable());

	const auto at = session.discoveredPaths().indexOf(QStringLiteral("/telemetry/modbus.bin"));
	CHECK(at >= 0 && session.protocolFile(QStringLiteral("/telemetry/modbus.bin")));
	std::array<std::byte, 16 + 4> scratch{};
	const std::array<std::byte, 4> four{};
	CHECK(files::write(session, scratch, static_cast<resource::FileIndex>(at), 0, four, true,
	                   [](const files::WriteResult&) noexcept {
	                   })
	          .status == cl::Status::ReadOnly);
	CHECK(files::save(session, static_cast<resource::FileIndex>(at), 0,
	                  [](const files::SaveResult&) noexcept {
	                  })
	          .status == cl::Status::ReadOnly);

	const int before = seen.announced;
	session.disconnect();
	CHECK(runUntil([&] {
		return !session.ready() && session.modbusMapState() == State::Absent;
	}));
	CHECK(session.modbusMap().isEmpty() && seen.announced == before + 1);

	CHECK(connect(session, peer));
	CHECK(runUntil([&] {
		return session.modbusMapState() == State::Known;
	}));
	CHECK(session.modbusMap() == asQt(served));
	session.close();
}

// A device that lists no map: Absent all along, never announced.
void notListed()
{
	const auto table =
	    resource::filesystem(resource::file("/telemetry/descriptor.bin", descriptorFile));
	Peer peer(table.view());
	qt::ConnectionSession session;
	Watched seen;
	watch(session, seen);
	CHECK(connect(session, peer));
	CHECK(runUntil([&] {
		return session.ready();
	}));
	settle();
	CHECK(seen.whenReady == State::Absent && session.modbusMapState() == State::Absent &&
	      seen.announced == 0 && session.modbusMap().isEmpty());
	session.close();
}

// Read, then not used: the state the bytes end in, and why.
void ends(const std::vector<std::byte>& bytes, State want, const QString& problem)
{
	const resource::BytesFile file{std::span<const std::byte>(bytes)};
	const auto table =
	    resource::filesystem(resource::file("/telemetry/descriptor.bin", descriptorFile),
	                         resource::file(wire::path, file));
	Peer peer(table.view());
	qt::ConnectionSession session;
	Watched seen;
	watch(session, seen);
	CHECK(connect(session, peer));
	CHECK(runUntil([&] {
		return session.ready() && seen.announced >= 2;
	}));
	settle(20);
	if (session.modbusMapState() != want || !session.modbusMapProblem().contains(problem))
		std::fprintf(stderr, "Modbus map: state %d, problem \"%s\"\n",
		             static_cast<int>(session.modbusMapState()),
		             qPrintable(session.modbusMapProblem()));
	CHECK(seen.whenReady == State::Reading && session.modbusMapState() == want &&
	      session.modbusMapProblem().contains(problem) && session.modbusMap().isEmpty());
	CHECK(want != State::Absent || session.modbusMapProblem().isEmpty());
	session.close();
}

// No descriptor, so a files-only connection: the map is listed but not read.
void filesOnly(mb::Server<map>& device)
{
	const auto table = resource::filesystem(resource::file(wire::path, device.file()));
	Peer peer(table.view());
	qt::ConnectionSession session;
	Watched seen;
	watch(session, seen);
	CHECK(connect(session, peer));
	CHECK(runUntil([&] {
		return session.filesOnly();
	}));
	settle();
	CHECK(session.discoveredPaths().contains(QStringLiteral("/telemetry/modbus.bin")) &&
	      session.modbusMapState() == State::Absent && seen.announced == 0);
	session.close();
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	static mb::Server<map> device;
	device.setTcpPort(502);
	const auto served = readAll(device.file());
	CHECK(served.size() == wire::headerBytes + 3 * wire::entryBytes);

	known(device, served);
	notListed();
	ends({}, State::Absent, {});

	auto another = served;
	put(another, 16, descriptor.fingerprint() ^ 1u, 8);
	ends(another, State::Unreadable, QStringLiteral("made for another descriptor"));

	auto unknown = served;
	put(unknown, wire::headerBytes + 4, 0x7fff0000u, 4);
	rehash(unknown);
	ends(unknown, State::Unreadable, QStringLiteral("it names Field 0x7fff0000"));

	// An entry is checked against the endpoints of its own category (MB-1d):
	// Gain's id given as a Command's request, and this descriptor has no
	// Command of that id.
	auto asCommand = served;
	asCommand[wire::headerBytes + 2 * wire::entryBytes + 24] = std::byte{2};
	asCommand[wire::headerBytes + 2 * wire::entryBytes + 25] = std::byte{1};
	rehash(asCommand);
	ends(asCommand, State::Unreadable, QStringLiteral("it names Command 0x00000001"));

	auto damaged = served;
	damaged[wire::headerBytes + wire::entryBytes + 16] ^= std::byte{0x55};
	const auto words = wire::words(wire::Problem::Hash);
	ends(damaged, State::Unreadable,
	     QString::fromLatin1(words.data(), static_cast<qsizetype>(words.size())));

	auto cut = served;
	cut.pop_back();
	ends(cut, State::Unreadable, QStringLiteral("a size no map has"));

	filesOnly(device);
	std::printf("Modbus map: %u checks, 0 failures\n", checks);
	return 0;
}
