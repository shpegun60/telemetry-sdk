// MIT.
#include "Runs.hpp"
#include "Program.hpp"
#include "Rtu.hpp"
#include "Table.hpp"
#include "Measured.hpp"

#include <integration/qt/SerialTransport.hpp>
#include <QtCore/QElapsedTimer>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace wire_cost {
namespace {
constexpr int ownBaud = 115200;
constexpr std::size_t groupFields = 50, blockMembers = 16;

// What measure/MyDevice.hpp puts at this place.
float valueAt(std::size_t place) noexcept
{
	return 1.0f + float(place) * 0.5f;
}

const Right right = holds(valueAt);

std::string text(double value, int digits = 1)
{
	char out[32];
	std::snprintf(out, sizeof out, "%.*f", digits, value);
	return out;
}

struct Cycles {
	std::uint32_t times = 0, least = 0, mean = 0, most = 0;
};

// One line of the two tables.
struct Run {
	int baud = ownBaud;
	std::size_t values = 0;
	std::string each, how;
	Measured apart; // from one whole set of values to the next, in milliseconds
	std::uint64_t falseValues = 0;
	std::array<Cycles, 6> meters{};
	double spreadMs = -1; // pushes alone
	std::string note;
};

constexpr std::array<const char*, 6> meterNames{"Take", "Answer", "Push",
                                                "Send", "Turn",   "Turnaround"};

class Runs {
public:
	explicit Runs(const RunsOptions& options) : options_(options)
	{
		// What was measured is printed, also where a later run ends the program.
		current_ = this;
		std::atexit([] {
			if (current_)
				current_->tables();
		});
	}

	~Runs()
	{
		current_ = nullptr;
	}

	int run()
	{
		awaitWithoutSleeping();
		connect(ownBaud);
		const bool scalars = bool(program_->session.endpoint(QStringLiteral("s0/V00")));
		const bool blocks = bool(program_->session.endpoint(QStringLiteral("blocks/B00")));
		WIRE_CHECK(scalars != blocks,
		           "this board holds no image of examples/nucleo_h7s3l8/measure");
		clockMHz_ = read(QStringLiteral("meter/Clock")).toDouble() / 1e6;
		std::printf("The image `%s`, %g MHz, %g s for each run. The description has %s bytes.\n\n",
		            scalars ? "scalars" : "blocks", clockMHz_, options_.seconds,
		            number(program_->session.descriptorTotal()).c_str());
		for (const int baud : options_.bauds) {
			if (!change(baud))
				continue;
			if (scalars)
				fields();
			else
				wholes();
			if (baud_ != ownBaud) {
				talk(0, ownBaud, 1);
				connect(ownBaud);
			}
			if (blocks)
				modbus(baud);
		}
		tables();
		return good_ && !runs_.empty() ? 0 : 1;
	}

private:
	// ---- The line ----
	void connect(int baud)
	{
		// A session of its own for each rate, as a program that is started for it has.
		QElapsedTimer since;
		since.start();
		QString problem;
		while (true) {
			program_ = std::make_unique<Program>();
			auto transport = std::make_unique<qt::SerialTransport>();
			transport->setTarget(options_.port, baud);
			if (program_->connect(std::move(transport)))
				break;
			problem = program_->session.lastError();
			// The port of a connection that has just ended may take a moment.
			WIRE_CHECK(since.elapsed() < 45000, "no connection at " + std::to_string(baud) +
			                                        " baud: " + problem.toStdString());
			rest(200);
		}
		baud_ = baud;
		settle();
	}

	void settle()
	{
		using Identity = qt::ConnectionSession::IdentityState;
		QElapsedTimer quiet;
		quiet.start();
		WIRE_CHECK(await(
		               [&] {
			               if (program_->session.busy() ||
			                   program_->session.identityState() == Identity::Reading)
				               quiet.restart();
			               return quiet.elapsed() >= 100 || !program_->session.ready();
		               },
		               20000) &&
		               program_->session.ready(),
		           "the connection went: " + program_->session.lastError().toStdString());
	}

