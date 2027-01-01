// The program's side of these checks. MIT.
#include "Bench.hpp"
#include "Device.hpp"

#include <resource/protocol/Packets.hpp>
#include <QtCore/QCoreApplication>
#include <QtCore/QThread>
#include <QtCore/QVariantMap>
#include <array>
#include <cstdio>
#include <cstdlib>

namespace lost_answers {
namespace {
namespace rc = resource::protocol::client;
unsigned counted = 0, failed = 0;
constexpr std::array<std::byte, 4> one{std::byte{0}, std::byte{0}, std::byte{0x80},
                                       std::byte{0x3f}};

using Over = std::function<void(bool, cl::Status)>;

std::uint32_t idOf(qt::ConnectionSession& session, const char* path)
{
	return session.endpoint(QLatin1String(path)).id();
}

bool reads42(const telemetry::runtime::DynamicValueView& value)
{
	return value.get<float>().value == 42.5f;
}

unsigned allReads(const Done& done)
{
	return done.reads;
}

// A request for a file as its bytes, for the session has no name for a piece of one.
template<class Build, class Right>
cl::Submission fileRequest(qt::ConnectionSession& session, std::uint32_t limitMs, Over over,
                           Build&& build, Right right)
{
	std::array<std::byte, 64> packet{};
	const auto built = build(resource::Output(packet));
	return session.submitResource(
	    cl::Input(packet).first(built.written), 2048,
	    [over = std::move(over), right](const cl::ResultView& result) noexcept {
		    over(result && right(result.payload), result.status);
	    },
	    limitMs);
}

// A piece written, or a step of saving: what its answer says first.
bool accepted(cl::Input answer) noexcept
{
	return !answer.empty() && answer[0] == std::byte{0};
}
} // namespace

void check(bool ok, const char* file, int line, const std::string& what)
{
	++counted;
	if (ok)
		return;
	++failed;
	std::fprintf(stderr, "%s:%d: %s\n", file, line, what.c_str());
}

unsigned checks() noexcept
{
	return counted;
}

unsigned failures() noexcept
{
	return failed;
}

bool await(const std::function<bool()>& done, int milliseconds, Loop loop)
{
	QElapsedTimer since;
	since.start();
	while (!done()) {
		if (since.elapsed() >= milliseconds)
			return false;
		QCoreApplication::processEvents();
		if (loop == Loop::Sleeps)
			QThread::msleep(1);
		else
			QThread::yieldCurrentThread();
	}
	return true;
}

std::vector<Kind> readings()
{
	return {{"a Field",
	         [](auto& session, std::uint32_t limitMs, Over over) {
		         return session.readFieldValue(
		             idOf(session, "bench/Reading"),
		             [over = std::move(over)](const auto& result) noexcept {
			             over(result.hasValue() && reads42(result.value), result.operation.status);
		             },
		             limitMs);
	         },
	         allReads},
	        {"ReadMany",
	         [](auto& session, std::uint32_t limitMs, Over over) {
		         const std::array ids{idOf(session, "bench/Second"), idOf(session, "bench/Reading"),
		                              idOf(session, "bench/Third")};
		         return session.readMany(
		             ids,
		             [over = std::move(over)](const auto& result) noexcept {
			             over(result.count == 3 && result.items[1].hasValue() &&
			                      reads42(result.items[1].value),
			                  result.operation.status);
		             },
		             limitMs);
	         },
	         allReads, 3, true, "a set of values"},
	        {"a Batch of readings",
	         [](auto& session, std::uint32_t limitMs, Over over) {
		         const std::array<qt::ConnectionSession::BatchRequest, 2> steps{
		             {{cl::Operation::FieldRead, idOf(session, "bench/Second"), {}},
		              {cl::Operation::FieldRead, idOf(session, "bench/Reading"), {}}}};
		         return session.batch(
		             steps,
		             [over = std::move(over)](const auto& result) noexcept {
			             over(result.count == 2 && result.items[1].hasValue() &&
			                      reads42(result.items[1].value),
			                  result.operation.status);
		             },
		             limitMs);
	         },
	         allReads, 2, true, "a set of values"}};
}

std::vector<Kind> fileReadings()
{
	const auto pieces = [](const Done& done) {
		return done.fileReads.load();
	};
	constexpr resource::Cursor from = 3000;
	return {{"the list of the files",
	         [](auto& session, std::uint32_t limitMs, Over over) {
		         return fileRequest(
		             session, limitMs, std::move(over),
		             [](resource::Output out) {
			             return rc::makeList(out, 0);
		             },
		             [](cl::Input answer) noexcept {
			             const auto page = rc::parseList(answer);
			             if (!page || page.response.paths.size() != settingsFile + 1)
				             return false;
			             // The transport asks from the second on, and puts the first back.
			             return *page.response.paths.begin() == "/telemetry/descriptor.bin";
		             });
	         },
	         pieces, 0, false, "a file"},
	        {"the size of a file",
	         [](auto& session, std::uint32_t limitMs, Over over) {
		         return fileRequest(
		             session, limitMs, std::move(over),
		             [](resource::Output out) {
			             return rc::makeStat(out, logFile);
		             },
		             [](cl::Input answer) noexcept {
			             const auto stat = rc::parseStat(answer);
			             return stat && stat.response.size == logBytes;
		             });
	         },
	         pieces, 0, false, "a file"},
	        {"a piece of a file",
	         [](auto& session, std::uint32_t limitMs, Over over) {
		         return fileRequest(
		             session, limitMs, std::move(over),
		             [](resource::Output out) {
			             return rc::makeRead(out, logFile, from);
		             },
		             [](cl::Input answer) noexcept {
			             const auto piece = rc::parseRead(answer);
			             if (!piece || piece.response.data.size() < 1000)
				             return false;
			             for (std::size_t i = 0; i < piece.response.data.size(); ++i)
				             if (piece.response.data[i] != logByte(from + i))
					             return false;
			             return true;
		             });
	         },
	         pieces, 1, false, "a file"}};
}

std::vector<Kind> changes()
{
	const auto operation = [](Over over) {
		return [over = std::move(over)](const auto& result) noexcept {
			over(bool(result.operation), result.operation.status);
		};
	};
	return {{"a write",
	         [operation](auto& session, std::uint32_t limitMs, Over over) {
		         return session.endpoint(QStringLiteral("bench/Level"))
		             .write(QVariant(1.0f), operation(std::move(over)), limitMs);
	         },
	         [](const Done& done) {
		         return done.writes.load();
	         }},
	        {"a Command",
	         [operation](auto& session, std::uint32_t limitMs, Over over) {
		         return session.endpoint(QStringLiteral("bench/Start"))
		             .call(operation(std::move(over)), limitMs);
	         },
	         [](const Done& done) {
		         return done.commands.load();
	         }},
	        {"a Service",
	         [operation](auto& session, std::uint32_t limitMs, Over over) {
		         return session.endpoint(QStringLiteral("bench/Ask"))
		             .call(QVariantMap{{QStringLiteral("Number"), 1}}, operation(std::move(over)),
		                   limitMs);
	         },
	         [](const Done& done) {
		         return done.services.load();
	         }},
	        {"a Batch with a write in it",
	         [operation](auto& session, std::uint32_t limitMs, Over over) {
		         const std::array<qt::ConnectionSession::BatchRequest, 2> steps{
		             {{cl::Operation::FieldRead, idOf(session, "bench/Reading"), {}},
		              {cl::Operation::FieldWrite, idOf(session, "bench/Level"), one}}};
		         return session.batch(steps, operation(std::move(over)), limitMs);
	         },
	         [](const Done& done) {
		         return done.writes.load();
	         }},
	        {"a piece of a file",
	         [](auto& session, std::uint32_t limitMs, Over over) {
		         return fileRequest(
		             session, limitMs, std::move(over),
		             [](resource::Output out) {
			             return rc::makeWrite(out, settingsFile, 0, one, false);
		             },
		             accepted);
	         },
	         [](const Done& done) {
		         return done.pieces.load();
	         }},
	        {"the saving of a file",
	         [](auto& session, std::uint32_t limitMs, Over over) {
		         return fileRequest(
		             session, limitMs, std::move(over),
		             [](resource::Output out) {
			             return rc::makeSave(out, settingsFile, 0);
		             },
		             accepted);
	         },
	         [](const Done& done) {
		         return done.saves.load();
	         }}};
}

Bench::Bench(std::unique_ptr<Line> over) : line(std::move(over))
{
	if (!session.connectTransport(line->transport()) || !await([this] {
		    return session.ready() && session.pushSupported() && !session.busy();
	    })) {
		std::fprintf(stderr, "No connection: %s\n", qUtf8Printable(session.lastError()));
		std::exit(1);
	}
	QObject::connect(&session, &qt::ConnectionSession::answerLost, &session, [this] {
		++told;
	});
	// What the session reads by itself is in once nothing more is asked.
	(void)await(
	    [] {
		    return false;
	    },
	    50);
	line->play({});
}

void Bench::play(Script script)
{
	line->play(std::move(script));
}

std::shared_ptr<Ended> Bench::ask(const Kind& kind, std::uint32_t limitMs)
{
	auto ended = std::make_shared<Ended>();
	QElapsedTimer since;
	since.start();
	const auto submitted =
	    kind.send(session, limitMs, [ended, since](bool good, cl::Status status) {
		    *ended = {true, good, status, since.elapsed()};
	    });
	CHECK(submitted, std::string(kind.name) + " was refused");
	if (!submitted)
		ended->over = true;
	return ended;
}

Ended Bench::asked(const Kind& kind, std::uint32_t limitMs)
{
	const auto ended = ask(kind, limitMs);
	CHECK(await(
	          [&] {
		          return ended->over;
	          },
	          40000),
	      std::string(kind.name) + " came to no end");
	return *ended;
}
} // namespace lost_answers
