// One shape of answer for a value by path (qt/Answer.hpp), over real TCP:
// read<T>(asker, done), write(asker, value, done), call<T>(asker, request, done).
// Each request is answered once, on a turn of the event loop of its own, while
// its asker lives; busy, refused by the device and lost are told apart, and
// nothing is sent twice; the program's own mistakes are in Qt's log once. MIT.
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/DeviceListener.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <telemetry/Telemetry.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QStringList>
#include <QThread>
#include <QVariantList>
#include <QVariantMap>
#include <array>
#include <concepts>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace dy = telemetry::integration::dynamic;
namespace cl = telemetry::client;
using namespace Qt::StringLiterals;

namespace {
unsigned checks = 0;
// What Qt's log says.
QStringList logged;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Answer check %u failed at line %d; the log: %s\n", checks, line,
		             qUtf8Printable(logged.join(u'\n')));
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

void turn()
{
	QCoreApplication::processEvents();
	QThread::msleep(1);
}

bool await(const std::function<bool()>& done, int milliseconds = 5000)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds)
		turn();
	return done();
}

// Long enough for anything that should not come to come.
void settle()
{
	(void)await(
	    [] {
		    return false;
	    },
	    60);
}

void keepLog(QtMsgType type, const QMessageLogContext&, const QString& text)
{
	if (type == QtFatalMsg) {
		std::printf("%s\n", qUtf8Printable(text));
		std::fflush(stdout);
		std::_Exit(42);
	}
	logged.append(text);
}

enum class Mode : std::uint8_t {
	Off,
	Auto
};

struct Settings {
	float target;
	Mode mode;
};

float temperature = 21.5f, gain = 1.0f;
std::uint32_t big = 4'000'000'000u;
std::int16_t trim = 300;
bool heating = true;
Mode mode = Mode::Auto;
Settings settings{20.0f, Mode::Auto};
std::array<std::uint16_t, 3> table{1, 2, 3};
unsigned writes = 0, restarts = 0;
float limit = 22.0f;

telemetry::WriteResult setLimit(float next) noexcept
{
	++writes;
	if (!(next >= 5 && next <= 30))
		return telemetry::WriteResult::InvalidValue;
	limit = next;
	return telemetry::WriteResult::Applied;
}

float getTemperature() noexcept
{
	return temperature;
}

float getLimit() noexcept
{
	return limit;
}

struct Pair {
	std::int32_t a, b;
};

struct Sum {
	std::int32_t value;
};

telemetry::CommandResult restart() noexcept
{
	++restarts;
	return telemetry::CommandResult::Accepted;
}

telemetry::CommandResult never() noexcept
{
	return telemetry::CommandResult::Busy;
}

Sum add(const Pair& pair) noexcept
{
	return {pair.a + pair.b};
}

constexpr telemetry::Model model{
    telemetry::group("room", telemetry::field<&getTemperature>("Temperature"),
                     telemetry::field<&getLimit, &setLimit>("Limit"),
                     telemetry::field("Gain", gain), telemetry::field("Big", big),
                     telemetry::field("Trim", trim), telemetry::field("Heating", heating),
                     telemetry::field("Mode", mode), telemetry::field("Settings", settings),
                     telemetry::field("Table", table)),
    telemetry::group("system", telemetry::command<&restart>("Restart"),
                     telemetry::command<&never>("Never"), telemetry::service<&add>("Add"))};

// The device, and a hand on its line: replies held back, or the line cut
// before a reply leaves.
struct Device {
	tcp::DeviceServer<model, {.rxBytes = 2048, .txBytes = 2048}> server;
	bool hold = false;
	qt::DeviceListener listener{*this};

	Device()
	{
		CHECK(listener.listen());
	}

	void accept()
	{
		server.accept();
	}

	tcp::FeedResult receive(std::span<const std::byte> bytes)
	{
		return server.receive(bytes);
	}

	std::span<const std::byte> outgoing(std::uint32_t now, bool writable)
	{
		return hold ? std::span<const std::byte>{} : server.outgoing(now, writable);
	}