	// line/Talk, and the connection is given up: from the end of its answer on the board
	// speaks otherwise.
	void talk(int speech, int baud, int seconds)
	{
		const auto command = program_->session.endpoint(QStringLiteral("line/Talk"));
		bool over = false, taken = false;
		WIRE_CHECK(command && command.call(QVariantMap{{QStringLiteral("Which"), speech},
		                                               {QStringLiteral("Baud"), baud},
		                                               {QStringLiteral("Seconds"), seconds}},
		                                   [&](const auto& result) noexcept {
			                                   taken = bool(result.operation);
			                                   over = true;
		                                   }),
		           "line/Talk was not sent");
		WIRE_CHECK(await([&] {
			           return over;
		           }) &&
		               taken,
		           "the board does not take line/Talk");
		program_->session.disconnect();
		// Until its answer is out and the line is changed.
		rest(50);
	}

	static void rest(qint64 milliseconds)
	{
		if (milliseconds > 0)
			(void)await(
			    [] {
				    return false;
			    },
			    int(milliseconds));
	}

	// Telemetry at this rate for as long as its runs can take, and a little more.
	bool change(int baud)
	{
		if (baud == baud_)
			return true;
		const int seconds = std::min(3600, 60 + int(std::ceil(options_.seconds * 1.5)) * 8);
		QElapsedTimer since;
		talk(0, baud, seconds);
		since.start();
		Program probe;
		auto transport = std::make_unique<qt::SerialTransport>();
		transport->setTarget(options_.port, baud);
		if (!probe.connect(std::move(transport))) {
			std::printf("No answer at %d baud: %s. The board comes back to %d by itself.\n\n", baud,
			            qPrintable(probe.session.lastError()), ownBaud);
			std::fflush(stdout);
			good_ = false;
			// Nobody can tell it to come back earlier.
			rest(seconds * 1000LL + 500 - since.elapsed());
			connect(ownBaud);
			return false;
		}
		probe.session.disconnect();
		connect(baud);
		return true;
	}

	// ---- The meters ----
	QVariant read(const QString& path)
	{
		QVariant value;
		const auto field = program_->session.endpoint(path);
		bool over = false;
		WIRE_CHECK(field, "the board has no " + path.toStdString());
		field.read(&program_->session, [&](const auto& answer) {
			WIRE_CHECK(answer, "a meter of the board was not read");
			value = answer.value();
			over = true;
		});
		WIRE_CHECK(await([&] {
			           return over;
		           }),
		           "no answer for " + path.toStdString());
		return value;
	}

	// "Reset" begins them anew, "Hold" ends them.
	void meters(const char* what)
	{
		const auto command =
		    program_->session.endpoint(QStringLiteral("meter/") + QLatin1String(what));
		bool over = false;
		WIRE_CHECK(command && command.call([&](const auto& result) noexcept {
			over = bool(result.operation);
		}),
		           std::string("not sent: ") + what);
		WIRE_CHECK(await([&] {
			           return over;
		           }),
		           std::string("came to no end: ") + what);
	}

	void readMeters(Run& run)
	{
		for (std::size_t i = 0; i < meterNames.size(); ++i) {
			const auto said = read(QStringLiteral("meter/") + QLatin1String(meterNames[i])).toMap();
			const auto part = [&said](const char* name) {
				return said.value(QLatin1String(name)).toUInt();
			};
			run.meters[i] = {part("Times"), part("Least"), part("Mean"), part("Most")};
		}
	}

	// ---- What is measured ----
	Run begin(std::size_t values, const std::string& each, const std::string& how)
	{
		Run run;
		run.baud = baud_;
		run.values = values;
		run.each = each;
		run.how = how;
		return run;
	}

	void end(Run& run)
	{
		good_ = good_ && run.falseValues == 0 && run.apart.count() != 0;
		std::printf("%d baud, %zu values, %s, %s: %zu times, %s ms, %s a second, %llu false%s%s\n",
		            run.baud, run.values, run.each.c_str(), run.how.c_str(), run.apart.count(),
		            text(run.apart.of(50)).c_str(), often(run).c_str(),
		            static_cast<unsigned long long>(run.falseValues), run.note.empty() ? "" : "; ",
		            run.note.c_str());
		std::fflush(stdout);
		runs_.push_back(run);
	}

	static std::string often(const Run& run)
	{
		return run.apart.count() == 0 ? "-" : text(1000 / std::max(run.apart.of(50), 0.001));
	}

	// For its time, and until there are some at all.
	bool goesOn(const QElapsedTimer& since, const Measured& apart) const
	{
		const auto elapsed = double(since.nsecsElapsed());
		return elapsed < options_.seconds * 1e9 ||
		       (apart.count() < 3 && elapsed < options_.seconds * 1e9 + 8e9);
	}

