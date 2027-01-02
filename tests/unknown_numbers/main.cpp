// A device that answers with a number this program does not know: that request
// failed, and nothing else did. Over TCP and over a serial line. MIT.
#include "Device.hpp"

#include <integration/files/Client.hpp>
#include <integration/qt/ConnectionSession.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/SubscribeWire.hpp>
#if __has_include(<wire/ListWire.hpp>)
#include <wire/ListWire.hpp>
#define PUSHES_A_LIST 1
#endif
#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QThread>
#include <QtCore/QVariantMap>
#include <array>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {
using namespace lost_answers;
namespace qt = telemetry::integration::qt;
namespace cl = telemetry::client;
namespace ew = telemetry::protocol::encoded;
namespace files = telemetry::integration::files;
using Bytes = std::vector<std::byte>;
using Session = qt::ConnectionSession;

unsigned counted = 0, failed = 0;

bool await(const std::function<bool()>& done, int milliseconds = 15000)
{
	QElapsedTimer since;
	since.start();
	while (!done()) {
		if (since.elapsed() >= milliseconds)
			return false;
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return true;
}

unsigned at(const Bytes& bytes, std::size_t place)
{
	return std::to_integer<unsigned>(bytes[place]);
}

void put(Bytes& bytes, std::size_t place, std::uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		bytes[place + i] = std::byte(value >> (8 * i));
}

// An answer of the Encoded protocol to this operation; a push is none.
bool answers(const Bytes& bytes, ew::Operation operation)
{
	return bytes.size() >= ew::headerBytes && at(bytes, 0) == 0x54 && at(bytes, 5) == 1 &&
	       at(bytes, 6) == unsigned(operation);
}

// What the device's router says, or the application behind it: there is no value then.
auto refusal(ew::Operation operation, std::size_t place, unsigned number)
{
	return [=](Bytes& bytes) {
		if (!answers(bytes, operation))
			return;
		bytes.resize(ew::headerBytes);
		bytes[7] = bytes[28] = std::byte{0};
		bytes[place] = std::byte(number);
		put(bytes, 20, 0);
	};
}

// The answer of a file, known by its size: 14 bytes to a piece written, 10 to
// SAVE, 6 to the question for the size; a piece read and the list are 12 and more.
auto ofFile(std::size_t size, unsigned number)
{
	return [=](Bytes& bytes) {
		const bool piece = size == 12 && bytes.size() > 14;
		if (at(bytes, 0) == 0x54 || (bytes.size() != size && !piece))
			return;
		bytes.assign(size, std::byte{0});
		bytes[0] = std::byte(number);
	};
}

// The second value of a push has two bits to say how it is, and three of the four numbers have
// a name: this is the fourth. The push is sealed anew, as the device would.
#ifdef PUSHES_A_LIST
std::array<ew::lists::Item, 3> watched{};

void ofPushed(Bytes& bytes)
{
	namespace lists = ew::lists;
	if (bytes.size() != lists::pushHeaderBytes + 12)
		return;
	const auto load = [&bytes](std::size_t place) {
		return ew::subscribe::detail::load<std::uint32_t>(bytes, place);
	};
	const auto session = load(8), sequence = load(12), deviceMs = load(lists::timeOffset);
	bytes.insert(bytes.begin() + std::ptrdiff_t(lists::pushHeaderBytes), std::byte{0b001100});
	lists::sealPush(bytes, session, 0, lists::hold(session, 0, watched).list, sequence, deviceMs,
	                lists::withStates);
}
#endif

// The second value in an answer, or in a push of the form before SDK 1.8.0, of several. Each has an
// ID, a status, a zero and its length before it.
auto ofItem(bool push, unsigned number)
{
	return [=](Bytes& bytes) {
		const bool mine =
		    push ? ew::subscribe::isPush(bytes) : answers(bytes, ew::Operation::ReadMany);
		if (!mine)
			return;
#ifdef PUSHES_A_LIST
		if (push)
			return ofPushed(bytes);
#endif
		const auto second = ew::headerBytes + 2 + 8 + 4;
		bytes[second + 4] = std::byte(number);
		bytes[second + 6] = bytes[second + 7] = std::byte{0};
		bytes.erase(bytes.begin() + std::ptrdiff_t(second + 8),
		            bytes.begin() + std::ptrdiff_t(second + 12));
		put(bytes, 20, std::uint32_t(bytes.size() - ew::headerBytes));
	};
}

// The write in a Batch, behind a reading. Before each are an ID, the operation,
// two statuses, a zero and a length of four bytes.
auto ofStep(std::size_t place, unsigned number)
{
	return [=](Bytes& bytes) {
		if (answers(bytes, ew::Operation::Batch))
			bytes[ew::headerBytes + 2 + 12 + 4 + place] = std::byte(number);
	};
}

// How a request ended: over, and in words.
struct Ended {
	bool over = false, good = false;
	std::string words;
};

using Asked = std::function<void(Session&, Ended&)>;

template<class T>
void tell(Ended& ended, const T& answer)
{
	ended = {true, bool(answer), answer.problem().toStdString()};
}

void reads(Session& session, Ended& ended)
{
	session.endpoint(QStringLiteral("bench/Reading"))
	    .read<float>(&session, [&ended](const auto& answer) {
		    tell(ended, answer);
	    });
}

void writes(Session& session, Ended& ended)
{
	session.endpoint(QStringLiteral("bench/Level"))
	    .write(&session, 1.0f, [&ended](const auto& answer) {
		    tell(ended, answer);
	    });
}

void commands(Session& session, Ended& ended)
{
	session.endpoint(QStringLiteral("bench/Start")).call(&session, [&ended](const auto& answer) {
		tell(ended, answer);
	});
}

void asks(Session& session, Ended& ended)
{
	const auto answered = [&ended](const auto& result) noexcept {
		ended = {true, bool(result.operation),
		         "status " + std::to_string(unsigned(result.operation.status)) + ", dispatch " +
		             std::to_string(unsigned(result.operation.dispatch)) + ", endpoint " +
		             std::to_string(unsigned(result.operation.endpointStatus))};
	};
	const auto sent = session.endpoint(QStringLiteral("bench/Ask"))
	                      .call(QVariantMap{{QStringLiteral("Number"), 1}}, answered);
	if (!sent)
		ended = {true, false, "not sent"};
}

// Good when the first and the third are read, and the second says its number.
void readsMany(Session& session, Ended& ended)
{
	const auto id = [&session](const char* path) {
		return session.endpoint(QLatin1String(path)).id();
	};
	const std::array ids{id("bench/Reading"), id("bench/Second"), id("bench/Third")};
	const auto sent = session.readMany(ids, [&ended](const auto& result) noexcept {
		ended = {true,
		         result.count == 3 && result.items[0].hasValue() && result.items[2].hasValue(),
		         "status " + std::to_string(unsigned(result.operation.status)) + ", " +
		             std::to_string(result.count) + " values"};
		if (result.count == 3)
			ended.words +=
			    ", the second's status " + std::to_string(unsigned(result.items[1].status));
	});
	if (!sent)
		ended = {true, false, "not sent"};
}

void batches(Session& session, Ended& ended)
{
	static constexpr std::array<std::byte, 4> one{std::byte{0}, std::byte{0}, std::byte{0x80},
	                                              std::byte{0x3f}};
	const auto id = [&session](const char* path) {
		return session.endpoint(QLatin1String(path)).id();
	};
	const std::array<Session::BatchRequest, 2> steps{
	    {{cl::Operation::FieldRead, id("bench/Reading"), {}},
	     {cl::Operation::FieldWrite, id("bench/Level"), one}}};
	const auto sent = session.batch(steps, [&ended](const auto& result) noexcept {
		ended = {true, result.count == 2 && result.items[0].hasValue(),
		         "status " + std::to_string(unsigned(result.operation.status)) + ", " +
		             std::to_string(result.count) + " steps"};
		if (result.count == 2)
			ended.words += ", the second's dispatch " +
			               std::to_string(unsigned(result.items[1].operation.dispatch)) +
			               ", endpoint " +
			               std::to_string(unsigned(result.items[1].operation.endpointStatus));
	});
	if (!sent)
		ended = {true, false, "not sent"};
}

// A push with the second value's status: the two beside it come.
void watches(Session& session, Ended& ended)
{
	QString problem;
	const QStringList paths{QStringLiteral("bench/Reading"), QStringLiteral("bench/Second"),
	                        QStringLiteral("bench/Third")};
#ifdef PUSHES_A_LIST
	for (std::size_t i = 0; i < watched.size(); ++i)
		watched[i] = {session.endpoint(paths[qsizetype(i)]).id(), 0, 4};
#endif
	const bool begun = session.watch(
	    paths, Session::WatchOptions::every(100),
	    [&ended](const auto& values, qint64) {
		    unsigned good = 0, all = 0, number = 0;
		    for (const auto& item : values) {
			    ++all;
			    good += item.valueStatus == telemetry::integration::dynamic::ValueStatus::Ok;
			    if (item.index == 1)
				    number = unsigned(item.status);
		    }
		    ended = {true, all == 3 && good == 2,
		             std::to_string(all) + " values, the second's status " +
		                 std::to_string(number)};
	    },
	    &problem);
	if (!begun)
		ended = {true, false, problem.toStdString()};
}

// What is to be pushed, which the device does not take: that watch is over, and says why.
void isRefused(Session& session, Ended& ended)
{
	Ended pushed;
	watches(session, pushed);
	(void)await([&session] {
		return session.watchState() == Session::WatchState::Refused;
	});
	ended = {true, false, session.watchProblem().toStdString()};
}

template<class Run>
void fileEnded(Run& run, Ended& ended, const std::string& states)
{
	(void)await([&run] {
		(void)run.poll();
		return run.finished();
	});
	ended = {true, false,
	         states + " " + std::to_string(unsigned(run.state())) + ", the device's number " +
	             std::to_string(unsigned(run.deviceStatus()))};
}

void writesFile(Session& session, Ended& ended)
{
	static const Bytes bytes(settingsBytes, std::byte{7});
	files::FileWriter<Session> writer(session);
	(void)writer.start(settingsFile, bytes);
	fileEnded(writer, ended, "WriteState");
}

void savesFile(Session& session, Ended& ended)
{
	files::FileWriter<Session> writer(session);
	(void)writer.save(settingsFile);
	fileEnded(writer, ended, "WriteState");
}

void readsFile(Session& session, Ended& ended)
{
	const auto sink = [](cl::Input) noexcept {
		return true;
	};
	files::FileReader<Session, decltype(sink)> reader(session, sink);
	(void)reader.start(logFile);
	fileEnded(reader, ended, "ReadState");
}

void lists(Session& session, Ended& ended)
{
	const auto sent = files::list(session, 0, [&ended](const files::ListResult& result) noexcept {
		ended = {true, false,
		         std::string(result.parsed ? "read" : "not read") + ", the device's number " +
		             std::to_string(unsigned(result.reply.status))};
	});
	if (!sent)
		ended = {true, false, "not sent"};
}

struct Case {
	const char* what;
	std::function<std::function<void(Bytes&)>(unsigned)> says;
	Asked asked;
	// The words that it has to end with, %1 for the number; of a file the state
	// Refused, which is 5 of ReadState and of WriteState.
	const char* words;
	// A set of values goes on without the one that has the number.
	bool rest = false;
};

const std::vector<Case>& cases()
{
	constexpr const char* unknown =
	    "the device reported an error this program does not know (number %1)";
	constexpr const char* maybe =
	    "the device reported an error this program does not know (number %1): it may have been done";
	const auto router = [](ew::Operation operation) {
		return [operation](unsigned number) {
			return std::function<void(Bytes&)>(refusal(operation, 7, number));
		};
	};
	const auto application = [](ew::Operation operation) {
		return [operation](unsigned number) {
			return std::function<void(Bytes&)>(refusal(operation, 28, number));
		};
	};
	const auto file = [](std::size_t size) {
		return [size](unsigned number) {
			return std::function<void(Bytes&)>(ofFile(size, number));
		};
	};
	using O = ew::Operation;
	static const std::vector<Case> all{
	    {"a piece written to a file", file(14), writesFile, "WriteState 5, the device's number %1"},
	    {"a piece read from a file", file(12), readsFile, "ReadState 5, the device's number %1"},
	    {"the size of a file", file(6), readsFile, "ReadState 5, the device's number %1"},
	    {"saving a file", file(10), savesFile, "WriteState 5, the device's number %1"},
	    {"the list of the files", file(12), lists, "read, the device's number %1"},
	    {"a value, by the router", router(O::FieldRead), reads, unknown},
	    {"a write, by the router", router(O::FieldWrite), writes, maybe},
	    {"a write, by the application", application(O::FieldWrite), writes, maybe},
	    {"a Command, by the router", router(O::Command), commands, maybe},
	    {"a Command, by the application", application(O::Command), commands, maybe},
	    {"a Service, by the router", router(O::Service), asks, "status 0, dispatch %1, endpoint 0"},
	    {"a Service, by the application", application(O::Service), asks,
	     "status 0, dispatch 0, endpoint %1"},
	    {"one of three values",
	     [](unsigned number) {
		     return std::function<void(Bytes&)>(ofItem(false, number));
	     },
	     readsMany, "status 0, 3 values, the second's status %1", true},
	    {"a write in a Batch, by the router",
	     [](unsigned number) {
		     return std::function<void(Bytes&)>(ofStep(5, number));
	     },
	     batches, "status 0, 2 steps, the second's dispatch %1, endpoint 0", true},
	    {"a write in a Batch, by the application",
	     [](unsigned number) {
		     return std::function<void(Bytes&)>(ofStep(6, number));
	     },
	     batches, "status 0, 2 steps, the second's dispatch 0, endpoint %1", true},
	    {"one of three values of a push",
	     [](unsigned number) {
		     return std::function<void(Bytes&)>(ofItem(true, number));
	     },
#ifdef PUSHES_A_LIST
	     watches, "3 values, the second's status 4", true},
#else
	     watches, "3 values, the second's status %1", true},
#endif
	    {"what is to be pushed",
	     [](unsigned number) {
		     return std::function<void(Bytes&)>(ofFile(14, number));
	     },
	     isRefused, "the device reported an error this program does not know (number %1)", false}};
	return all;
}

