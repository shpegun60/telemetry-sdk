// A bad line for an hour. MIT.
#include "Endure.hpp"
#include "Bench.hpp"
#include "board/Places.hpp"

#include <integration/files/Client.hpp>
#include <QtCore/QDateTime>
#include <algorithm>
#include <array>
#include <cstdio>
#include <optional>
#include <random>

namespace lost_answers {
namespace {
namespace files = telemetry::integration::files;
using Number = std::optional<std::uint32_t>;

template<class Result>
Number numberOf(const Result& result)
{
	if (!result.hasValue())
		return {};
	const auto number = result.value.template get<std::uint32_t>();
	return number ? Number(number.value) : Number{};
}

class Enduring {
public:
	Enduring(const std::function<std::unique_ptr<qt::SessionTransport>()>& way, qint32 baud,
	         double seconds, bool says)
	    : way_(way), slower_(std::max(1, 115200 / baud)), seconds_(seconds), says_(says)
	{}

	Endured run()
	{
		connect();
		const auto before = damagedBytes();
		// What was lost until now, this reading too, is in that number already.
		counted_ = session_.lostAnswers();
		since_.start();
		QElapsedTimer minute, file;
		minute.start();
		file.start();
		while (double(since_.elapsed()) / 1000 < seconds_) {
			for (int i = 0; i < 9; ++i)
				timesRead();
			manyPlaces();
			placesInABatch();
			onePlace();
			if (file.elapsed() > std::min(10000, 2000 * slower_) || result_.files == 0) {
				description();
				file.restart();
			}
			if (!session_.ready())
				again();
			if (says_ && minute.elapsed() >= 60000) {
				minute.restart();
				hold(before);
				say();
			}
		}
		hold(before);
		// Half of them may be missed beside a getter that takes two seconds.
		result_.pushing = session_.pushSupported();
		if (result_.pushing && result_.pushes * 4 < quint64(since_.elapsed() / pushPeriodMs()))
			result_.pushes = 0;
		if (says_)
			say();
		return result_;
	}

private:
	// The losses first and then the bytes, for each loss had its byte before it was known.
	void hold(std::uint32_t before)
	{
		result_.lost = ended_ + session_.lostAnswers() - counted_;
		result_.damaged = damagedBytes() - before;
	}

	int pushPeriodMs() const
	{
		return 200 * slower_;
	}

	void connect()
	{
		// While the device is found out nothing is asked again, so a bad line may need more
		// than one try for it, and a slow one its time.
		const auto opened = [this] {
			return session_.connectTransport(way_()) &&
			       await(
			           [this] {
				           return (session_.ready() && !session_.busy()) || session_.filesOnly() ||
				                  !session_.lastError().isEmpty();
			           },
			           180000) &&
			       session_.ready();
		};
		if (!opened() && !opened() && !opened()) {
			std::fprintf(stderr, "No connection: %s\n", qUtf8Printable(session_.lastError()));
			std::exit(1);
		}
		times_ = idOf(QStringLiteral("line/TimesRead"));
		damaged_ = idOf(QStringLiteral("line/DamagedBytes"));
		for (unsigned place = 1; place <= places; ++place)
			ids_[place - 1] = {idOf(pathOf(place)), place};
		(void)await(
		    [this] {
			    return session_.pushSupported();
		    },
		    1000 * slower_);
		if (!session_.pushSupported())
			return;
		// Twelve of them, and not in the order in which the device has them.
		QStringList paths;
		for (unsigned i = 0; i < 12; ++i)
			paths << pathOf(pushed(i));
		QString problem;
		if (!session_.watch(
		        paths, qt::ConnectionSession::WatchOptions::every(std::uint32_t(pushPeriodMs())),
		        [this](const auto& values, qint64) {
			        ++result_.pushes;
			        if (values.size() != 12)
				        ++result_.misplaced;
			        for (const auto& item : values)
				        judge(Pushed, item.index < 12 ? pushed(unsigned(item.index)) : 0,
				              item.status == telemetry::protocol::encoded::read_many::ItemStatus::Ok
				                  ? Number(item.value.template get<std::uint32_t>().value)
				                  : Number{});
		        },
		        &problem))
			std::printf("No pushes: %s\n", qUtf8Printable(problem));
	}

	std::uint32_t idOf(const QString& path)
	{
		const auto endpoint = session_.endpoint(path);
		if (!endpoint) {
			std::fprintf(stderr, "The device has no %s: it is not the one of board/MyDevice.hpp\n",
			             qUtf8Printable(path));
			std::exit(1);
		}
		return endpoint.id();
	}

	static QString pathOf(unsigned place)
	{
		return QStringLiteral("places/P%1").arg(place, 2, 10, QLatin1Char('0'));
	}

	static unsigned pushed(unsigned i)
	{
		return i * 13 % places + 1;
	}