	// What the line lost, for the line of its run: answers that came when they were asked for
	// again, in their round and its time, and connections that ended of it.
	static std::string losses(std::uint64_t again, int ended)
	{
		auto note = again == 0 ? std::string{}
		                       : "answers lost and asked for again: " + std::to_string(again);
		if (ended != 0)
			note += (note.empty() ? "" : "; ") + ("connections ended: " + std::to_string(ended));
		return note;
	}

	// One whole set after the other, as fast as the answers come. The session asks for a lost
	// answer again; only when that is in vain the connection ends, and the next one goes on.
	void polled(Run run, const std::function<std::unique_ptr<Watching>()>& make)
	{
		meters("Reset");
		auto watching = make();
		auto before = program_->session.lostAnswers();
		std::uint64_t again = 0;
		int ended = 0;
		QElapsedTimer all, one;
		all.start();
		while (goesOn(all, run.apart)) {
			one.start();
			if (watching->cycle()) {
				run.apart.add(double(one.nsecsElapsed()) / 1e6);
				continue;
			}
			WIRE_CHECK(++ended <= 5, "the line loses too much");
			again += program_->session.lostAnswers() - before;
			run.falseValues += watching->falseValues();
			watching.reset();
			connect(baud_);
			watching = make();
			before = program_->session.lostAnswers();
		}
		run.note = losses(again + program_->session.lostAnswers() - before, ended);
		meters("Hold");
		readMeters(run);
		run.falseValues += watching->falseValues();
		end(run);
	}

	// As fast as the line carries them, and what one push has no room for read beside it: a period
	// at which both keep pace.
	void pushed(std::size_t values, const std::vector<std::uint32_t>& ids)
	{
		// The board's clock goes first, in the place of one value: how old a push is.
		std::vector<std::uint32_t> wanted{program_->idOf(QStringLiteral("meter/Milliseconds"))};
		wanted.insert(wanted.end(), ids.begin(), ids.begin() + std::ptrdiff_t(values - 1));
		std::uint32_t boardMs = 0;
		Watching watching(*program_, wanted, [&boardMs](std::size_t place, std::uint32_t raw) {
			if (place == 0)
				boardMs = raw;
			return place == 0 || right(place - 1, raw);
		});
		auto run = begin(values, "a Field", "pushed");
		const auto room = roomIn(program_->session, values);
		const double pushMs = double(room.bytes) * 10'000 / baud_;
		std::uint32_t period = program_->session.pushCapability()->minPeriodMs;
		if (room.values < values) {
			Watching rest(*program_,
			              std::vector<std::uint32_t>(wanted.begin() + std::ptrdiff_t(room.values),
			                                         wanted.end()));
			QElapsedTimer since;
			since.start();
			for (int i = 0; i < 5; ++i)
				WIRE_CHECK(rest.cycle(), "a round of values was lost");
			period = std::uint32_t(std::ceil((double(since.nsecsElapsed()) / 5e6 + pushMs) * 1.1));
			run.how = number(room.values) + " pushed every " + std::to_string(period) + " ms, " +
			          number(values - room.values) + " read";
		}
		pushed(run, watching, period, boardMs);
	}

	// The same of members and elements, where the device pushes them.
	void pushed(std::size_t values, const std::string& each,
	            const std::function<QString(std::size_t place)>& path, std::size_t every)
	{
		const auto lists = program_->session.listCapability();
		if (!lists || roomIn(program_->session, values).values < values)
			return;
		QStringList wanted{QStringLiteral("meter/Milliseconds")};
		for (std::size_t place = 0; place + 1 < values; ++place)
			wanted.push_back(path(place * every));
		std::uint32_t boardMs = 0;
		Watching watching(*program_, wanted, [&boardMs, every](std::size_t at, std::uint32_t raw) {
			if (at == 0)
				boardMs = raw;
			return at == 0 || right((at - 1) * every, raw);
		});
		pushed(begin(values, each, "pushed"), watching, lists->minPeriodMs, boardMs);
	}

