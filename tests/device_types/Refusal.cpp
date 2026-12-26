// A connection held to the types of its device, over real TCP: a device that
// describes itself otherwise is refused as a whole. Counted at the device: no
// value is asked for, however busy the program is - it polls, writes, calls,
// subscribes, reads files and connects again by itself. MIT.
#include "Devices.hpp"
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/DeviceTypes.hpp>
#include <resource/BytesFile.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <cstdio>
#include <optional>
#include <utility>
#include <vector>
namespace qt = telemetry::integration::qt;
namespace files = telemetry::integration::files;
namespace cl = telemetry::client;
using namespace Qt::StringLiterals;
using Session = qt::ConnectionSession;

namespace {
unsigned checks = 0;
const Session* shown = nullptr;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Refusal check %u failed at line %d; the session says: %s\n", checks,
		             line, shown ? qUtf8Printable(shown->lastError()) : "");
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

bool await(const std::function<bool()>& done, int milliseconds = 5000)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return done();
}

void settle(int milliseconds = 80)
{
	(void)await(
	    [] {
		    return false;
	    },
	    milliseconds);
}

// The set a generated Description.cpp would bring.
struct Types {
	QByteArray description;
	qt::detail::DeviceTypesEntry entry;

	Types(const char* name, QByteArray bytes)
	    : description(std::move(bytes)),
	      entry(name,
	            {reinterpret_cast<const unsigned char*>(description.constData()),
	             static_cast<std::size_t>(description.size())},
	            "device/descriptor.bin")
	{}
};

// A program that wants everything all the time.
class Busy {
public:
	Session session;
	unsigned read = 0, attempts = 0, stateChanges = 0, identityChanges = 0;
	bool connectsAgain = true;
	// Looks whether the device was refused before it connects again.
	bool polite = true;

	explicit Busy(quint16 port) : port_(port)
	{
		shown = &session;
		session.setExchangeTimeout(1000);
		QObject::connect(&session, &Session::stateChanged, &session, [this] {
			++stateChanges;
			if (!connectsAgain || session.ready() || session.connecting() || session.filesOnly() ||
			    (polite && session.refusedDevice()))
				return;
			QTimer::singleShot(1, &session, [this] {
				if (!session.ready() && !session.connecting())
					open();
			});
		});
		QObject::connect(&session, &Session::identityChanged, &session, [this] {
			++identityChanges;
		});
		QObject::connect(&poll_, &QTimer::timeout, &session, [this] {
			poll();
		});
		poll_.start(1);
	}

	~Busy()
	{
		connectsAgain = false;
		shown = nullptr;
	}

	void open()
	{
		++attempts;
		(void)session.connectTcpReference(u"127.0.0.1"_s, port_);
	}

	void poll()
	{
		session.endpoint(u"room/Temperature"_s).read<float>(&session, [this](const auto& now) {
			read += bool(now);
		});
		session.endpoint(u"room/Limit"_s).write(&session, 23, [](const auto&) {
		});
		session.endpoint(u"system/Restart"_s).call(&session, [](const auto&) {
		});
		const std::array<std::uint32_t, 2> ids{0, 1};
		(void)session.readMany(ids, [](const auto&) noexcept {
		});
		(void)session.readFieldValue(0, [](const auto&) noexcept {
		});
		if (session.watchState() == Session::WatchState::Off)
			(void)session.watch({u"room/Temperature"_s}, Session::WatchOptions::every(20),
			                    [](const auto&, qint64) {
			                    });
		// The files are the device's too: values.bin is one of them.
		for (std::uint32_t index = 0; index != 6; ++index)
			(void)files::read(session, index, 0, [](const auto&) noexcept {
			});
		(void)session.rename(u"another name"_s);
		session.wake();
	}

	bool over() const
	{
		return !session.connecting() && !session.lastError().isEmpty();
	}

private:
	quint16 port_;
	QTimer poll_;
};

// What a refused device was asked for: each at most once for a connection, but
// for the pieces of a description.
template<const auto& model>
void onlyTheOpening(const House<model>& house)
{
	CHECK(house.values == 0);
	for (auto it = house.asked.cbegin(); it != house.asked.cend(); ++it) {
		const auto& what = it.key();
		CHECK(
		    what == u"LIST"_s || what == u"STAT /telemetry/descriptor.bin"_s ||
		    what == u"READ /telemetry/descriptor.bin"_s ||
		    what == u"STAT /telemetry/session.bin"_s || what == u"READ /telemetry/session.bin"_s ||
		    what == u"WRITE /telemetry/session.bin"_s ||
		    what == u"STAT /telemetry/read-many.bin"_s ||
		    what == u"READ /telemetry/read-many.bin"_s || what == u"STAT /telemetry/batch.bin"_s ||
		    what == u"READ /telemetry/batch.bin"_s || what == u"STAT /telemetry/identity.bin"_s ||
		    what == u"READ /telemetry/identity.bin"_s);
	}
}

