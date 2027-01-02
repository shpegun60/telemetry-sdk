// A line that damages a byte now and then: what comes of 50 values read or pushed
// over it, counted, and what that is in time, reckoned for 115,200 baud. MIT.
#include "Program.hpp"
#include "Table.hpp"

#include <integration/qt/SerialTransport.hpp>
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <cmath>
#include <cstdio>
#include <tuple>

namespace wire_cost {
namespace {
constexpr std::size_t watchedValues = 50;

std::vector<std::uint32_t> firstIds(const Program& program)
{
	std::vector<std::uint32_t> ids;
	for (std::size_t i = 0; i < watchedValues; ++i)
		ids.push_back(
		    program.idOf(QStringLiteral("Device/Group00/Value%1").arg(i, 2, 10, QLatin1Char('0'))));
	return ids;
}

// A device of 100 Fields on a line of its own, and a program that connects again
// whenever its connection is gone.
struct Bench {
	Bench()
	{
		(void)connect();
	}

	std::unique_ptr<Watching> watching()
	{
		// Every value of this device is a zero.
		auto made =
		    std::make_unique<Watching>(program, firstIds(program), holds([](std::size_t) noexcept {
			                               return 0.0f;
		                               }));
		return made;
	}

	// Until there is a connection and the session has read what it reads by itself.
	// How many times it was tried.
	unsigned connect()
	{
		for (unsigned tries = 1;; ++tries) {
			WIRE_CHECK(tries < 20,
			           "no connection on a bad line: " + program.session.lastError().toStdString());
			if (program.connect(board->transport()) && program.settle(*board))
				return tries;
			ended();
		}
	}

	// After an answer was lost three times, or while the device is found out.
	void ended()
	{
		WIRE_CHECK(await([this] {
			           return !program.session.ready() && !program.session.connecting();
		           }),
		           "the connection did not end");
	}

	std::unique_ptr<SerialBoard> board = makeSerialBoard(makeHundred(Line::Serial, false));
	Program program;
};

// The likelihoods, and how many bytes show some ten of their damages or more.
struct Badness {
	const char* oneIn;
	double likelihood;
	std::uint64_t bytes;
};

constexpr Badness badnesses[]{{"100 000", 1e-5, 3'000'000}, {"1 000 000", 1e-6, 10'000'000}};

struct Read {
	std::uint64_t bytes = 0, rounds = 0, falseValues = 0;
	unsigned damaged = 0, breaks = 0;
	std::uint64_t lost = 0; // and asked for again
};

// Rounds of 50 values, one after the other, until so many bytes went over the line.
Read readOver(const Badness& bad)
{
	Bench bench;
	// Each way has a seed of its own, always the same.
	bench.board->setDamage(Damage{bad.likelihood, 1}, Damage{bad.likelihood, 2});
	Read result;
	const auto begin = bench.board->count();
	auto watching = bench.watching();
	while ((bench.board->count() - begin).bytes() < bad.bytes) {
		if (watching->cycle()) {
			++result.rounds;
			continue;
		}
		++result.breaks;
		bench.ended();
		result.lost += bench.program.session.lostAnswers();
		result.falseValues += watching->falseValues();
		(void)bench.connect();
		watching = bench.watching();
	}
	result.lost += bench.program.session.lostAnswers();
	result.falseValues += watching->falseValues();
	result.bytes = (bench.board->count() - begin).bytes();
	result.damaged = bench.board->damagedToDevice() + bench.board->damagedFromDevice();
	return result;
}

struct Pushed {
	std::uint64_t bytes = 0, sent = 0, came = 0, falseValues = 0;
	unsigned damaged = 0;
};

// A device pushes for one lease, which no renewal prolongs here: its clock runs much
// faster than that of the program. So the bytes are sent in parts, each on a
// subscription of its own and with damage of its own.
Pushed pushedOver(const Badness& bad)
{
	constexpr unsigned partPushes = 5000;
	constexpr std::uint32_t shortestMs = 10; // 60 s of lease are 6,000 of them
	Bench bench;
	Pushed result;
	for (std::uint64_t part = 1; result.bytes < bad.bytes; ++part) {
		const auto watching = bench.watching();
		watching->subscribe(shortestMs);
		WIRE_CHECK(bench.program.settle(*bench.board), "the connection went");
		bench.board->setDamage(std::nullopt, Damage{bad.likelihood, 100 + part});
		const auto begin = bench.board->count();
		const auto before = watching->pushes();
		bool hurt = false;
		for (unsigned i = 0; i < partPushes; ++i) {
			const auto came = watching->pushes();
			const auto damaged = bench.board->damagedFromDevice();
			bench.board->pass(shortestMs);
			const bool settled = await(
			    [&] {
				    return watching->pushes() != came ||
				           bench.board->damagedFromDevice() != damaged;
			    },
			    hurt ? 50 : 20000);
			// Behind a push whose end was damaged the next one is lost with it.
			WIRE_CHECK(settled || hurt, "a push neither came nor was damaged");
			hurt = bench.board->damagedFromDevice() != damaged;
		}
		// What is still on its way.
		WIRE_CHECK(bench.program.settle(*bench.board), "a damaged push ended the connection");
		bench.board->setDamage(std::nullopt, std::nullopt);
		const auto count = bench.board->count() - begin;
		WIRE_CHECK(count.exchanges == 0 && count.pushes == partPushes,
		           "a request went out among the pushes");
		result.bytes += count.bytes();
		result.sent += count.pushes;
		result.came += watching->pushes() - before;
		result.falseValues += watching->falseValues();
	}
	result.damaged = bench.board->damagedFromDevice();
	return result;
}

// A program that sets no limit of its own, and one damaged reply: how long until the
// reading that waits is over, by the clock, and whether the connection is there then.
// The others go on beside it, for it takes half a minute.
class Silence {
public:
	// The damaged reply is that of the reading, or that of a lease's renewal before it.
	explicit Silence(bool renewal) : watching_(bench_.watching())
	{
		const auto before = bench_.board->count().exchanges;
		if (renewal) {
			watching_->subscribe(periodMs, 3000);
			WIRE_CHECK(bench_.program.settle(*bench_.board), "the connection went");
			beside_ = bench_.watching();
		}
		bench_.board->damageNextReply();
		if (renewal)
			WIRE_CHECK(await([&] {
				           return bench_.board->count().exchanges == before + 2;
			           }),
			           "the lease was not renewed");
		WIRE_CHECK(reading().submit(), "a portion was refused");
		since_.start();
		QObject::connect(&look_, &QTimer::timeout, &look_, [this] {
			if (!overMs_ && reading().idle())
				overMs_ = since_.elapsed();
		});
		look_.start(10);
	}