	void pushed(Run run, Watching& watching, std::uint32_t period, const std::uint32_t& boardMs)
	{
		std::vector<double> late;
		qint64 last = 0;
		bool counts = false;
		Measured apart;
		watching.onPush = [&](qint64 arrivalNs) {
			if (counts) {
				late.push_back(double(arrivalNs) / 1e6 - double(boardMs));
				if (last != 0)
					apart.add(double(arrivalNs - last) / 1e6);
				last = arrivalNs;
			}
		};
		meters("Reset");
		watching.subscribe(period, std::uint32_t(options_.seconds * 1000) + 20000);
		counts = true;
		const auto before = watching.falseValues();
		const auto lostBefore = program_->session.lostAnswers();
		QElapsedTimer all, one;
		all.start();
		if (watching.polled() == 0) {
			(void)await(
			    [&] {
				    return !goesOn(all, apart);
			    },
			    int(options_.seconds * 1000) + 10000);
			run.apart = apart;
		} else {
			while (goesOn(all, run.apart) || goesOn(all, apart)) {
				one.start();
				WIRE_CHECK(watching.cycle(), "a round of values was lost");
				run.apart.add(double(one.nsecsElapsed()) / 1e6);
			}
			run.note = "pushes every " + text(apart.of(50)) + " ms";
			// Both have to come for the set to be whole.
			if (apart.of(50) > run.apart.of(50))
				run.apart = apart;
		}
		if (const auto lost = losses(program_->session.lostAnswers() - lostBefore, 0);
		    !lost.empty())
			run.note += (run.note.empty() ? "" : "; ") + lost;
		meters("Hold");
		watching.onPush = {};
		WIRE_CHECK(apart.count() >= 3, "the pushes stopped");
		run.falseValues = watching.falseValues() - before;
		program_->session.stopWatching();
		settle();
		std::sort(late.begin(), late.end());
		run.spreadMs = late[std::size_t(double(late.size() - 1) * 0.95)] - late.front();
		readMeters(run);
		end(run);
	}

	// Of the image `scalars`.
	void fields()
	{
		std::vector<std::uint32_t> ids;
		for (std::size_t place = 0; place < 300; ++place)
			ids.push_back(program_->idOf(QStringLiteral("s%1/V%2")
			                                 .arg(place / groupFields)
			                                 .arg(place % groupFields, 2, 10, QLatin1Char('0'))));
		for (const std::size_t values : {10, 50, 300}) {
			const std::vector<std::uint32_t> wanted(ids.begin(),
			                                        ids.begin() + std::ptrdiff_t(values));
			polled(begin(values, "a Field", "read"), [&] {
				return std::make_unique<Watching>(*program_, wanted, right);
			});
			pushed(values, ids);
		}
	}

	// Of the image `blocks`, over telemetry.
	void wholes()
	{
		for (const std::size_t values : {10, 50, 300}) {
			std::vector<Watching::Whole> wanted;
			for (std::size_t at = 0; at < values; at += blockMembers)
				wanted.push_back(
				    {program_->idOf(QStringLiteral("blocks/B%1")
				                        .arg(at / blockMembers, 2, 10, QLatin1Char('0'))),
				     std::min(blockMembers, values - at), blockMembers * sizeof(float)});
			polled(begin(values, "a member of a struct of 16", "read"), [&] {
				return std::make_unique<Watching>(*program_, wanted, right);
			});
			pushed(
			    values, "a member of a struct of 16",
			    [](std::size_t place) {
				    return QStringLiteral("blocks/B%1.M%2")
				        .arg(place / blockMembers, 2, 10, QLatin1Char('0'))
				        .arg(place % blockMembers);
			    },
			    1);
		}
		for (const std::size_t values : {10, 50, 300})
			pushed(
			    values, "an element of `float[1024]`",
			    [](std::size_t place) {
				    return QStringLiteral("arrays/Wave[%1]").arg(place);
			    },
			    3);
		for (const std::size_t values : {10, 50, 300}) {
			const std::vector<Watching::Whole> wanted{
			    {program_->idOf(QStringLiteral("arrays/Part")), values, 500 * sizeof(float)}};
			polled(begin(values, "an element of `float[500]`", "read"), [&] {
				return std::make_unique<Watching>(*program_, wanted, right);
			});
		}
	}

	// Of the image `blocks`, over Modbus RTU, each way for the time of one run: values in a row, as a
	// block has them; every second value of an array, asked for as a good master does, with the gaps
	// read along; and the same values one by one.
	void modbus(int baud)
	{
		const auto row = [](std::size_t place) {
			return std::uint16_t(2 * place); // blocks
		};
		const auto apart = [](std::size_t place) {
			return std::uint16_t(608 + 4 * place); // arrays/Wave
		};
		for (const std::size_t values : {10, 50, 300})
			modbus(baud, values, "in a row of registers", row, 1, false);
		for (const std::size_t values : {10, 50, 300})
			modbus(baud, values, "here and there, the gaps read along", apart, 2, false);
		for (const std::size_t values : {10, 50, 300})
			modbus(baud, values, "here and there, one request a value", apart, 2, true);
	}