template<const auto& model>
void refused(Self self, const QString& words, bool otherDevice = false)
{
	const auto before = std::pair{house::writes, house::calls};
	House<model> house{self};
	Busy program{house.listener.port()};
	program.open();
	CHECK(program.session.connecting() && !program.session.refusedDevice());
	const auto told = program.stateChanges;
	CHECK(await([&] {
		return program.over();
	}));
	// Ended in one step: nobody sees a device on the way.
	CHECK(program.stateChanges == told + 1 && program.identityChanges == 0);
	CHECK(program.session.lastError() == words);
	const auto device = program.session.refusedDevice();
	CHECK(device && device->descriptor == describe<model>() &&
	      device->name == QString::fromUtf8(self.name) &&
	      device->model == QString::fromUtf8(self.model) &&
	      device->firmware == QString::fromUtf8(self.firmware) &&
	      device->otherDevice == otherDevice);
	CHECK(!program.session.ready() && !program.session.filesOnly() &&
	      !program.session.filesSupported() && program.session.deviceName().isEmpty() &&
	      program.session.limitation() == Session::Limitation::None);
	settle();
	// It stays refused, and nobody tries again by itself.
	CHECK(house.connections == 1 && program.attempts == 1 && program.read == 0 &&
	      program.session.refusedDevice());
	onlyTheOpening(house);
	CHECK(before == std::pair{house::writes, house::calls});
}

void anotherDescription()
{
	const Types types{"thermostat", describe<house::right>()};
	{
		House<house::right> house;
		Busy program{house.listener.port()};
		CHECK(program.session.types() == u"thermostat"_s);
		program.open();
		CHECK(await([&] {
			return program.read > 5 && house.values > 5 && program.session.pushSupported();
		}));
		CHECK(program.session.ready() && program.session.lastError().isEmpty() &&
		      !program.session.refusedDevice());
	}
	const auto firmware = u"This program was built for another firmware. Connected: "_s;
	refused<house::grown>({.firmware = "1.5"}, firmware + u"Thermostat, kitchen, firmware 1.5"_s);
	refused<house::kelvin>({}, firmware + u"Thermostat, kitchen, firmware 1.4"_s);
	refused<house::renamed>({.firmware = ""}, firmware + u"Thermostat, kitchen"_s);
	refused<house::whole>({.name = ""},
	                      firmware + u"a device without a name (TH1), firmware 1.4"_s);
	// A device without an identity file's content, or with a group renamed, is no other product.
	refused<house::moved>({"", "", ""}, firmware + u"a device without a name"_s);
	refused<house::pump>({"Pump 3", "PU7", "1.5"},
	                     u"This is another device: Pump 3, firmware 1.5"_s, true);
}

// The device goes away under a busy program and comes back with another firmware.
void updatedWhileInUse()
{
	const Types types{"thermostat", describe<house::right>()};
	auto first = std::make_unique<House<house::right>>();
	const auto port = first->listener.port();
	Busy program{port};
	program.open();
	CHECK(await([&] {
		return program.read > 5 && program.session.watchState() == Session::WatchState::Running;
	}));
	first.reset();
	House<house::kelvin> second{{.firmware = "2.0"}, port};
	CHECK(await([&] {
		return program.session.refusedDevice().has_value();
	}));
	CHECK(program.session.refusedDevice()->firmware == u"2.0"_s && program.attempts > 1);
	settle();
	CHECK(second.connections == 1);
	onlyTheOpening(second);

	// The right one is back: whoever presses Connect has it.
	second.listener.close();
	House<house::right> third{{}, port};
	settle();
	CHECK(third.connections == 0 && program.session.refusedDevice());
	const auto read = program.read;
	program.open();
	CHECK(!program.session.refusedDevice() && program.session.lastError().isEmpty());
	CHECK(await([&] {
		return program.session.ready() && program.read > read;
	}));
}

// A program that connects again whatever it was told is refused each time.
void overAndOver()
{
	const Types types{"thermostat", describe<house::right>()};
	House<house::kelvin> house;
	Busy program{house.listener.port()};
	program.polite = false;
	program.open();
	CHECK(await([&] {
		return house.connections > 5;
	}));
	CHECK(program.read == 0);
	onlyTheOpening(house);
}