	void sent()
	{
		server.sent();
	}

	void close()
	{
		server.close();
	}

	bool closed() const
	{
		return server.closed();
	}
};

void connectTo(qt::ConnectionSession& session, Device& device)
{
	CHECK(session.connectTcpReference(u"127.0.0.1"_s, device.listener.port()));
	CHECK(await([&] {
		return session.ready() || !session.lastError().isEmpty();
	}));
	CHECK(session.ready());
	// The files read as a connection opens are out of the way.
	CHECK(await([&] {
		return session.identityState() != qt::ConnectionSession::IdentityState::Reading;
	}));
}

// Everything an answer says, kept.
struct Told {
	unsigned times = 0;
	bool done = false, busy = false, refused = false, unknown = false;
	QString problem;
	QVariant value;
};

template<class T>
auto into(Told& told)
{
	return [&told](const qt::Answer<T>& answer) {
		++told.times;
		told.done = bool(answer);
		told.busy = answer.busy();
		told.refused = answer.refused();
		told.unknown = answer.unknown();
		told.problem = answer.problem();
		if constexpr (!std::is_void_v<T>)
			if (answer)
				told.value = QVariant::fromValue(answer.value());
		CHECK(told.done == told.problem.isEmpty());
	};
}

// Asks, sees that nothing was told on the same turn, and waits for the answer.
template<class T, class Ask>
Told answer(Ask&& ask)
{
	Told told;
	ask(into<T>(told));
	CHECK(told.times == 0);
	CHECK(await([&] {
		return told.times != 0;
	}));
	settle();
	CHECK(told.times == 1);
	return told;
}

template<class T>
Told read(const qt::ConnectionSession& session, const QObject& asker, const char* path)
{
	return answer<T>([&](auto done) {
		session.endpoint(QString::fromLatin1(path)).read<T>(&asker, std::move(done));
	});
}

// Today's calls keep their meaning beside the new ones: a 0 is a value and no
// asker, and an asker is never a value or a callback.
using Old = void (*)(const dy::DynamicResult&) noexcept;
using New = void (*)(const qt::Answer<void>&);
using E = qt::ConnectionSession::Endpoint;
static_assert(std::same_as<decltype(std::declval<E>().write(0, Old{})), cl::Submission>);
static_assert(std::same_as<decltype(std::declval<E>().write(1.5, Old{}, 5u)), cl::Submission>);
static_assert(std::same_as<decltype(std::declval<E>().read(Old{}, 5u)), cl::Submission>);
static_assert(std::same_as<decltype(std::declval<E>().call(Old{})), cl::Submission>);
static_assert(std::same_as<decltype(std::declval<E>().call(5, Old{})), cl::Submission>);
static_assert(
    std::same_as<decltype(std::declval<E>().call(QVariant{}, Old{}, 5u)), cl::Submission>);
using Q = QCoreApplication; // a class of a QObject
static_assert(std::same_as<decltype(std::declval<E>().write((Q*)nullptr, 5)), void>);
static_assert(std::same_as<decltype(std::declval<E>().write((const Q*)nullptr, 5, New{})), void>);
static_assert(std::same_as<decltype(std::declval<E>().call((Q*)nullptr)), void>);
static_assert(std::same_as<decltype(std::declval<E>().call((Q*)nullptr, 5u)), void>);
static_assert(std::same_as<decltype(std::declval<E>().call((Q*)nullptr, New{})), void>);
static_assert(std::same_as<decltype(std::declval<E>().call((Q*)nullptr, New{}, 5u)), void>);
static_assert(std::same_as<decltype(std::declval<E>().call((Q*)nullptr, 5, New{}, 5u)), void>);
static_assert(std::same_as<decltype(std::declval<E>().read((Q*)nullptr,
                                                           [](const auto&) {
                                                           })),
                           void>);