	// every: the value at a place is that of this many places further on in the device's own order.
	void modbus(int baud, std::size_t values, const std::string& each,
	            std::uint16_t (*registerOf)(std::size_t), std::size_t every, bool singly)
	{
		std::vector<std::uint16_t> registers;
		for (std::size_t place = 0; place < values; ++place)
			registers.push_back(registerOf(place));
		const auto requests = singly ? rtuSingles(registers) : rtuRequests(registers, baud);
		// The last round begins before the time is over, and the board has to speak Modbus to its end:
		// at 9,600 baud 300 single requests are 9 s. No run for less than one round.
		const auto round = rtuRoundMs(requests, baud) / 1000;
		if (singly && round > options_.seconds)
			return;
		auto run = begin(values, each, "Modbus RTU");
		run.baud = baud;
		const int seconds = int(std::ceil(options_.seconds + round)) + 2;
		talk(1, baud, seconds);
		QElapsedTimer all, one;
		all.start();
		RtuMaster master;
		WIRE_CHECK(await(
		               [&] {
			               return master.open(options_.port, baud);
		               },
		               2000),
		           master.problem().toStdString());
		unsigned lost = 0;
		const auto until = all.elapsed() + qint64(options_.seconds * 1000);
		while (all.elapsed() < until) {
			one.start();
			bool whole = true;
			for (const auto& request : requests) {
				whole = master.read(request);
				if (!whole)
					break;
				for (const auto place : request.places)
					run.falseValues += !right(place * every, master.value(registers[place]));
			}
			if (whole)
				run.apart.add(double(one.nsecsElapsed()) / 1e6);
			else
				WIRE_CHECK(++lost < 20, "Modbus RTU at " + std::to_string(baud) +
				                            " baud: " + master.problem().toStdString());
		}
		if (lost != 0)
			run.note = "requests without a right answer: " + std::to_string(lost) + ", the last " +
			           master.problem().toStdString();
		master = {};
		rest(seconds * 1000LL + 300 - all.elapsed());
		connect(ownBaud);
		readMeters(run);
		end(run);
	}

	// ---- What is printed ----
	void tables() const
	{
		std::printf(
		    "\n## Times\n\n| Baud | Values | Each is | They come | Times | Median, ms | 95 of 100 | 99 of 100 | "
		    "Times a second | Spread of a push's age, ms | False | |\n"
		    "| ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |\n");
		for (const auto& run : runs_)
			std::printf("| %d | %zu | %s | %s | %zu | %s | %s | %s | %s | %s | %llu | %s |\n",
			            run.baud, run.values, run.each.c_str(), run.how.c_str(), run.apart.count(),
			            text(run.apart.of(50), 2).c_str(), text(run.apart.of(95), 2).c_str(),
			            text(run.apart.of(99), 2).c_str(), often(run).c_str(),
			            run.spreadMs < 0 ? "" : text(run.spreadMs).c_str(),
			            static_cast<unsigned long long>(run.falseValues), run.note.c_str());
		std::printf(
		    "\n## The processor\n\nMicroseconds, the mean and the most of each; %g cycles are one. What they mean is on the page of "
		    "the image.\n\n| Baud | Values | Each is | They come |",
		    clockMHz_);
		for (const auto* name : meterNames)
			std::printf(" %s |", name);
		std::printf("\n| ---: | ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |\n");
		for (const auto& run : runs_) {
			std::printf("| %d | %zu | %s | %s |", run.baud, run.values, run.each.c_str(),
			            run.how.c_str());
			for (const auto& cycles : run.meters)
				std::printf(" %s |", cycles.times == 0 ? ""
				                                       : (text(cycles.mean / clockMHz_, 2) + " / " +
				                                          text(cycles.most / clockMHz_, 1))
				                                             .c_str());
			std::printf("\n");
		}
		std::fflush(stdout);
	}

	inline static const Runs* current_ = nullptr;
	const RunsOptions options_;
	std::unique_ptr<Program> program_;
	std::vector<Run> runs_;
	int baud_ = ownBaud;
	double clockMHz_ = 600;
	bool good_ = true;
};
} // namespace

int measureRuns(const RunsOptions& options)
{
	return Runs(options).run();
}
} // namespace wire_cost