// The connection, opened anew where the case before ended it.
struct Connection {
	std::function<std::unique_ptr<Line>()> make;
	std::unique_ptr<Line> line;
	std::unique_ptr<Session> session;

	bool open()
	{
		session.reset();
		line = make();
		session = std::make_unique<Session>();
		if (!session->connectTransport(line->transport()) || !await([this] {
			    return session->ready() && session->pushSupported() && !session->busy();
		    }))
			return false;
		(void)await(
		    [] {
			    return false;
		    },
		    50);
		return true;
	}
};

void play(const char* medium, std::function<std::unique_ptr<Line>()> make,
          const std::vector<unsigned>& numbers)
{
	Connection connection{std::move(make), {}, {}};
	for (const auto& each : cases())
		for (const auto number : numbers) {
			if ((!connection.session || !connection.session->ready()) && !connection.open()) {
				std::printf("FAIL %s: no connection\n", medium);
				++counted;
				++failed;
				return;
			}
			auto& session = *connection.session;
			connection.line->play({.says = each.says(number)});
			// Kept: an answer that comes after all still finds its place.
			static std::vector<std::shared_ptr<Ended>> kept;
			const auto ended = kept.emplace_back(std::make_shared<Ended>());
			each.asked(session, *ended);
			const bool over = await([&] {
				return ended->over;
			});
			auto told = *ended;
			// What goes wrong after it goes wrong soon.
			(void)await(
			    [&session] {
				    return !session.ready();
			    },
			    100);
			const bool stands = session.ready();
			if (stands && session.watchState() != Session::WatchState::Off)
				session.stopWatching();
			connection.line->play({});
			Ended after;
			if (stands) {
				reads(session, after);
				(void)await([&after] {
					return after.over;
				});
			}
			const auto words = QString::fromLatin1(each.words)
			                       .replace(QStringLiteral("%1"), QString::number(number))
			                       .toStdString();
			const bool right =
			    over && stands && after.good && told.good == each.rest && told.words == words;
			++counted;
			failed += !right;
			std::printf("%s %s, %s, number %u: %s; %s\n", right ? "ok  " : "FAIL", medium,
			            each.what, number, over ? told.words.c_str() : "no end",
			            !stands
			                ? ("THE CONNECTION ENDED: " + session.lastError().toStdString()).c_str()
			            : !after.good ? "the next reading failed"
			                          : "the connection stands");
			std::fflush(stdout);
			if (!stands)
				connection.session.reset();
		}
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	// Others than the two that no version gives, by hand: what an older program makes of one.
	std::vector<unsigned> numbers;
	for (const auto& argument : app.arguments().mid(1))
		numbers.push_back(argument.toUInt());
	if (numbers.empty())
		numbers = {12, 255};
	play("TCP", makeTcpLine, numbers);
	play(
	    "serial",
	    [] {
		    return makeSerialLine();
	    },
	    numbers);
	std::printf("Unknown numbers: %u checks, %u failures\n", counted, failed);
	return failed == 0 ? 0 : 1;
}