// A write was out when the device went away. Its next opening ends that session, so
// the refusal leaves the program free to go to another device.
void afterALostWrite()
{
	const Types types{"thermostat", describe<house::right>()};
	auto first = std::make_unique<House<house::right>>();
	const auto port = first->listener.port();
	Session session;
	shown = &session;
	const auto open = [&](quint16 to) {
		CHECK(session.connectTcpReference(u"127.0.0.1"_s, to));
		CHECK(await([&] {
			return !session.connecting();
		}));
	};
	open(port);
	CHECK(session.ready() && await([&] {
		      return session.identityState() == Session::IdentityState::Known;
	      }));
	unsigned unknown = 0;
	first->holds = true;
	session.endpoint(u"room/Limit"_s).write(&session, 24, [&](const auto& answer) {
		unknown += answer.unknown();
	});
	CHECK(await([&] {
		return house::limit == 24.0F;
	}));
	first.reset();
	CHECK(await([&] {
		return unknown == 1 && !session.ready();
	}));
	CHECK(session.recoveryRequired());
	House<house::kelvin> second{{}, port};
	open(port);
	CHECK(session.refusedDevice() && !session.recoveryRequired());
	House<house::right> other;
	open(other.listener.port());
	CHECK(session.ready());
	shown = nullptr;
}

// A device that is refused is asked for its name, and may not give it.
void withoutAName()
{
	const Types types{"thermostat", describe<house::right>()};
	const auto words =
	    u"This program was built for another firmware. Connected: a device without a name"_s;
	for (const bool goes : {true, false}) {
		House<house::kelvin> house;
		(goes ? house.goesAtIdentity : house.silentAtIdentity) = true;
		Busy program{house.listener.port()};
		program.open();
		CHECK(await([&] {
			return program.over();
		}));
		CHECK(program.session.lastError() == words &&
		      program.session.refusedDevice()->descriptor == describe<house::kelvin>() &&
		      program.session.refusedDevice()->name.isEmpty());
		onlyTheOpening(house);
	}
	// The user gives up while it is being asked: nothing was refused yet.
	House<house::kelvin> house;
	house.silentAtIdentity = true;
	Session session;
	shown = &session;
	CHECK(session.connectTcpReference(u"127.0.0.1"_s, house.listener.port()));
	CHECK(await([&] {
		return house.asked.contains(u"STAT /telemetry/identity.bin"_s);
	}));
	CHECK(session.connecting() && !session.ready() && !session.filesSupported());
	cl::Status status = cl::Status::Ok;
	status = files::stat(session, 0, [](const auto&) noexcept {
	         }).status;
	CHECK(status == cl::Status::NotAdmitted);
	session.disconnect();
	CHECK(!session.connecting() && !session.refusedDevice() && session.lastError().isEmpty());
	shown = nullptr;
}

// Nothing to compare: a program without types reads such a device's files, one
// with types does not use it at all.
void withoutADescription()
{
	static constexpr std::array<std::byte, 3> note{std::byte{1}, std::byte{2}, std::byte{3}};

	struct Bare {
		resource::BytesFile bytes{note};
		resource::FileSystem<1> table{std::array{resource::file("/note.bin", bytes)}};
		std::array<std::byte, 1024> rx{}, tx{};
		alignas(32) std::array<std::byte, house::right.maxScratch()> scratch{};
		telemetry::Workspace workspace{scratch};
		std::unique_ptr<telemetry::integration::tcp::Server> server;
		unsigned received = 0;

		void accept()
		{
			server = std::make_unique<telemetry::integration::tcp::Server>(
			    house::right.view(), workspace, table.view(), rx, tx);
		}

		auto receive(std::span<const std::byte> chunk)
		{
			++received;
			return server->receive(chunk);
		}

		std::span<const std::byte> outgoing(std::uint32_t, bool writable)
		{
			return writable ? server->reply() : std::span<const std::byte>{};
		}

		void sent()
		{
			server->releaseReply();
		}

		void close()
		{
			server->close();
		}

		bool closed() const
		{
			return server->closed();
		}
	} bare;

	qt::DeviceListener listener{bare};
	CHECK(listener.listen());
	{
		Busy program{listener.port()};
		program.open();
		CHECK(await([&] {
			return program.session.filesOnly();
		}));
		CHECK(program.session.limitation() == Session::Limitation::NoDescriptor);
	}
	settle();
	bare.received = 0;
	const Types types{"thermostat", describe<house::right>()};
	Busy program{listener.port()};
	program.open();
	CHECK(await([&] {
		return program.over();
	}));
	CHECK(program.session.lastError() ==
	      u"This program was built with the types of its device, and this one has no description "
	      u"to compare them with: Not a Telemetry device: its file list has no "
	      u"/telemetry/descriptor.bin"_s);
	CHECK(program.session.refusedDevice() &&
	      program.session.refusedDevice()->descriptor.isEmpty() && !program.session.filesOnly());
	settle();
	CHECK(bare.received == 1 && program.attempts == 1);
}