	// Whether a push still comes while the renewal is waited for.
	bool pushesGoOn()
	{
		const auto pushes = watching_->pushes();
		bench_.board->pass(periodMs);
		return await(
		           [&] {
			           return watching_->pushes() > pushes;
		           },
		           1000) &&
		       !overMs_;
	}

	// In whole seconds, for a clock says no number twice.
	std::string standstill()
	{
		WIRE_CHECK(await(
		               [this] {
			               return overMs_.has_value();
		               },
		               60000),
		           "the reading came to no end");
		return *overMs_ < 1000 ? "under 1" : number(std::uint64_t((*overMs_ + 500) / 1000));
	}

	// Once it is over.
	const char* connection()
	{
		return await(
		           [this] {
			           return !bench_.program.session.ready();
		           },
		           300)
		           ? "ends"
		           : "stays";
	}

private:
	Watching& reading() noexcept
	{
		return beside_ ? *beside_ : *watching_;
	}

	static constexpr std::uint32_t periodMs = 100;
	Bench bench_;
	std::unique_ptr<Watching> watching_, beside_;
	QElapsedTimer since_;
	QTimer look_;
	std::optional<qint64> overMs_;
};

// How far apart two pushes are, by the device's clock, with one between them damaged.
double gapMs()
{
	constexpr std::uint32_t periodMs = 100;
	Bench bench;
	const auto watching = bench.watching();
	watching->subscribe(periodMs);
	WIRE_CHECK(bench.program.settle(*bench.board), "the connection went");
	// So many bytes of it that it cannot come through whole.
	bench.board->setDamage(std::nullopt, Damage{0.1, 1});
	bench.board->pass(periodMs);
	WIRE_CHECK(await([&] {
		           return bench.board->damagedFromDevice() != 0;
	           }),
	           "no push was damaged");
	bench.board->setDamage(std::nullopt, std::nullopt);
	const auto pushes = watching->pushes();
	std::uint32_t passed = periodMs;
	do {
		WIRE_CHECK(passed < 2000, "no push came after a damaged one");
		bench.board->pass(periodMs);
		passed += periodMs;
	} while (!await(
	    [&] {
		    return watching->pushes() != pushes;
	    },
	    200));
	WIRE_CHECK(bench.program.session.ready(), "a damaged push ended the connection");
	return passed;
}

// A share below one in a hundred has a digit more.
std::string percentOfOne(double part, double whole)
{
	char text[32];
	const double share = 100 * part / whole;
	std::snprintf(text, sizeof text, share < 1 ? "%.2f %%" : "%.1f %%", share);
	return text;
}

// To two digits that count.
std::string rounded(double value)
{
	const double unit = std::pow(10, std::floor(std::log10(value)) - 1);
	return number(std::uint64_t(std::llround(value / unit) * unit));
}

// How long until a byte is damaged, when so many go over the line in this time.
double betweenMs(const Badness& bad, double bytes, double milliseconds)
{
	return milliseconds / (1 - std::pow(1 - bad.likelihood, bytes));
}
} // namespace

void addDamage(Table& table)
{
	Silence reading(false), renewal(true);
	WIRE_CHECK(renewal.pushesGoOn(), "the pushes stopped with the renewal");
	// A round of the values, the larger of its two portions, and what one damaged reply
	// puts on the line beside them: a probe, and the portion once more.
	Count round, portion, again;
	{
		Bench good;
		const auto watching = good.watching();
		const auto begin = good.board->count();
		for (auto* until : {&portion, &round}) {
			WIRE_CHECK(watching->submit() && await([&] {
				           return watching->idle();
			           }),
			           "a portion did not come");
			*until = good.board->count() - begin;
		}
		WIRE_CHECK(good.program.session.lostAnswers() == 0, "a good line lost an answer");
		good.board->damageNextReply();
		const auto before = good.board->count();
		WIRE_CHECK(watching->cycle() && good.program.session.lostAnswers() == 1,
		           "a damaged reply was not asked for again");
		again = good.board->count() - before - round;
	}
	table.heading("50 values on a line that damages bytes");
	table.words("An order of size and no more: any change of the traffic moves every damage after "
	            "it. A false value would be one that came and is not what the device holds.");
	table.columns({"One byte in", "Values", "Bytes on the line", "Bytes damaged",
	               "Times the values came", "Times they did not", "Answers asked for again",
	               "Connections ended", "False values"},
	              2);
	for (const auto& bad : badnesses) {
		const auto read = readOver(bad);
		WIRE_CHECK(read.damaged != 0, "a bad line damaged nothing");
		table.row({bad.oneIn, "read", number(read.bytes), number(read.damaged), number(read.rounds),
		           number(read.breaks), number(read.lost), number(read.breaks),
		           number(read.falseValues)});
		const auto pushed = pushedOver(bad);
		table.row({bad.oneIn, "pushed", number(pushed.bytes), number(pushed.damaged),
		           number(pushed.came), number(pushed.sent - pushed.came), "0", "0",
		           number(pushed.falseValues)});
	}
	table.heading("What stands still after one damaged reply");
	table.words("Measured by the clock, in whole seconds, with the limits a program has that sets "
	            "none; the gap of the pushes by the device's own clock.");
	table.columns({"Damaged", "A reading stands still, s", "Pushed values stand still, s",
	               "Then the connection"},
	              1);
	const auto stood = reading.standstill(), behind = renewal.standstill();
	table.row({"the reply of the reading", stood, "", reading.connection()});
	table.row({"the reply of a lease's renewal before it", behind, "0", renewal.connection()});
	table.row({"a push, 10 a second", "0", seconds(gapMs()), "stays"});

	table.heading("What a lost answer costs, 50 values read");
	const double doubt = qt::SerialTransport::exchangeTimeoutMs(std::size_t(portion.toDevice) - 6,
	                                                            std::size_t(portion.fromDevice) - 6,
	                                                            std::uint32_t(tableBaud), 250);
	table.words("Reckoned for 115 200 baud from the likelihood and the bytes of a round, not from "
	            "the seed above. The answer is doubted after " +
	            milliseconds(doubt) + " ms, asked after and asked for again: " +
	            number(again.bytes()) + " bytes in " + number(again.exchanges) +
	            " exchanges. An answer lost three times in a row ends the connection.");
	table.columns({"One byte in", "Rounds of the values", "An answer lost every, s",
	               "The values late by, ms", "Share of the time without values",
	               "Three in a row, once in so many"},
	              2);
	for (const auto& bad : badnesses)
		for (const bool eachSecond : {false, true}) {
			const double good =
			    betweenMs(bad, double(round.bytes()), eachSecond ? 1000 : lineMs(round));
			const double late = doubt + lineMs(again);
			const double lost = 1 - std::pow(1 - bad.likelihood, double(portion.bytes()));
			table.row({bad.oneIn, eachSecond ? "one a second" : "one after the other",
			           seconds(good), milliseconds(late), percentOfOne(late, good + late),
			           rounded(1 / (lost * lost * lost))});
		}
	table.heading("The same for 50 values pushed, 10 times a second");
	table.words(
	    "Reckoned from a push and a renewal as they were counted. A lost push is gone, and "
	    "the next one comes. A lost renewal of the lease is asked for again like a reading, "
	    "long before the lease is over, and the pushes go on meanwhile.");
	table.columns({"One byte in", "Bytes of a push", "Bytes of a renewal", "Renewed every, s",
	               "A push is lost every, s", "A renewal is asked for again every, s"},
	              1);
	for (const auto& bad : badnesses) {
		const auto& counted = lease();
		table.row({bad.oneIn, number(counted.push.bytes()), number(counted.renewal.bytes()),
		           seconds(counted.everyMs()),
		           seconds(betweenMs(bad, double(counted.push.bytes()), 100)),
		           seconds(betweenMs(bad, double(counted.renewal.bytes()), counted.everyMs()))});
	}
}
} // namespace wire_cost