	void again()
	{
		++result_.connections;
		ended_ += session_.lostAnswers() - counted_;
		counted_ = 0;
		std::printf("The connection ended: %s\n", qUtf8Printable(session_.lastError()));
		std::fflush(stdout);
		connect();
	}

	// What came under the name of a place: its own, and read later than the last one. A push
	// overtakes nothing, but it may be handed on before an answer that came first.
	enum Way {
		Asked,
		Pushed
	};

	void judge(Way way, unsigned place, Number value)
	{
		++result_.values;
		if (!value || placeOf(*value) != place) {
			++result_.misplaced;
			return;
		}
		auto& last = last_[way][place];
		if (last != 0 && countOf(*value) <= last)
			++result_.old;
		last = countOf(*value);
	}

	template<class Submit>
	void ask(Submit&& submit)
	{
		bool over = false;
		if (submit(over))
			(void)await(
			    [&over] {
				    return over;
			    },
			    60000, Loop::Runs);
	}

	std::uint32_t damagedBytes()
	{
		Number bytes;
		while (!bytes && session_.ready())
			ask([&](bool& over) {
				return bool(session_.readFieldValue(damaged_, [&](const auto& result) noexcept {
					bytes = numberOf(result);
					over = true;
				}));
			});
		return bytes.value_or(0);
	}

	// Each reading of it is one more than the one before; what is left out was counted by
	// the device and never came here.
	void timesRead()
	{
		ask([this](bool& over) {
			return bool(session_.readFieldValue(times_, [&](const auto& result) noexcept {
				over = true;
				const auto value = numberOf(result);
				if (!value && !result.operation)
					return; // the connection ended, which is counted there
				const auto last = last_[Asked][0];
				judge(Asked, 0, value);
				if (!value || placeOf(*value) != 0)
					return;
				++result_.readings;
				result_.late += takesMs(countOf(*value), 115200) != 0;
				if (last != 0 && countOf(*value) > last)
					result_.leftOut += countOf(*value) - last - 1;
			}));
		});
	}

	// Another order each time, and another number of them.
	std::size_t shuffled(std::size_t most)
	{
		std::shuffle(ids_.begin(), ids_.end(), random_);
		return 1 + random_() % most;
	}

	void manyPlaces()
	{
		const auto count = shuffled(places);
		std::array<std::uint32_t, places> asked{};
		for (std::size_t i = 0; i < count; ++i)
			asked[i] = ids_[i].id;
		ask([&](bool& over) {
			return bool(
			    session_.readMany(std::span(asked).first(count), [&](const auto& result) noexcept {
				    over = true;
				    if (!result.operation)
					    return;
				    ++result_.rounds;
				    result_.misplaced += result.count != count;
				    for (std::size_t i = 0; i < count && i < result.count; ++i)
					    judge(Asked, ids_[i].place, numberOf(result.items[i]));
			    }));
		});
	}

	void placesInABatch()
	{
		const auto count = shuffled(8);
		std::array<qt::ConnectionSession::BatchRequest, 8> steps{};
		for (std::size_t i = 0; i < count; ++i)
			steps[i] = {cl::Operation::FieldRead, ids_[i].id, {}};
		ask([&](bool& over) {
			return bool(
			    session_.batch(std::span(steps).first(count), [&](const auto& result) noexcept {
				    over = true;
				    if (!result.operation)
					    return;
				    ++result_.rounds;
				    result_.misplaced += result.count != count;
				    for (std::size_t i = 0; i < count && i < result.count; ++i)
					    judge(Asked, ids_[i].place, numberOf(result.items[i]));
			    }));
		});
	}

	void onePlace()
	{
		(void)shuffled(1);
		ask([&](bool& over) {
			return bool(session_.readFieldValue(ids_[0].id, [&](const auto& result) noexcept {
				over = true;
				if (const auto value = numberOf(result); value || result.operation)
					judge(Asked, ids_[0].place, value);
			}));
		});
	}

	// The description again, against the one that the connection began with.
	void description()
	{
		std::vector<std::byte> bytes;
		const auto sink = [&bytes](cl::Input piece) noexcept {
			bytes.insert(bytes.end(), piece.begin(), piece.end());
			return true;
		};
		files::FileReader<qt::ConnectionSession, decltype(sink)> reader(session_, sink);
		if (reader.start(0) != cl::Status::Ok)
			return;
		(void)await(
		    [&] {
			    (void)reader.poll();
			    return reader.finished();
		    },
		    120000, Loop::Runs);
		if (reader.state() != files::ReadState::Complete)
			return;
		++result_.files;
		const auto storage = session_.storage();
		result_.falseFiles += !storage || !std::ranges::equal(storage->input(), bytes);
	}

