// Endpoints by path through a ConnectionSession over real TCP, against the
// native server with its profile: session.endpoint(path) resolved once, a
// whole Field and a member read, writes from a number, text, an enum's name,
// a struct's map and an array's list, a Command with and without a request
// and a Service with its response - none waiting for wake() - and every
// refusal said in words before anything is sent: a misspelt path, a member
// written, a Command written, a Field called, a read-only Field, a value that
// does not fit, an Endpoint of another connection. Then the value
// conversions themselves (qt/Values.hpp) against the same schema. MIT.
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/DeviceListener.hpp>
#include <integration/qt/Values.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QVariantList>
#include <QVariantMap>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace dy = telemetry::integration::dynamic;
namespace cl = telemetry::client;
namespace rt = telemetry::runtime;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Endpoint check %u failed at line %d\n", checks, line);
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

enum class Mode : std::uint8_t {
	Idle,
	Run
};

struct Config {
	std::uint16_t rate;
	bool enabled;
	Mode mode;
};

std::uint32_t count = 7;
float level = 1.5f;
Mode mode = Mode::Idle;
std::int8_t offset = -3;
Config config{100, true, Mode::Idle};
std::array<std::uint16_t, 3> table{1, 2, 3};
unsigned resets = 0;
std::uint16_t lastLevel = 0;

std::uint32_t serial() noexcept
{
	return 0xC0FFEEu;
}

void reset() noexcept
{
	++resets;
}

struct LevelRequest {
	std::uint16_t level;
};

struct Number {
	std::uint32_t value;
};

telemetry::CommandResult setLevel(const LevelRequest& request) noexcept
{
	lastLevel = request.level;
	return telemetry::CommandResult::Executed;
}

Number twice(const Number& request) noexcept
{
	return {request.value * 2};
}

constexpr telemetry::Model model{
    telemetry::group("dev", telemetry::field("Count", count), telemetry::field("Level", level),
                     telemetry::field("Mode", mode), telemetry::field("Offset", offset),
                     telemetry::field("Config", config), telemetry::field("Table", table),
                     telemetry::field<&serial>("Serial")),
    telemetry::group("act", telemetry::command<&reset>("Reset"),
                     telemetry::command<&setLevel>("SetLevel"),
                     telemetry::service<&twice>("Twice"))};

// The device, as an application on a computer serves it.
struct Device {
	tcp::DeviceServer<model, {.rxBytes = 8192, .txBytes = 8192}> server;
	qt::DeviceListener listener{server};