// Which set a connection is held to.
void several()
{
	House<house::right> kitchen;
	House<house::pump> cellar{{"Pump 3", "PU7", "1.5"}};
	const auto opens = [](Session& session, quint16 port) {
		shown = &session;
		if (!session.connectTcpReference(u"127.0.0.1"_s, port))
			return false;
		CHECK(await([&] {
			return !session.connecting();
		}));
		return session.ready();
	};
	{
		// No types, nothing compared; a name that was said has to be there.
		Session session;
		CHECK(session.types().isEmpty() && opens(session, cellar.listener.port()));
		session.setTypes(u"pump"_s);
		CHECK(session.types() == u"pump"_s && session.ready());
		CHECK(!opens(session, cellar.listener.port()) &&
		      session.lastError() ==
		          u"This program has no types called \"pump\": it was built without any"_s);
		// What was open stays open: nothing was tried.
		CHECK(session.ready());
	}
	const Types second{"pump", describe<house::pump>()};
	const Types first{"kitchen", describe<house::right>()};
	const auto sets = qt::deviceTypes();
	CHECK(sets.size() == 2 && sets[0].name == u"kitchen"_s && sets[1].name == u"pump"_s &&
	      sets[0].descriptor == first.description && sets[0].source == u"device/descriptor.bin"_s);
	settle();
	const auto before = kitchen.connections;
	{
		Session session;
		CHECK(session.types().isEmpty() && !opens(session, kitchen.listener.port()));
		CHECK(session.lastError() ==
		      u"This program has the types of several devices: kitchen, pump. Say which of them "
		      u"this connection is for (types), or \"\" for a device used by its names"_s);
		CHECK(!session.refusedDevice() && kitchen.connections == before);
		session.setTypes(u"hall"_s);
		CHECK(!opens(session, kitchen.listener.port()) &&
		      session.lastError() ==
		          u"This program has no types called \"hall\", it has: kitchen, pump"_s);
		session.setTypes(u"kitchen"_s);
		CHECK(opens(session, kitchen.listener.port()));
		// Said for the connections from now on: the open one is what it was.
		session.setTypes(u"pump"_s);
		CHECK(session.ready() && !opens(session, kitchen.listener.port()) &&
		      session.refusedDevice() && session.refusedDevice()->otherDevice);
		// By its names, on purpose.
		session.setTypes(u""_s);
		CHECK(session.types().isEmpty() && opens(session, kitchen.listener.port()));
	}
	{
		// Two connections at once, each held to its own.
		Session a, b;
		a.setTypes(u"kitchen"_s);
		b.setTypes(u"pump"_s);
		settle();
		CHECK(opens(a, kitchen.listener.port()) && opens(b, cellar.listener.port()));
	}
	{
		// Two descriptions under one name: the linker did not see it, the session does.
		const Types again{"pump", describe<house::kelvin>()};
		const Types same{"pump", describe<house::pump>()};
		CHECK(qt::deviceTypes().size() == 3);
		Session session;
		session.setTypes(u"pump"_s);
		CHECK(!opens(session, cellar.listener.port()) &&
		      session.lastError() == u"This program has two sets of types called \"pump\": give "
		                             u"one of them another name"_s);
	}
	CHECK(qt::deviceTypes().size() == 2);
	shown = nullptr;
}

// Code that was built with types is in a program that has none: the linker left the
// description out. No connection begins until somebody says that this is meant.
void leftOut()
{
	House<house::right> house;
	Session session;
	shown = &session;
	CHECK(session.connectTcpReference(u"127.0.0.1"_s, house.listener.port()));
	session.disconnect();
	settle();
	const auto before = house.connections;
	CHECK(qt::detail::expectDeviceTypes() && qt::detail::deviceTypesExpected());
	CHECK(
	    !session.connectTcpReference(u"127.0.0.1"_s, house.listener.port()) &&
	    session.lastError().startsWith(
	        u"This program was built with the types of its device, and they did not come into it"_s) &&
	    !session.refusedDevice());
	settle();
	CHECK(house.connections == before);
	session.setTypes(u""_s);
	CHECK(session.connectTcpReference(u"127.0.0.1"_s, house.listener.port()) && await([&] {
		      return session.ready();
	      }));
	session.disconnect();
	const Types types{"thermostat", describe<house::right>()};
	session.setTypes(u"thermostat"_s);
	CHECK(session.connectTcpReference(u"127.0.0.1"_s, house.listener.port()) && await([&] {
		      return session.ready();
	      }));
	shown = nullptr;
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	anotherDescription();
	updatedWhileInUse();
	overAndOver();
	afterALostWrite();
	withoutAName();
	withoutADescription();
	several();
	CHECK(qt::deviceTypes().isEmpty() && !qt::detail::deviceTypesExpected());
	leftOut(); // the last one: it is true of a program from then on
	std::printf("Refusal: %u checks, 0 failures\n", checks);
	return 0;
}