	void say()
	{
		std::printf(
		    "%s  %.0f min: %llu readings of the count (%llu late), %llu rounds, %llu "
		    "pushes, %llu values, %llu files; %llu answers lost, %llu bytes damaged, %llu "
		    "numbers left out, %llu old, %llu under a wrong name, %llu files that differ, "
		    "%llu connections ended\n",
		    qUtf8Printable(QDateTime::currentDateTime().toString(QStringLiteral("hh:mm:ss"))),
		    double(since_.elapsed()) / 60000, qulonglong(result_.readings),
		    qulonglong(result_.late), qulonglong(result_.rounds), qulonglong(result_.pushes),
		    qulonglong(result_.values), qulonglong(result_.files), qulonglong(result_.lost),
		    qulonglong(result_.damaged), qulonglong(result_.leftOut), qulonglong(result_.old),
		    qulonglong(result_.misplaced), qulonglong(result_.falseFiles),
		    qulonglong(result_.connections));
		std::fflush(stdout);
	}

	struct Place {
		std::uint32_t id = 0;
		unsigned place = 0;
	};

	const std::function<std::unique_ptr<qt::SessionTransport>()>& way_;
	const int slower_;
	const double seconds_;
	const bool says_;
	qt::ConnectionSession session_;
	QElapsedTimer since_;
	std::array<Place, places> ids_{};
	std::uint32_t times_ = 0, damaged_ = 0;
	std::array<std::array<std::uint32_t, places + 1>, 2> last_{};
	// Lost on connections that ended, and on this one before it was counted.
	quint64 ended_ = 0, counted_ = 0;
	std::minstd_rand random_{1};
	Endured result_;
};
} // namespace

std::string Endured::wrong() const
{
	std::string all;
	const auto say = [&all](bool is, const std::string& what) {
		if (is)
			all += (all.empty() ? "" : "; ") + what;
	};
	const auto some = [](quint64 number) {
		return std::to_string(number);
	};
	say(readings == 0 || rounds == 0 || files == 0, "something was never read");
	say(late == 0, "no getter took its time, so nothing was late and not lost");
	say(pushing && pushes == 0, "the pushes did not come all the while");
	say(connections != 0, some(connections) + " connections ended");
	say(lost > damaged, some(lost) + " answers were asked for again and only " + some(damaged) +
	                        " bytes damaged: something is repeated without need");
	say(leftOut > lost, some(leftOut) + " numbers left out and only " + some(lost) +
	                        " answers lost: a getter ran twice");
	say(old != 0, some(old) + " values older than the one before");
	say(misplaced != 0, some(misplaced) + " values under a wrong name, or none");
	say(falseFiles != 0, some(falseFiles) + " files that differ");
	return all;
}

Endured endure(const std::function<std::unique_ptr<qt::SessionTransport>()>& way, qint32 baud,
               double seconds, bool says)
{
	return Enduring(way, baud, seconds, says).run();
}

// The program for the board, tried on a line in memory that loses one frame in some fifteen,
// and never the same reading three times, which would end the connection by right.
void checkEnduring()
{
	const auto lossy = [](Script script) {
		// One frame as the device is found out, by its files, which costs that try; then from
		// the first reading of a value on.
		script.fate = [open = false, found = 0, left = 10u,
		               random = std::minstd_rand{7}](const Frame& f) mutable {
			open = open || f.operation != 0;
			if (!open)
				return ++found == 5 ? Fate::Lost : Fate::Passes;
			if (--left != 0)
				return Fate::Passes;
			left = 10 + unsigned(random() % 11);
			return Fate::Lost;
		};
		return script;
	};
	const auto tried = [](const Script& script, double seconds) {
		const auto line = makeSerialLine();
		line->play(script);
		return endure(
		    [&line] {
			    return line->transport();
		    },
		    115200, seconds, false);
	};
	const auto well = tried(lossy({}), 12);
	CHECK(well.wrong().empty(), well.wrong());
	CHECK(well.lost > 5 && well.leftOut > 0 && well.pushing && well.values > 1000,
	      "the line was too good: " + std::to_string(well.lost) + " lost, " +
	          std::to_string(well.leftOut) + " left out, " + std::to_string(well.values) +
	          " values");
	// Nothing is lost on a good line, however late an answer is.
	const auto good = tried({}, 4);
	CHECK(good.wrong().empty() && good.lost == 0 && good.leftOut == 0,
	      std::to_string(good.lost) + " lost on a good line: " + good.wrong());
	// And what it is for: each of these has to be found, and nothing else said.
	const auto finds = [&tried](const Script& script, const std::string& what) {
		const auto wrong = tried(script, 4).wrong();
		CHECK(wrong.find(what) != std::string::npos && wrong.find(';') == std::string::npos,
		      "looked for \"" + what + "\", and it said \"" + wrong + "\"");
	};
	finds(lossy({.untold = true}), "something is repeated without need");
	finds({.mixesUp = true}, "under a wrong name");
	finds({.forges = true}, "files that differ");
}
} // namespace lost_answers
