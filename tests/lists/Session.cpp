// watch() of a ConnectionSession on a device that offers lists, over TCP and over a serial line in
// memory that loses what it is told to lose: members and elements by their paths, three hundred
// values in pieces, ids as before, only what changed, another watch in the place of one, answers
// that are lost, a device that forgets the list or sends another's, and what is refused, in
// words. MIT.
#include "../lost_answers/Line.hpp"
#include "Scope.hpp"

#include <integration/qt/ConnectionSession.hpp>
#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QThread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace qt = telemetry::integration::qt;
namespace encoded = telemetry::integration::encoded;
namespace rm = telemetry::protocol::encoded::read_many;
namespace cl = telemetry::client;
using lost_answers::Fate;
using lost_answers::Frame;
using Options = qt::ConnectionSession::WatchOptions;
using State = qt::ConnectionSession::WatchState;
using Values = telemetry::integration::read_many::WatchValues;

unsigned checks = 0, failures = 0;

void check(bool good, int line, const std::string& what)
{
	++checks;
	if (good)
		return;
	++failures;
	std::printf("Session.cpp:%d: %s\n", line, what.c_str());
}

#define CHECK(good, what) check(bool(good), __LINE__, what)

template<class Done>
bool await(Done&& done, int milliseconds = 10000)
{
	QElapsedTimer since;
	since.start();
	while (!done()) {
		if (since.elapsed() > milliseconds)
			return false;
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return true;
}

void rest(int milliseconds)
{
	(void)await(
	    [] {
		    return false;
	    },
	    milliseconds);
}

// A session with a device of its own.
struct Bench {
	explicit Bench(bool tcp)
	    : line(tcp ? lost_answers::makeTcpLine() : lost_answers::makeSerialLine())
	{
		scope::told.speed = 1.5f;
		scope::told.mode = scope::Mode::Idle;
		scope::told.sensor = true;
		scope::told.forget = false;
		scope::told.forge = 0;
		if (!session.connectTransport(line->transport()) || !await([this] {
			    return session.ready() && session.pushSupported() && !session.busy();
		    })) {
			std::fprintf(stderr, "No connection: %s\n", qUtf8Printable(session.lastError()));
			std::exit(1);
		}
		rest(30);
		line->play({});
	}

	std::unique_ptr<lost_answers::Line> line;
	qt::ConnectionSession session;
};

QStringList manyPaths()
{
	QStringList paths;
	for (unsigned i = 0; i < scope::manyItems; ++i)
		paths << QStringLiteral("m/Many[%1]").arg(i);
	return paths;
}

// What came of a watch of all elements of m/Many.
struct Seen {
	unsigned pushes = 0, wrong = 0, torn = 0, backwards = 0, missed = 0;
	std::uint32_t reading = 0, deviceMs = 0;
};

// Each value says its place; one push is one reading.
void take(Seen& seen, const Values& values)
{
	++seen.pushes;
	seen.missed += values.missed;
	seen.wrong += values.size() != scope::manyItems;
	std::uint32_t reading = 0;
	std::size_t expected = 0;
	for (const auto& item : values) {
		const auto value = item.value.get<std::uint32_t>();
		seen.wrong +=
		    !value || item.index != expected++ || scope::placeOf(value.value) != item.index;
		if (item.index == 0)
			reading = scope::readingOf(value.value);
		seen.torn += scope::readingOf(value.value) != reading;
	}
	seen.backwards +=
	    reading <= seen.reading || (seen.pushes > 1 && values.deviceMs <= seen.deviceMs);
	seen.reading = reading;
	seen.deviceMs = values.deviceMs;
}

bool good(const Seen& seen)
{
	return seen.wrong == 0 && seen.torn == 0 && seen.backwards == 0;
}

std::string words(const Seen& seen)
{
	return " (" + std::to_string(seen.pushes) + " pushes, " + std::to_string(seen.wrong) +
	       " wrong, " + std::to_string(seen.torn) + " torn, " + std::to_string(seen.backwards) +
	       " backwards, " + std::to_string(seen.missed) + " missed)";
}

// ---- What is watched ----
void byPath(bool tcp)
{
	Bench bench(tcp);
	auto& session = bench.session;
	const auto offered = session.pushCapability();
	CHECK(offered && offered->maxItems == 320 && offered->pushBytes == 1400 &&
	          offered->minPeriodMs == 10,
	      "what the device offers, in the words of before");
	const QStringList paths{QStringLiteral("m/Speed"),        QStringLiteral("m/Frame.Volt"),
	                        QStringLiteral("m/Frame.Raw[3]"), QStringLiteral("m/Wave[1023]"),
	                        QStringLiteral("m/Mode"),         QStringLiteral("m/Sensor"),
	                        QStringLiteral("m/Frame.Number")};
	unsigned pushes = 0, wrong = 0, together = 0;
	std::uint32_t before = 0;
	bool sensorThere = true;
	QString problem;
	scope::told.mode = scope::Mode::Running;
	CHECK(session.watch(
	          paths, Options::every(20),
	          [&](const Values& values, qint64 arrivalNs) {
		          std::map<std::size_t, telemetry::integration::read_many::WatchedValue> by;
		          for (const auto& item : values)
			          by[item.index] = item;
		          // In the order asked, though the list has the parts of a Field together.
		          std::size_t place = 0;
		          for (const auto& item : values)
			          wrong += item.index != place++;
		          const auto volt = by[1].value.get<float>().value;
		          const auto number = by[6].value.get<std::uint32_t>().value;
		          wrong += values.size() != 7 || by[0].value.get<float>().value != 1.5f ||
		                   by[2].value.get<std::uint16_t>().value != std::uint16_t(volt + 2.5f) ||
		                   scope::placeOf(by[3].value.get<std::uint32_t>().value) != 1023 ||
		                   by[4].value.enumUnderlying<std::uint8_t>().value != 1 || arrivalNs <= 0;
		          // Number stands apart from the other two of its Field, and is of the same reading.
		          together += number == std::uint32_t(volt);
		          sensorThere = by[5].hasValue() && by[5].value.get<std::uint32_t>().value == 77;
		          wrong += !sensorThere && by[5].status != rm::ItemStatus::Unavailable;
		          if (pushes++ > 0)
			          wrong += values.deviceMs - before < 15 || values.deviceMs - before > 2000;
		          before = values.deviceMs;
	          },
	          &problem),
	      problem.toStdString());
	CHECK(session.watchState() == State::Starting, "on its way");
	CHECK(await([&] {
		      return pushes >= 5;
	      }),
	      "members and elements: " + session.watchProblem().toStdString());
	CHECK(session.watchState() == State::Running && sensorThere, "running");
	scope::told.sensor = false;
	CHECK(await([&] {
		      return !sensorThere;
	      }),
	      "a Field behind which there is nobody says so");
	CHECK(wrong == 0 && together == pushes,
	      std::to_string(wrong) + " wrong, " + std::to_string(pushes - together) + " torn");

	// Requests share the connection with it.
	bool read = false;
	CHECK(session.readFieldValue(session.endpoint(QStringLiteral("m/Speed")).id(),
	                             [&](const auto& result) noexcept {
		                             read = result.hasValue() &&
		                                    result.value.template get<float>().value == 1.5f;
	                             }),
	      "a reading beside it");
	CHECK(await([&] {
		      return read;
	      }),
	      "is answered");
	session.stopWatching();
	rest(60);
	const auto heard = pushes;
	rest(150);
	CHECK(session.watchState() == State::Off && pushes == heard && session.ready(), "the stop");
	CHECK(session.unsolicitedPushes() == 0, "none of them counts as unasked");
}

void many(bool tcp)
{
	Bench bench(tcp);
	Seen seen;
	const auto before = bench.line->seen().requests;
	CHECK(bench.session.watch(manyPaths(), Options::every(20),
	                          [&](const Values& values, qint64) {
		                          take(seen, values);
	                          }),
	      "three hundred elements");
	CHECK(await([&] {
		      return seen.pushes >= 20;
	      }),
	      "their pushes: " + bench.session.watchProblem().toStdString());
	CHECK(good(seen) && seen.missed == 0, "each at its place" + words(seen));
	CHECK(bench.line->seen().requests - before == 8, "the list went out in eight pieces");
}

// The form of before, by ids: what its callback gets is no other.
void byIds(bool tcp)
{
	Bench bench(tcp);
	auto& session = bench.session;
	const auto id = [&](const char* path) {
		return session.endpoint(QString::fromLatin1(path)).id();
	};
	const std::array ids{id("m/Sensor"), id("m/Speed"), id("m/Mode")};
	unsigned pushes = 0, wrong = 0, unavailable = 0;
	CHECK(session.watch(ids, Options::every(20),
	                    [&](const encoded::PushEvent& event, qint64) {
		                    std::size_t at = 0;
		                    wrong += event.status != encoded::PushStatus::Ok || event.heartbeat ||
		                             event.items.count != 3 || (pushes != 0 && event.missed != 0);
		                    for (const auto item : event.items) {
			                    wrong += item.id != ids[at];
			                    if (at == 0 && item.status == rm::ItemStatus::Unavailable) {
				                    ++unavailable;
				                    wrong += !item.payload.empty();
			                    } else if (at == 1) {
				                    float value = 0;
				                    if (item.payload.size() == 4)
					                    std::memcpy(&value, item.payload.data(), 4);
				                    wrong += value != 1.5f;
			                    }
			                    ++at;
		                    }
		                    ++pushes;
	                    }),
	      "three ids");
	CHECK(await([&] {
		      return pushes >= 5;
	      }),
	      "their pushes");
	scope::told.sensor = false;
	CHECK(await([&] {
		      return unavailable > 0;
	      }) &&
	          wrong == 0,
	      "ids, statuses and bytes as from any device: " + std::to_string(wrong) + " wrong");
	QString problem;
	const auto whole = id("m/Frame");
	const auto none = [](const encoded::PushEvent&, qint64) {
	};
	CHECK(!session.watch({&whole, 1}, Options::every(20), none, &problem) &&
	          problem == QStringLiteral("Field %1 is not a number, a bool or an enum").arg(whole),
	      "a struct: " + problem.toStdString());
	const std::uint32_t nobody = 0x00770077;
	CHECK(!session.watch({&nobody, 1}, Options::every(20), none, &problem) &&
	          problem == QStringLiteral("the device has no Field %1").arg(nobody),
	      "no such Field: " + problem.toStdString());
	CHECK(session.watchState() == State::Running, "neither ends the one that runs");
}

void onlyWhatChanged(bool tcp)
{
	Bench bench(tcp);
	std::vector<std::vector<std::size_t>> carried;
	float speed = 0;
	CHECK(bench.session.watch(
	          {QStringLiteral("m/Sensor"), QStringLiteral("m/Speed"), QStringLiteral("m/Mode")},
	          Options::changed(20, 400),
	          [&](const Values& values, qint64) {
		          std::vector<std::size_t> places;
		          for (const auto& item : values) {
			          places.push_back(item.index);
			          if (item.index == 1)
				          speed = item.value.get<float>().value;
		          }
		          carried.push_back(places);
	          }),
	      "only what changed");
	const std::vector<std::size_t> all{0, 1, 2};
	CHECK(await([&] {
		      return !carried.empty();
	      }) &&
	          carried.front() == all,
	      "first all of it");
	scope::told.speed = 2.5f;
	CHECK(await([&] {
		      return carried.size() >= 2;
	      }) &&
	          carried[1] == std::vector<std::size_t>{1} && speed == 2.5f,
	      "then the one that changed");
	CHECK(await([&] {
		      return carried.size() >= 3;
	      }) &&
	          carried[2] == all,
	      "and all of it after the heartbeat's time");
}

// ---- One after another ----
void replaces(bool tcp)
{
	Bench bench(tcp);
	auto& session = bench.session;
	unsigned first = 0, second = 0, wrong = 0;
	CHECK(session.watch({QStringLiteral("m/Speed")}, Options::every(10),
	                    [&](const Values&, qint64) {
		                    ++first;
	                    }),
	      "one watch");
	CHECK(await([&] {
		      return first >= 3;
	      }),
	      "runs");
	CHECK(session.watch({QStringLiteral("m/Wave[7]"), QStringLiteral("m/Wave[9]")},
	                    Options::every(10),
	                    [&](const Values& values, qint64) {
		                    ++second;
		                    for (const auto& item : values)
			                    wrong += scope::placeOf(item.value.get<std::uint32_t>().value) !=
			                             (item.index == 0 ? 7 : 9);
	                    }),
	      "another in its place");
	const auto then = first;
	CHECK(await([&] {
		      return second >= 10;
	      }) &&
	          first == then && wrong == 0,
	      "each gets its own");

	// From within a push: another watch, and the end of the connection.
	bool inner = false;
	CHECK(session.watch({QStringLiteral("m/Speed")}, Options::every(10),
	                    [&](const Values& values, qint64) {
		                    (void)session.watch({QStringLiteral("m/Mode")}, Options::every(10),
		                                        [&](const Values&, qint64) {
			                                        inner = true;
			                                        session.disconnect();
		                                        });
		                    for (const auto& item : values)
			                    wrong += item.value.get<float>().value != 1.5f;
	                    }),
	      "a watch that replaces itself");
	CHECK(await([&] {
		      return inner && session.watchState() == State::Off;
	      }) &&
	          wrong == 0,
	      "and one that disconnects");
	CHECK(!session.pushSupported() && !session.pushCapability(), "nothing is offered any more");
}

// ---- What goes wrong ----
// Each piece of the list, and the lease again, with its request or its answer lost.
void lost()
{
	struct Running {
		std::string what;
		std::unique_ptr<Bench> bench;
		std::shared_ptr<Seen> seen;
	};

	std::vector<Running> running;
	for (const unsigned which : {0u, 3u, 7u, 8u})
		for (const bool request : {false, true}) {
			auto bench = std::make_unique<Bench>(false);
			auto seen = std::make_shared<Seen>();
			bench->line->play({.fate = [which, request](const Frame& f) {
				return f.toDevice == request && !f.probe && f.nth == which ? Fate::Lost
				                                                           : Fate::Passes;
			}});
			auto options = Options::every(50);
			options.leaseMs = 3000;
			CHECK(bench->session.watch(manyPaths(), options,
			                           [seen](const Values& values, qint64) {
				                           take(*seen, values);
			                           }),
			      "a list on a line that loses something");
			running.push_back({(which == 8 ? std::string("the lease again")
			                               : "piece " + std::to_string(which + 1)) +
			                       ", its " + (request ? "request" : "answer") + " lost",
			                   std::move(bench), std::move(seen)});
		}
	rest(5000); // nearly two leases
	for (auto& [what, bench, seen] : running) {
		const auto before = seen->pushes;
		CHECK(bench->session.ready() && bench->session.watchState() == State::Running,
		      what + ": " + bench->session.watchProblem().toStdString());
		CHECK(await(
		          [&] {
			          return seen->pushes > before + 5;
		          },
		          2000) &&
		          good(*seen),
		      what + words(*seen));
		CHECK(bench->session.lostAnswers() >= 1, what + ": and it is told");
	}
}

// The device knows the list no more, and then sends another's.
void forgets(bool tcp)
{
	Bench bench(tcp);
	Seen seen;
	auto options = Options::every(20);
	options.leaseMs = 3000;
	CHECK(bench.session.watch(manyPaths(), options,
	                          [&](const Values& values, qint64) {
		                          take(seen, values);
	                          }),
	      "a list");
	CHECK(await([&] {
		      return seen.pushes >= 5;
	      }),
	      "runs");
	scope::told.forget = true;
	rest(200);
	const auto silent = seen.pushes;
	const auto before = bench.line->seen().requests;
	CHECK(await(
	          [&] {
		          return seen.pushes > silent + 5;
	          },
	          3000) &&
	          bench.session.watchState() == State::Running && good(seen),
	      "forgotten, and written again when its lease was to be renewed" + words(seen));
	CHECK(bench.line->seen().requests - before == 9, "a renewal and eight pieces");

	const auto taken = seen.pushes;
	scope::told.forge = 3;
	const auto again = bench.line->seen().requests;
	CHECK(await([&] {
		      return bench.line->seen().requests - again >= 8 && seen.pushes > taken + 5;
	      }) &&
	          good(seen),
	      "three in a row that are not of it, and it is written again" + words(seen));
	const auto since = bench.line->seen().requests;
	scope::told.forge = 2;
	rest(300);
	CHECK(scope::told.forge == 0 && bench.line->seen().requests - since <= 1 && good(seen),
	      "two are only dropped" + words(seen));
}

// A line that damages bytes, either way.
void damaged()
{
	Bench bench(false);
	Seen seen;
	bench.line->play({.damage = 2e-4, .damagesPushes = true, .seed = 11});
	CHECK(bench.session.watch(manyPaths(), Options::every(10),
	                          [&](const Values& values, qint64) {
		                          take(seen, values);
	                          }),
	      "a list over a bad line");
	rest(6000);
	const auto line = bench.line->seen();
	CHECK(line.damagedBytes > 20 && seen.pushes > 50 && seen.pushes < line.pushes && good(seen),
	      "no value is another" + words(seen) + ", " + std::to_string(line.damagedBytes) +
	          " bytes damaged, " + std::to_string(line.pushes) + " sent");
	CHECK(bench.session.ready() && bench.session.watchState() == State::Running,
	      "and it goes on: " + bench.session.watchProblem().toStdString());
}

// ---- What is refused, in words, and before anything is sent ----
void refused()
{
	Bench bench(true);
	auto& session = bench.session;
	const auto before = bench.line->seen().requests;
	const auto why = [&](const QStringList& paths, Options options = Options::every(20)) {
		QString problem;
		const bool taken = session.watch(
		    paths, options,
		    [](const Values&, qint64) {
		    },
		    &problem);
		return taken ? std::string("taken") : problem.toStdString();
	};
	const auto says = [&](const std::string& said, const std::string& expected) {
		CHECK(said == expected, said);
	};
	says(why({QStringLiteral("m/Wave[7]"), QStringLiteral("m/Wave[7]")}),
	     "\"m/Wave[7]\" is in the watch already");
	says(why({QStringLiteral("m/Wave[1024]")}), "No member at path \"m/Wave[1024]\"");
	says(why({QStringLiteral("m/Frame.Raw")}),
	     "\"m/Frame.Raw\" is not pushed: watch() takes a number, a bool or an enum, a Field of its "
	     "own or within one");
	QStringList wave;
	for (int i = 0; i < 321; ++i)
		wave << QStringLiteral("m/Wave[%1]").arg(i);
	says(why(wave), "321 values: the device pushes at most 320 in one watch");
	wave.removeLast();
	says(why(wave), "these values take a push of 1401 bytes: the device's largest has 1400 "
	                "(DeviceServerOptions::pushBytes)");
	says(
	    why({QStringLiteral("m/Speed"), QStringLiteral("m/Large[3]")}),
	    "\"m/Large[3]\" is a part of a Field of 6000 bytes: the device pushes parts only of Fields up "
	    "to 4096 (DeviceServerOptions::partBytes)");
	says(why({QStringLiteral("m/Speed")}, Options::every(5)),
	     "a period of 5 ms: the device's shortest is 10 ms");
	CHECK(session.watchState() == State::Off && bench.line->seen().requests == before,
	      "nothing was sent");
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication application(argc, argv);
	for (const bool tcp : {true, false}) {
		byPath(tcp);
		many(tcp);
		byIds(tcp);
		onlyWhatChanged(tcp);
		replaces(tcp);
		forgets(tcp);
	}
	lost();
	damaged();
	refused();
	std::printf("Lists of a session: %u checks, %u failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