// Every shape a value has, read, written and called with.
void values()
{
	Device device;
	qt::ConnectionSession session;
	connectTo(session, device);
	const QObject self;
	CHECK(read<float>(session, self, "room/Temperature").value == QVariant(21.5f));
	CHECK(read<double>(session, self, "room/Temperature").value == QVariant(21.5));
	CHECK(read<double>(session, self, "room/Big").value == QVariant(4e9));
	CHECK(read<std::uint32_t>(session, self, "room/Big").value == QVariant(4'000'000'000u));
	CHECK(read<std::int64_t>(session, self, "room/Big").value.toLongLong() == 4'000'000'000);
	CHECK(read<bool>(session, self, "room/Heating").value == QVariant(true));
	CHECK(read<QString>(session, self, "room/Mode").value == QVariant(u"Auto"_s));
	CHECK(read<QString>(session, self, "room/Temperature").value == QVariant(u"21.5"_s));
	CHECK(read<QString>(session, self, "room/Settings.mode").value == QVariant(u"Auto"_s));
	CHECK(read<float>(session, self, "room/Settings.target").value == QVariant(20.0f));
	CHECK(read<int>(session, self, "room/Table[1]").value == QVariant(2));
	CHECK(read<QVariantMap>(session, self, "room/Settings").value.toMap().size() == 2);
	CHECK(read<QVariantList>(session, self, "room/Table").value.toList() ==
	      (QVariantList{1u, 2u, 3u}));
	// Without <T>: whatever it is, as the old calls give it.
	Told any = answer<QVariant>([&](auto done) {
		session.endpoint(u"room/Temperature"_s).read(&self, std::move(done));
	});
	CHECK(any.done && any.value == QVariant(21.5f));

	const auto write = [&](const char* path, auto&& value) {
		return answer<void>([&](auto done) {
			session.endpoint(QString::fromLatin1(path)).write(&self, value, std::move(done));
		});
	};
	CHECK(write("room/Limit", 24.5).done && limit == 24.5f);
	CHECK(write("room/Limit", 25).done && limit == 25.0f);
	CHECK(write("room/Limit", "26.5").done && limit == 26.5f);
	CHECK(write("room/Big", std::uint64_t{7}).done && big == 7);
	CHECK(write("room/Big", std::int64_t{8}).done && big == 8);
	CHECK(write("room/Trim", std::int8_t{-9}).done && trim == -9);
	CHECK(write("room/Heating", false).done && !heating);
	CHECK(write("room/Mode", "Off").done && mode == Mode::Off);
	CHECK(write("room/Settings", QVariantMap{{u"target"_s, 19}, {u"mode"_s, u"Off"_s}}).done &&
	      settings.target == 19.0f && settings.mode == Mode::Off);
	CHECK(write("room/Table", QVariantList{4, 5, 6}).done && table[2] == 6);

	const auto before = restarts;
	CHECK(answer<void>([&](auto done) {
		      session.endpoint(u"system/Restart"_s).call(&self, std::move(done));
	      }).done &&
	      restarts == before + 1);
	const auto sum = session.endpoint(u"system/Add"_s);
	const auto added = answer<QVariantMap>([&](auto done) {
		sum.call<QVariantMap>(&self, QVariantMap{{u"a"_s, 3}, {u"b"_s, 4}}, std::move(done));
	});
	CHECK(added.done && added.value.toMap().value(u"value"_s) == QVariant(7));
	// Its response is left when nobody asks for it.
	CHECK(answer<void>([&](auto done) {
		      sum.call(&self, QVariantMap{{u"a"_s, 1}, {u"b"_s, 1}}, std::move(done));
	      }).done);

	temperature = 21.5f, limit = 22.0f, big = 4'000'000'000u, trim = 300, heating = true;
	mode = Mode::Auto, settings = {20.0f, Mode::Auto}, table = {1, 2, 3};
	CHECK(logged.isEmpty());
}

// Read, change, write, straight from the answer, over and over: the answer has
// a turn of its own, so the session is never busy with the one before.
void straightFromTheAnswer()
{
	Device device;
	qt::ConnectionSession session;
	connectTo(session, device);
	const QObject self;
	limit = 10;
	const auto before = writes;
	QStringList problems;
	int rounds = 0;
	const auto field = session.endpoint(u"room/Limit"_s);
	std::function<void()> warmer = [&] {
		field.read<float>(&self, [&](const auto& now) {
			if (!now)
				return problems.append(now.problem());
			field.write(&self, now.value() + 0.5F, [&](const auto& answer) {
				if (!answer)
					return problems.append(answer.problem());
				if (++rounds != 20)
					warmer();
			});
		});
	};
	warmer();
	CHECK(await([&] {
		return rounds == 20 || !problems.isEmpty();
	}));
	CHECK(problems.isEmpty() && limit == 20.0f && writes == before + 20);
	limit = 22;
}

// An asker that is gone is not told; what it asked for is done all the same.
void theAskerIsGone()
{
	Device device;
	qt::ConnectionSession session;
	connectTo(session, device);
	Told told;
	const auto field = session.endpoint(u"room/Limit"_s);
	{
		QObject gone; // before the request has even left
		field.write(&gone, 23, into<void>(told));
	}
	CHECK(await([&] {
		return limit == 23.0f;
	}));
	settle();
	auto later = std::make_unique<QObject>(); // while the answer is on its way
	device.hold = true;
	field.write(later.get(), 24, into<void>(told));
	CHECK(await([&] {
		return limit == 24.0f;
	}));
	later.reset();
	device.hold = false;
	device.listener.poll();
	settle();
	// With the answer already queued for it.
	auto last = std::make_unique<QObject>();
	session.endpoint(u"room/Nothing"_s).read<float>(last.get(), into<float>(told));
	last.reset();
	settle();
	QObject* nobody = nullptr;
	field.write(nobody, 25, into<void>(told));
	CHECK(await([&] {
		return limit == 25.0f;
	}));
	settle();
	CHECK(told.times == 0);
	logged.clear();
	limit = 22;
}

// Busy, the device's no and a lost answer are three different things.
void toldApart()
{
	Device device;
	qt::ConnectionSession session;
	connectTo(session, device);
	const QObject self;
	const auto field = session.endpoint(u"room/Limit"_s);
	const auto before = writes;

	// A second change while the first is out: not sent, and it says so.
	device.hold = true;
	Told first, second, readBeside;
	field.write(&self, 24, into<void>(first));
	field.write(&self, 25, into<void>(second));
	session.endpoint(u"room/Gain"_s).read<float>(&self, into<float>(readBeside));
	CHECK(await([&] {
		return second.times == 1;
	}));
	CHECK(second.busy && !second.done && !second.refused && !second.unknown &&
	      second.problem == u"another change is still on its way"_s && first.times == 0);
	device.hold = false;
	device.listener.poll();
	CHECK(await([&] {
		return first.times == 1 && readBeside.times == 1;
	}));
	settle();
	CHECK(first.done && readBeside.done && limit == 24.0f && writes == before + 1);

	// The device says no: to a value, and to a Command.
	auto no = answer<void>([&](auto done) {
		field.write(&self, 99, std::move(done));
	});
	CHECK(no.refused && !no.busy && !no.unknown &&
	      no.problem == u"the device does not take this value"_s && limit == 24.0f);
	no = answer<void>([&](auto done) {
		session.endpoint(u"system/Never"_s).call(&self, std::move(done));
	});
	CHECK(no.refused && !no.busy && no.problem == u"the device is busy with something else"_s);

	// The line is cut once the device has the write and before it answers.
	device.hold = true;
	const auto sent = writes;
	Told lost, waiting, asked;
	field.write(&self, 28, into<void>(lost));
	session.endpoint(u"room/Gain"_s).read<float>(&self, into<float>(waiting));
	CHECK(await([&] {
		return writes == sent + 1;
	}));
	device.listener.disconnectClient();
	CHECK(await([&] {
		return lost.times == 1 && waiting.times == 1;
	}));
	CHECK(lost.unknown && !lost.done && !lost.busy && !lost.refused &&
	      lost.problem == u"no answer came: it may have been done"_s);
	CHECK(!waiting.done && !waiting.unknown && !waiting.busy && !waiting.refused &&
	      waiting.problem == u"the connection was lost before the answer"_s);

	// Nothing repeats it, the next connection to the same device included.
	field.write(&self, 21, into<void>(asked));
	CHECK(await([&] {
		return asked.times == 1;
	}));
	CHECK(!asked.done && !asked.unknown && !asked.problem.isEmpty());
	device.hold = false;
	CHECK(await([&] {
		return !session.ready();
	}));
	connectTo(session, device);
	settle();
	CHECK(writes == sent + 1 && limit == 28.0f && lost.times == 1);
	// The Endpoint of the connection before says so and writes nothing.
	const auto old = answer<void>([&](auto done) {
		field.write(&self, 21, std::move(done));
	});
	CHECK(!old.done && old.problem.contains(u"resolve it again"_s) && writes == sent + 1);

	// The same when no answer comes in time; a read then only got no answer.
	device.hold = true;
	const auto late = answer<void>([&](auto done) {
		session.endpoint(u"room/Limit"_s).write(&self, 27, std::move(done), 200);
	});
	CHECK(late.unknown && writes == sent + 2);
	device.hold = false;
	CHECK(await([&] {
		return !session.ready();
	}));
	connectTo(session, device);
	device.hold = true;
	const auto silent = answer<float>([&](auto done) {
		session.endpoint(u"room/Limit"_s).read<float>(&self, std::move(done), 200);
	});
	CHECK(!silent.done && !silent.unknown &&
	      silent.problem == u"the device did not answer in time"_s);
	CHECK(logged.isEmpty());
	limit = 22;
}

// Each request is answered once when the program ends the connection, or
// deletes the session, with some sent, some waiting and some refused.
void onceWhateverHappens()
{
	for (const bool deleted : {false, true}) {
		Device device;
		const QObject self;
		auto session = std::make_unique<qt::ConnectionSession>();
		connectTo(*session, device);
		device.hold = true;
		std::array<Told, 6> reads;
		Told write, call, unheard;
		const auto before = writes;
		session->endpoint(u"room/Limit"_s).write(&self, 23, into<void>(write));
		for (auto& told : reads)
			session->endpoint(u"room/Gain"_s).read<float>(&self, into<float>(told));
		session->endpoint(u"system/Restart"_s).call(&self, into<void>(call));
		CHECK(await([&] {
			return writes == before + 1;
		}));
		if (deleted)
			session.reset();
		else
			session->disconnect();
		CHECK(await([&] {
			return write.times == 1 && call.times == 1 && reads.back().times == 1;
		}));
		settle();
		CHECK(write.times == 1 && write.unknown && call.times == 1 && call.busy);
		for (const auto& told : reads)
			CHECK(told.times == 1 && !told.done && !told.unknown);
		if (session)
			session->endpoint(u"room/Gain"_s).read<float>(&self, into<float>(unheard));
		else
			qt::ConnectionSession::Endpoint{}.read<float>(&self, into<float>(unheard));
		CHECK(await([&] {
			return unheard.times == 1;
		}));
		CHECK(!unheard.done && unheard.problem == u"not connected to a device"_s);
	}
	CHECK(logged.isEmpty());
	limit = 22;
}

// A wrong path, type or value of the program's: in words, before anything is
// sent, and once in Qt's log though nobody looks at the answer.
void mistakes()
{
	Device device;
	qt::ConnectionSession session;
	// Looked up too early, it stays without a device, and says what to do.
	const auto early = session.endpoint(u"room/Limit"_s);
	connectTo(session, device);
	const QObject self;
	const auto nobody = [](const auto&) {
	};
	const auto once = [&](const QString& line, const std::function<void()>& ask) {
		logged.clear();
		for (int i = 0; i != 3; ++i)
			ask();
		settle();
		CHECK(logged == QStringList{u"Telemetry: "_s + line});
	};
	const auto refusedTimes = writes;
	once(u"\"room/Limit\" was looked up before the device was connected: call endpoint() again"_s,
	     [&] {
		     early.read<float>(&self, nobody);
	     });
	once(u"No endpoint at path \"room/Temprature\""_s, [&] {
		session.endpoint(u"room/Temprature"_s).read<float>(&self, nobody);
	});
	once(u"\"room/Temperature\" gives a number with a fraction: take it as float or double"_s, [&] {
		session.endpoint(u"room/Temperature"_s).read<int>(&self, nobody);
	});
	once(u"\"room/Mode\" gives one of a list of names: take it as QString"_s, [&] {
		session.endpoint(u"room/Mode"_s).read<int>(&self, nobody);
	});
	once(u"\"room/Settings\" gives a struct: take it as QVariantMap"_s, [&] {
		session.endpoint(u"room/Settings"_s).read<QString>(&self, nobody);
	});
	once(u"\"room/Table\" gives an array: take it as QVariantList"_s, [&] {
		session.endpoint(u"room/Table"_s).read<float>(&self, nobody);
	});
	once(u"\"room/Heating\" gives true or false: take it as bool"_s, [&] {
		session.endpoint(u"room/Heating"_s).read<float>(&self, nobody);
	});
	once(u"\"room/Gain\": \"warm\" is not a number"_s, [&] {
		session.endpoint(u"room/Gain"_s).write(&self, "warm", nobody);
	});
	once(u"\"system/Restart\" is a Command: read() takes a Field"_s, [&] {
		session.endpoint(u"system/Restart"_s).read<float>(&self, nobody);
	});
	once(u"\"system/Never\" gives no value: call it without a type"_s, [&] {
		session.endpoint(u"system/Never"_s).call<int>(&self, nobody);
	});
	once(u"\"system/Add\" gives a struct: take it as QVariantMap"_s, [&] {
		session.endpoint(u"system/Add"_s)
		    .call<int>(&self, QVariantMap{{u"a"_s, 1}, {u"b"_s, 1}}, nobody);
	});
	once(u"\"room/Trim\": 70000 is outside -32768 to 32767"_s, [&] {
		session.endpoint(u"room/Trim"_s).write(&self, 70000);
	});
	// Each mistake once, not each path: nobody looks at these three, and none is lost.
	logged.clear();
	for (int i = 0; i != 2; ++i) {
		session.endpoint(u"room/Gain"_s).write(&self, "warm");
		session.endpoint(u"room/Trim"_s).write(&self, 70000);
		session.endpoint(u"room/Trim"_s).write(&self, 80000);
		session.endpoint(u"room/Trim"_s).write(&self, "cold");
	}
	settle();
	CHECK(logged.size() == 2 && logged[0].contains(u"80000 is outside"_s) &&
	      logged[1].contains(u"cold"_s));
	// Text for a whole number is decimal, a leading zero too, or 0x for hex.
	for (const auto& [text, value] :
	     {std::pair{"010", 10}, {"-010", -10}, {"0x10", 16}, {"-0X10", -16}, {"+7", 7}, {"0", 0}}) {
		Told wrote;
		session.endpoint(u"room/Trim"_s).write(&self, text, into<void>(wrote));
		CHECK(await([&] {
			return wrote.times != 0;
		}));
		CHECK(wrote.done && trim == value);
	}
	// And a program that makes a new one at every turn does not fill the log.
	logged.clear();
	for (int i = 0; i != 1000; ++i)
		session.endpoint(u"room/Trim"_s).write(&self, 100000 + i);
	settle();
	CHECK(logged.size() > 50 && logged.size() < 300 &&
	      logged.back().contains(u"no more of them"_s));
	session.disconnect();
	CHECK(await([&] {
		return !session.ready();
	}));
	connectTo(session, device);
	// A Command is not run for a value it does not have, whatever value would do.
	const auto restartedTimes = restarts;
	const auto valueless = answer<QVariant>([&](auto done) {
		session.endpoint(u"system/Restart"_s).call<QVariant>(&self, std::move(done));
	});
	CHECK(restarts == restartedTimes && !valueless.done &&
	      valueless.problem == u"\"system/Restart\" gives no value: call it without a type"_s);
	CHECK(writes == refusedTimes);

	// The asker hears the same words.
	const auto told = read<int>(session, self, "room/Temperature");
	CHECK(!told.done && !told.busy && !told.refused && !told.unknown &&
	      told.problem ==
	          u"\"room/Temperature\" gives a number with a fraction: take it as float or double"_s);
	// A type that holds some of the Field's values and not this one: only the asker.
	logged.clear();
	big = 4'000'000'000u;
	const auto large = read<int>(session, self, "room/Big");
	CHECK(!large.done &&
	      large.problem == u"4000000000 does not fit the type it was asked for in"_s);
	// A whole number as a number with a fraction: as it is, or not at all.
	big = 16'777'216;
	CHECK(read<float>(session, self, "room/Big").value == 16777216.0f);
	big = 16'777'217;
	const auto between = read<float>(session, self, "room/Big");
	CHECK(!between.done &&
	      between.problem == u"16777217 does not fit the type it was asked for in"_s);
	CHECK(read<double>(session, self, "room/Big").value == 16777217.0);
	{
		using qt::detail::take;
		double real = 0;
		CHECK(take(QVariant(9007199254740992LL), real) && real == 9007199254740992.0);
		CHECK(!take(QVariant(-9007199254740993LL), real) &&
		      !take(QVariant(9007199254740993ULL), real));
		CHECK(!take(QVariant(std::numeric_limits<qlonglong>::max()), real) &&
		      !take(QVariant(std::numeric_limits<qulonglong>::max()), real));
		CHECK(take(QVariant(std::numeric_limits<qlonglong>::min()), real) &&
		      real == -9223372036854775808.0);
		float small = 0;
		CHECK(take(QVariant(0.1), small) && small == 0.1f);
	}
	CHECK(logged.isEmpty());

	// Nobody listens: a request that was not done is in the log, whoever's fault it is.
	session.endpoint(u"room/Limit"_s).write(&self, 99);
	CHECK(await([&] {
		return !logged.isEmpty();
	}));
	CHECK(logged ==
	      QStringList{u"Telemetry: \"room/Limit\": the device does not take this value"_s});
	session.endpoint(u"room/Limit"_s).write(&self, 23);
	session.endpoint(u"system/Restart"_s).call(&self);
	CHECK(await([&] {
		return limit == 23.0f;
	}));
	settle();
	CHECK(logged.size() == 2 && logged.back().contains(u"\"system/Restart\": another change"_s));

	// Today's calls log nothing, and a new connection says a mistake again.
	logged.clear();
	QString problem;
	CHECK(!session.endpoint(u"room/Temprature"_s)
	           .read(
	               [](const dy::DynamicResult&) noexcept {
	               },
	               30000, &problem) &&
	      !problem.isEmpty() && logged.isEmpty());
	session.disconnect();
	CHECK(await([&] {
		return !session.ready();
	}));
	connectTo(session, device);
	once(u"No endpoint at path \"room/Temprature\""_s, [&] {
		session.endpoint(u"room/Temprature"_s).read<float>(&self, nobody);
	});
	logged.clear();
	limit = 22;
}

// The words of each code are for the code the device means by it.
void wordsOfTheCodes()
{
	const auto words = [](cl::Operation operation, auto code) {
		cl::ResultView result{.operation = operation};
		if constexpr (std::same_as<decltype(code), telemetry::DispatchStatus>)
			result.dispatch = static_cast<std::uint8_t>(code);
		else
			result.endpointStatus = static_cast<std::uint8_t>(code);
		return qt::detail::whyNot(result);
	};
	const auto absent = u"the device does not have it"_s;
	const auto gone = u"it is not available on the device now"_s;
	const auto busy = u"the device is busy with something else"_s;
	const auto failed = u"it failed on the device"_s;
	using D = telemetry::DispatchStatus;
	using W = telemetry::WriteResult;
	using C = telemetry::CommandResult;
	using S = telemetry::ServiceStatus;
	constexpr auto read = cl::Operation::FieldRead, write = cl::Operation::FieldWrite,
	               command = cl::Operation::Command, service = cl::Operation::Service;
	CHECK(words(read, D::Ok).isEmpty() && words(read, D::NotFound) == absent &&
	      words(read, D::InvalidPayload) == u"the device could not read the request"_s &&
	      words(read, D::BufferTooSmall) == u"the answer is too large for the device to send"_s &&
	      words(read, D::WorkspaceTooSmall) == u"the device has too little memory for it"_s &&
	      words(read, D::InternalError) == u"the device refused it (code 8)"_s &&
	      words(read, D::Unavailable) == gone);
	// What comes after the device has begun is not a refusal: it may have been done.
	for (const auto operation : {write, command, service}) {
		const auto maybe = u": it may have been done"_s;
		CHECK(words(operation, D::InternalError) == u"the device failed while doing it"_s + maybe &&
		      words(operation, D::BufferTooSmall) ==
		          u"the answer is too large for the device to send"_s + maybe &&
		      words(operation, D::WorkspaceTooSmall) ==
		          u"the device has too little memory for it"_s + maybe &&
		      words(operation, D::NotFound) == absent);
		dy::DynamicResult result;
		result.operation = {.operation = operation,
		                    .dispatch = static_cast<std::uint8_t>(D::InternalError)};
		const auto answer = qt::detail::Answering::of<void>(result);
		CHECK(!answer && answer.unknown() && !answer.refused());
		result.operation.dispatch = static_cast<std::uint8_t>(D::NotFound);
		const auto none = qt::detail::Answering::of<void>(result);
		CHECK(!none && !none.unknown() && none.refused());
	}
	CHECK(words(write, W::Applied).isEmpty() && words(write, W::NotFound) == absent &&
	      words(write, W::ReadOnly) == u"the device does not let it be written"_s &&
	      words(write, W::InvalidValue) == u"the device does not take this value"_s &&
	      words(write, W::Busy) == busy && words(write, W::Unavailable) == gone);
	const auto arguments = u"the device does not take these arguments"_s;
	CHECK(words(command, C::Executed).isEmpty() && words(command, C::Accepted).isEmpty() &&
	      words(command, C::NotFound) == absent && words(command, C::Unavailable) == gone &&
	      words(command, C::ArgumentCountMismatch) == u"the device expects other arguments"_s &&
	      words(command, C::InvalidValue) == arguments && words(command, C::Busy) == busy &&
	      words(command, C::Failed) == failed);
	CHECK(words(service, S::Ok).isEmpty() && words(service, S::InvalidArgument) == arguments &&
	      words(service, S::Unavailable) == gone && words(service, S::Busy) == busy &&
	      words(service, S::Failed) == failed);
	// The next number of each, of a device made later: it says so and gives the
	// number. Whether a write or a call was done, nobody knows.
	const auto later = [](int number) {
		return QStringLiteral("the device reported an error this program does not know (number %1)")
		    .arg(number);
	};
	const auto maybe = u": it may have been done"_s;
	CHECK(words(read, static_cast<D>(10)) == later(10) &&
	      words(write, static_cast<D>(10)) == later(10) + maybe &&
	      words(write, static_cast<W>(6)) == later(6) + maybe &&
	      words(command, static_cast<C>(8)) == later(8) + maybe &&
	      words(service, static_cast<S>(5)) == later(5) + maybe);
}

// value() of an answer that has none ends the program and says why.
[[noreturn]] void valueOfNone()
{
	const QObject self;
	bool told = false;
	qt::ConnectionSession::Endpoint{}.read<float>(&self, [&](const auto& answer) {
		told = true;
		(void)answer.value();
	});
	(void)await([&] {
		return told;
	});
	std::exit(1);
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	qInstallMessageHandler(keepLog);
	if (argc > 1 && std::string_view{argv[1]} == "--value-of-none")
		valueOfNone();
	wordsOfTheCodes();
	values();
	straightFromTheAnswer();
	theAskerIsGone();
	toldApart();
	onceWhateverHappens();
	mistakes();
	std::printf("Answer: %u checks, 0 failures\n", checks);
	return 0;
}