	Device()
	{
		CHECK(listener.listen());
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

// One request at a time, waited for: its result as Qt holds the value.
struct Outcome {
	bool done = false, ok = false;
	QVariant value;
	qint64 milliseconds = 0;
};

template<class Submit>
Outcome run(Submit&& submit)
{
	auto outcome = std::make_shared<Outcome>();
	QElapsedTimer clock;
	clock.start();
	const auto submitted = submit([outcome, &clock](const dy::DynamicResult& result) noexcept {
		outcome->done = true;
		outcome->ok = result.operation.succeeded();
		outcome->milliseconds = clock.elapsed();
		if (result.hasValue())
			outcome->value = qt::toVariant(result.value);
	});
	if (!submitted)
		return {};
	(void)await([&] {
		return outcome->done;
	});
	return *outcome;
}

void endpoints()
{
	Device device;
	qt::ConnectionSession session;
	connectTo(session, device.listener.port());
	unsigned invalidated = 0;
	QObject::connect(&session, &qt::ConnectionSession::dataInvalidated, &session, [&] {
		++invalidated;
	});

	// Resolution: once, by path; a misspelt path says so.
	const auto missing = session.endpoint(QStringLiteral("dev/Cout"));
	CHECK(!missing && missing.status() == dy::PathStatus::NoEndpoint &&
	      missing.problem() == QStringLiteral("No endpoint at path \"dev/Cout\""));
	const auto noMember = session.endpoint(QStringLiteral("dev/Config.speed"));
	CHECK(!noMember && noMember.status() == dy::PathStatus::NoMember);
	const auto countField = session.endpoint(QStringLiteral("dev/Count"));
	CHECK(countField && countField.problem().isEmpty() &&
	      countField.category() == telemetry::descriptor::Category::Field &&
	      countField.writable() && !countField.member());

	// Reads: a whole Field, a member, a struct, an array, a read-only Field.
	auto read = run([&](auto done) {
		return countField.read(done);
	});
	CHECK(read.ok && read.value == QVariant(uint(7)));
	const auto rate = session.endpoint(QStringLiteral("dev/Config.rate"));
	CHECK(rate && rate.member() && !rate.writable());
	read = run([&](auto done) {
		return rate.read(done);
	});
	CHECK(read.ok && read.value == QVariant(uint(100)));
	read = run([&](auto done) {
		return session.endpoint(QStringLiteral("dev/Config")).read(done);
	});
	const auto whole = read.value.toMap();
	CHECK(read.ok && whole.size() == 3 &&
	      whole.value(QStringLiteral("rate")) == QVariant(uint(100)) &&
	      whole.value(QStringLiteral("enabled")) == QVariant(true) &&
	      whole.value(QStringLiteral("mode")) == QVariant(QStringLiteral("Idle")));
	read = run([&](auto done) {
		return session.endpoint(QStringLiteral("dev/Table")).read(done);
	});
	CHECK(read.ok && read.value.toList() == (QVariantList{uint(1), uint(2), uint(3)}));
	const auto serialField = session.endpoint(QStringLiteral("dev/Serial"));
	read = run([&](auto done) {
		return serialField.read(done);
	});
	CHECK(read.ok && read.value == QVariant(uint(0xC0FFEEu)) && !serialField.writable());

	// Writes, through the session: no wake(), well under the idle heartbeat.
	const auto before = invalidated;
	auto written = run([&](auto done) {
		return countField.write(QVariant(42), done);
	});
	CHECK(written.done && written.ok && count == 42 && written.milliseconds < 500);
	CHECK(invalidated == before + 1);
	written = run([&](auto done) {
		return countField.write(QStringLiteral("0x10"), done);
	});
	CHECK(written.ok && count == 16);
	written = run([&](auto done) {
		return session.endpoint(QStringLiteral("dev/Level")).write(QStringLiteral(" 2.25 "), done);
	});
	CHECK(written.ok && level == 2.25f);
	written = run([&](auto done) {
		return session.endpoint(QStringLiteral("dev/Mode")).write(QStringLiteral("Run"), done);
	});
	CHECK(written.ok && mode == Mode::Run);
	written = run([&](auto done) {
		return session.endpoint(QStringLiteral("dev/Offset")).write(-100, done);
	});
	CHECK(written.ok && offset == -100);
	written = run([&](auto done) {
		return session.endpoint(QStringLiteral("dev/Config"))
		    .write(QVariantMap{{QStringLiteral("rate"), 250},
		                       {QStringLiteral("enabled"), QStringLiteral("false")},
		                       {QStringLiteral("mode"), QStringLiteral("Run")}},
		           done);
	});
	CHECK(written.ok && config.rate == 250 && !config.enabled && config.mode == Mode::Run);
	written = run([&](auto done) {
		return session.endpoint(QStringLiteral("dev/Table"))
		    .write(QVariantList{7, QStringLiteral("8"), 9.0}, done);
	});
	CHECK(written.ok && table == (std::array<std::uint16_t, 3>{7, 8, 9}));

	// Refused before anything is sent, each said in words.
	const auto noop = [](const dy::DynamicResult&) noexcept {
	};
	QString problem;
	const auto offsetField = session.endpoint(QStringLiteral("dev/Offset"));
	CHECK(offsetField.write(200, noop, 30000, &problem).status == cl::Status::InvalidArgument &&
	      problem == QStringLiteral("200 is outside -128 to 127") && offset == -100);
	CHECK(countField.write(QStringLiteral("many"), noop, 30000, &problem).status ==
	          cl::Status::InvalidArgument &&
	      problem == QStringLiteral("\"many\" is not a whole number"));
	CHECK(countField.write(1.5, noop, 30000, &problem).status == cl::Status::InvalidArgument &&
	      problem == QStringLiteral("1.5 is not a whole number"));
	CHECK(session.endpoint(QStringLiteral("dev/Mode"))
	              .write(QStringLiteral("Fly"), noop, 30000, &problem)
	              .status == cl::Status::InvalidArgument &&
	      problem == QStringLiteral("\"Fly\" is not one of Idle, Run"));
	const auto configField = session.endpoint(QStringLiteral("dev/Config"));
	CHECK(!configField.write(
	          QVariantMap{{QStringLiteral("rate"), 1}, {QStringLiteral("enabled"), true}}, noop,
	          30000, &problem) &&
	      problem == QStringLiteral("member mode is missing"));
	CHECK(!configField.write(QVariantMap{{QStringLiteral("rate"), 1},
	                                     {QStringLiteral("enabled"), true},
	                                     {QStringLiteral("mode"), 0},
	                                     {QStringLiteral("speed"), 3}},
	                         noop, 30000, &problem) &&
	      problem == QStringLiteral("there is no member speed"));
	CHECK(!configField.write(QVariantMap{{QStringLiteral("rate"), 70000},
	                                     {QStringLiteral("enabled"), true},
	                                     {QStringLiteral("mode"), 0}},
	                         noop, 30000, &problem) &&
	      problem == QStringLiteral("rate: 70000 is outside 0 to 65535") && config.rate == 250);
	CHECK(!session.endpoint(QStringLiteral("dev/Table"))
	           .write(QVariantList{1, 2}, noop, 30000, &problem) &&
	      problem == QStringLiteral("2 values for an array of 3"));
	CHECK(rate.write(5, noop, 30000, &problem).status == cl::Status::InvalidArgument &&
	      problem ==
	          QStringLiteral("\"dev/Config.rate\" is a member: write() takes a whole Field"));
	CHECK(serialField.write(1, noop, 30000, &problem).status == cl::Status::ReadOnly &&
	      problem == QStringLiteral("\"dev/Serial\" is a read-only Field"));
	const auto resetCommand = session.endpoint(QStringLiteral("act/Reset"));
	CHECK(resetCommand.write(1, noop, 30000, &problem).status == cl::Status::InvalidArgument &&
	      problem == QStringLiteral("\"act/Reset\" is a Command: write() takes a Field"));
	CHECK(countField.call(noop, 30000, &problem).status == cl::Status::InvalidArgument &&
	      problem == QStringLiteral("\"dev/Count\" is a Field: call() takes a Command or Service"));
	const auto requestMember = session.endpoint(QStringLiteral("act/SetLevel.level"));
	CHECK(!requestMember && requestMember.status() == dy::PathStatus::MemberOfCall &&
	      requestMember.problem() ==
	          QStringLiteral("\"act/SetLevel.level\" names a member of a Command: only a Field's "
	                         "members are readable"));

	// Commands and a Service.
	auto called = run([&](auto done) {
		return resetCommand.call(done);
	});
	CHECK(called.ok && resets == 1);
	called = run([&](auto done) {
		return session.endpoint(QStringLiteral("act/SetLevel"))
		    .call(QVariantMap{{QStringLiteral("level"), QStringLiteral("12")}}, done);
	});
	CHECK(called.ok && lastLevel == 12);
	CHECK(session.endpoint(QStringLiteral("act/SetLevel")).call(noop, 30000, &problem).status ==
	          cl::Status::InvalidArgument &&
	      problem == QStringLiteral("a struct takes a map of its members") && lastLevel == 12);
	called = run([&](auto done) {
		return session.endpoint(QStringLiteral("act/Twice"))
		    .call(QVariantMap{{QStringLiteral("value"), 21}}, done);
	});
	CHECK(called.ok && called.value.toMap().value(QStringLiteral("value")) == QVariant(uint(42)));

	// Another connection: an Endpoint of the old one is refused, said so.
	session.disconnect();
	CHECK(await([&] {
		return !session.ready();
	}));
	connectTo(session, device.listener.port());
	CHECK(countField.write(1, noop, 30000, &problem).status == cl::Status::NotAdmitted &&
	      problem ==
	          QStringLiteral("\"dev/Count\" was resolved on another connection: resolve it again"));
	written = run([&](auto done) {
		return session.endpoint(QStringLiteral("dev/Count")).write(5, done);
	});
	CHECK(written.ok && count == 5);
	session.disconnect();
	CHECK(await([&] {
		return !session.ready();
	}));
	CHECK(session.endpoint(QStringLiteral("dev/Count")).problem() ==
	      QStringLiteral("not connected to a device"));
}

// The conversions on their own, against the same descriptor's schema.
void conversions()
{
	std::array<rt::RuntimeType, 32> types{};
	std::array<rt::RuntimeMember, 8> members{};
	std::array<rt::RuntimeEnumEntry, 4> enums{};
	std::array<rt::RuntimeCatalog, 8> catalogs{};
	std::array<rt::RuntimeEndpoint, 16> endpointsTable{};
	rt::RuntimeSchemaWorkspace workspace{types, members, enums, catalogs, endpointsTable};
	const auto parsed =
	    rt::RuntimeSchema::parse(decltype(Device::server)::packedDescriptor, workspace);
	CHECK(parsed);
	const auto& schema = parsed.schema;
	const auto typeOf = [&](const char* path) {
		return schema.resolvePath(path).value.endpoint->typeId;
	};
	QByteArray bytes;
	QString problem;
	// A round trip of a struct: the map read back is the map written.
	const QVariantMap written{{QStringLiteral("rate"), 300},
	                          {QStringLiteral("enabled"), true},
	                          {QStringLiteral("mode"), QStringLiteral("Run")}};
	CHECK(qt::encodeValue(schema, typeOf("dev/Config"), written, bytes, &problem) &&
	      problem.isEmpty() && bytes.size() == 4);
	const auto view =
	    schema.view(typeOf("dev/Config"), {reinterpret_cast<const std::byte*>(bytes.constData()),
	                                       static_cast<std::size_t>(bytes.size())});
	CHECK(view);
	const auto back = qt::toVariant(view.value).toMap();
	CHECK(back.value(QStringLiteral("rate")) == QVariant(uint(300)) &&
	      back.value(QStringLiteral("enabled")) == QVariant(true) &&
	      back.value(QStringLiteral("mode")) == QVariant(QStringLiteral("Run")));
	// Booleans, enums by number, floats, refusals that leave out alone.
	const auto before = bytes;
	CHECK(!qt::encodeValue(schema, typeOf("dev/Config"), QVariant(5), bytes, &problem) &&
	      problem == QStringLiteral("a struct takes a map of its members") && bytes == before);
	CHECK(qt::encodeValue(schema, typeOf("dev/Mode"), 1, bytes) && bytes == QByteArray(1, '\1'));
	CHECK(qt::encodeValue(schema, typeOf("dev/Mode"), QStringLiteral("0"), bytes) &&
	      bytes == QByteArray(1, '\0'));
	CHECK(!qt::encodeValue(schema, typeOf("dev/Count"), -1, bytes, &problem) &&
	      problem == QStringLiteral("-1 is outside 0 to 4294967295"));
	CHECK(!qt::encodeValue(schema, typeOf("dev/Level"), 1e300, bytes, &problem) &&
	      problem.startsWith(QStringLiteral("1e+300 is too large for a 32-bit float")));
	CHECK(!qt::encodeValue(schema, typeOf("dev/Level"), QStringLiteral("x"), bytes, &problem) &&
	      problem == QStringLiteral("\"x\" is not a number"));
	CHECK(qt::encodeValue(schema, typeOf("dev/Count"), 4294967295.0, bytes) &&
	      bytes == QByteArray(4, '\xff'));
	CHECK(!qt::encodeValue(schema, typeOf("dev/Count"), 4294967296.0, bytes, &problem) &&
	      problem == QStringLiteral("4294967296 is outside 0 to 4294967295"));
	CHECK(!qt::encodeValue(rt::RuntimeSchema{}, typeOf("dev/Count"), 1, bytes, &problem) &&
	      problem == QStringLiteral("no admitted type to encode with"));
	CHECK(!qt::toVariant(rt::DynamicValueView{}).isValid());
}

// What the callbacks of a set of requests recorded.
struct Tally {
	unsigned reads = 0, writes = 0, calls = 0, failed = 0;

	void read(const dy::DynamicResult& result) noexcept
	{
		++reads;
		failed += !result.operation.succeeded();
	}

	void write(const dy::DynamicResult& result) noexcept
	{
		++writes;
		failed += !result.operation.succeeded();
	}

	void call(const dy::DynamicResult& result) noexcept
	{
		++calls;
		failed += !result.operation.succeeded();
	}
};

// The pattern the documentation shows: requests made from a direct stateChanged
// slot as ready() turns true are accepted and sent after the pass, not refused
// Busy (U1 finding 1).
void submittedFromTheReadySignal()
{
	Device device;
	qt::ConnectionSession session;
	Tally tally;
	bool started = false;
	std::array<cl::Status, 4> status{};
	QObject::connect(&session, &qt::ConnectionSession::stateChanged, &session, [&] {
		if (!session.ready() || started)
			return;
		started = true;
		status[0] = session.endpoint(QStringLiteral("dev/Count"))
		                .read([&](const dy::DynamicResult& r) noexcept {
			                tally.read(r);
		                })
		                .status;
		status[1] = session.endpoint(QStringLiteral("dev/Level"))
		                .write(2.5,
		                       [&](const dy::DynamicResult& r) noexcept {
			                       tally.write(r);
		                       })
		                .status;
		status[2] = session.endpoint(QStringLiteral("act/Reset"))
		                .call([&](const dy::DynamicResult& r) noexcept {
			                tally.call(r);
		                })
		                .status;
		status[3] = session.endpoint(QStringLiteral("dev/Level"))
		                .read([&](const dy::DynamicResult& r) noexcept {
			                tally.read(r);
		                })
		                .status;
	});
	CHECK(session.connectTcpReference(QStringLiteral("127.0.0.1"), device.listener.port()));
	CHECK(await([&] {
		return started;
	}));
	// The two reads are taken; the Command, a second change, waits for its turn
	// to be asked again.
	CHECK(status[0] == cl::Status::Ok && status[1] == cl::Status::Ok &&
	      status[3] == cl::Status::Ok);
	CHECK(await([&] {
		return tally.reads == 2 && tally.writes == 1;
	}));
	CHECK(tally.failed == 0 && level == 2.5f);
	level = 1.5f;
}

// A read is never refused for a change still on its way; a second change is,
// in words; both go through once the first has completed (U1 finding 2).
void readsWhileAChangeIsOut()
{
	Device device;
	qt::ConnectionSession session;
	connectTo(session, device.listener.port());
	Tally tally;
	QString problem;
	const auto levelField = session.endpoint(QStringLiteral("dev/Level"));
	const auto count = session.endpoint(QStringLiteral("dev/Count"));
	const auto reset = session.endpoint(QStringLiteral("act/Reset"));
	const auto write = levelField.write(
	    3.5,
	    [&](const dy::DynamicResult& r) noexcept {
		    tally.write(r);
	    },
	    30000, &problem);
	CHECK(write && problem.isEmpty());
	// Reads of every kind, in the same turn and on the next, while it is out.
	for (int i = 0; i != 2; ++i) {
		CHECK(count.read([&](const dy::DynamicResult& r) noexcept {
			tally.read(r);
		}));
		CHECK(session.readFieldValue(0, [&](const dy::DynamicResult& r) noexcept {
			tally.read(r);
		}));
		if (i == 0)
			QCoreApplication::processEvents();
	}
	// A second change says why it was not taken.
	const auto second = levelField.write(
	    4.5,
	    [&](const dy::DynamicResult&) noexcept {
	    },
	    30000, &problem);
	CHECK(!second && second.status == cl::Status::Busy &&
	      problem == QStringLiteral("another change is still on its way"));
	problem.clear();
	const auto called = reset.call(
	    [&](const dy::DynamicResult&) noexcept {
	    },
	    30000, &problem);
	CHECK(!called && called.status == cl::Status::Busy && !problem.isEmpty());
	CHECK(await([&] {
		return tally.writes == 1 && tally.reads == 4;
	}));
	CHECK(tally.failed == 0);
	// Completed, the next change is taken.
	problem.clear();
	CHECK(reset.call(
	    [&](const dy::DynamicResult& r) noexcept {
		    tally.call(r);
	    },
	    30000, &problem));
	CHECK(await([&] {
		return tally.calls == 1;
	}));
	::level = 1.5f;
}

// Every refusal before anything is sent says why, a read's included (U1 finding 2).
void refusalsHaveWords()
{
	Device device;
	qt::ConnectionSession session;
	connectTo(session, device.listener.port());
	const auto countField = session.endpoint(QStringLiteral("dev/Count"));
	const auto memberField = session.endpoint(QStringLiteral("dev/Config.rate"));
	const auto command = session.endpoint(QStringLiteral("act/Reset"));
	const auto none = [](const dy::DynamicResult&) noexcept {
	};
	QString problem;
	CHECK(!command.read(none, 30000, &problem) && !problem.isEmpty());
	problem.clear();
	CHECK(!countField.read(none, 0, &problem) && !problem.isEmpty());
	problem.clear();
	CHECK(!memberField.read(none, 0, &problem) && !problem.isEmpty());
	// A Field that does not resolve says so, naming the path.
	const auto missing = session.endpoint(QStringLiteral("dev/Cout"));
	problem.clear();
	CHECK(!missing.read(none, 30000, &problem) && problem.contains(QStringLiteral("dev/Cout")));
	// The connection gone: each kind of request, each with words.
	session.disconnect();
	for (int i = 0; i != 3; ++i) {
		problem.clear();
		const auto refused = i == 0   ? countField.read(none, 30000, &problem)
		                     : i == 1 ? countField.write(5, none, 30000, &problem)
		                              : command.call(none, 30000, &problem);
		CHECK(!refused && refused.status != cl::Status::Ok && !problem.isEmpty());
	}
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	endpoints();
	conversions();
	submittedFromTheReadySignal();
	readsWhileAChangeIsOut();
	refusalsHaveWords();
	std::printf("Endpoint: %u checks, 0 failures\n", checks);
	return 0;
}
