// The scenarios that are counts: values watched, one request alone and beside them,
// a file each way, and the opening of a device. MIT.
#include "Program.hpp"
#include "Table.hpp"

#include <integration/files/Client.hpp>
#include <algorithm>
#include <cstdio>
#include <utility>

namespace wire_cost {
namespace {
namespace cl = telemetry::client;
namespace files = telemetry::integration::files;
constexpr std::uint32_t periodMs = 100;

const char* name(Line line)
{
	return line == Line::Serial ? "serial" : "TCP";
}

std::unique_ptr<Board> boardOf(Line line, std::unique_ptr<Device> device)
{
	if (line == Line::Serial)
		return makeSerialBoard(std::move(device));
	return makeTcpBoard(std::move(device));
}

// A program connected to the watched device, with nothing left of the opening.
struct Connected {
	explicit Connected(Line line) : board(boardOf(line, makeWatched(line)))
	{
		WIRE_CHECK(program.connect(board->transport()),
		           "no connection: " + program.session.lastError().toStdString());
		WIRE_CHECK(program.settle(*board), "the connection went");
		(void)board->exchanges();
	}

	std::unique_ptr<Board> board;
	Program program;
};

// One round of the values: a push where there is one, and every portion of the rest.
Count round(Board& board, Watching& watching)
{
	const auto before = board.count();
	if (watching.pushed() != 0) {
		const auto pushes = watching.pushes();
		board.pass(periodMs);
		WIRE_CHECK(await([&] {
			           return watching.pushes() == pushes + 1;
		           }),
		           "no push came");
	}
	WIRE_CHECK(watching.cycle(), "a round of values was lost");
	return board.count() - before;
}

std::string timeCell(Line line, const Count& count)
{
	return line == Line::Serial ? milliseconds(lineMs(count)) : "";
}

std::string timesASecond(double milliseconds)
{
	char text[32];
	std::snprintf(text, sizeof text, "%.1f", 1000 / milliseconds);
	return text;
}

// A request or several, one after the other, each from the owner's loop once the one
// before is answered.
using Step = std::function<cl::Submission(std::function<void(bool)>)>;

struct Press {
	std::string name;
	std::vector<Step> steps;
};

std::vector<Press> presses(Program& program)
{
	const auto setpoint = program.session.endpoint(QStringLiteral("Motor/Setpoint"));
	const auto start = program.session.endpoint(QStringLiteral("Motor/Start"));
	WIRE_CHECK(setpoint && start, "the device has no Motor");
	std::vector<std::uint32_t> levels;
	for (std::size_t i = 0; i < watched::steps; ++i)
		levels.push_back(
		    program.idOf(QStringLiteral("Steps/Level%1").arg(i, 2, 10, QLatin1Char('0'))));
	const auto answered = [](std::function<void(bool)> done) {
		return [done = std::move(done)](const auto& result) noexcept {
			done(bool(result.operation));
		};
	};
	return {{"A value written and read back",
	         {[setpoint, answered](std::function<void(bool)> done) {
		          return setpoint.write(QVariant(1.5f), answered(std::move(done)));
	          },
	          [setpoint, answered](std::function<void(bool)> done) {
		          return setpoint.read(answered(std::move(done)));
	          }}},
	        {"A Command", {[start, answered](std::function<void(bool)> done) {
		         return start.call(answered(std::move(done)));
	         }}},
	        {"A Batch of 20 writes", {[&program, levels, answered](std::function<void(bool)> done) {
		         static constexpr std::array<std::byte, 4> one{std::byte{0}, std::byte{0},
		                                                       std::byte{0x80}, std::byte{0x3f}};
		         std::vector<qt::ConnectionSession::BatchRequest> requests;
		         for (const auto id : levels)
			         requests.push_back({cl::Operation::FieldWrite, id, one});
		         return program.session.batch(requests, answered(std::move(done)));
	         }}}};
}

// From the press to the last answer, everything on the line. Beside values it is
// pressed at the worst moment: a push, or the request of a portion, has just gone.
Count pressed(Connected& on, const Press& press, Watching* beside)
{
	if (beside)
		(void)round(*on.board, *beside);
	const auto before = on.board->count();
	if (beside && beside->pushed() != 0)
		on.board->pass(periodMs);
	const bool polls = beside && beside->portions() != 0;
	if (polls)
		WIRE_CHECK(beside->submit(), "a portion was refused");
	Count after;
	std::size_t step = 0;
	bool waiting = false, over = false;
	WIRE_CHECK(await([&] {
		           // The Watchlist goes on, portion after portion.
		           if (polls && !over && beside->idle())
			           WIRE_CHECK(beside->submit(), "a portion was refused");
		           if (!waiting && !over) {
			           waiting = true;
			           WIRE_CHECK(press.steps[step]([&](bool ok) {
				           WIRE_CHECK(ok, press.name + " did not succeed");
				           waiting = false;
				           over = ++step == press.steps.size();
				           after = on.board->count();
			           }),
			                      press.name + " was refused");
		           }
		           return over;
	           }),
	           press.name + " came to no end");
	if (polls)
		WIRE_CHECK(await([&] {
			           return beside->idle();
		           }),
		           "a portion came to no end");
	return after - before;
}

// The places of the watched device's own files behind the telemetry's five.
constexpr resource::FileIndex readIndex = 5, writeIndex = 6;

struct Transfer {
	Count count;
	std::uint64_t rounds = 0; // of the values beside it
};

// One file whole, its requests taking turns with the portions of the values.
template<class Run>
Transfer transferred(Connected& on, Watching* beside, Run& run, cl::Status started)
{
	WIRE_CHECK(started == cl::Status::Ok, "the file was not begun");
	const bool polls = beside && beside->portions() != 0;
	const auto values = beside ? beside->values() : 0;
	Transfer result;
	WIRE_CHECK(await(
	               [&] {
		               if (run.finished())
			               return true;
		               if (polls && beside->idle())
			               WIRE_CHECK(beside->submit(), "a portion was refused");
		               (void)run.poll();
		               return run.finished();
	               },
	               120000),
	           "the file came to no end");
	if (polls)
		WIRE_CHECK(await([&] {
			           return beside->idle();
		           }),
		           "a portion came to no end");
	result.count = on.board->count();
	if (beside)
		result.rounds = (beside->values() - values) / (beside->polled() + beside->pushed());
	return result;
}

Transfer fileRead(Connected& on, Watching* beside)
{
	std::size_t bytes = 0;
	const auto sink = [&bytes](cl::Input piece) noexcept {
		bytes += piece.size();
		return true;
	};
	files::FileReader<qt::ConnectionSession, decltype(sink)> reader(on.program.session, sink);
	const auto before = on.board->count();
	auto result = transferred(on, beside, reader, reader.start(readIndex));
	result.count = result.count - before;
	WIRE_CHECK(reader.state() == files::ReadState::Complete && bytes == watched::fileBytes,
	           "the file was not read whole");
	return result;
}

Transfer fileWritten(Connected& on, Watching* beside)
{
	std::vector<std::byte> bytes(watched::fileBytes);
	std::mt19937_64 random(1);
	for (auto& byte : bytes)
		byte = std::byte(random() & 0xff);
	files::FileWriter<qt::ConnectionSession> writer(on.program.session);
	const auto before = on.board->count();
	auto result = transferred(on, beside, writer, writer.start(writeIndex, bytes));
	result.count = result.count - before;
	WIRE_CHECK(writer.state() == files::WriteState::Complete, "the file was not written whole");
	return result;
}

// What an opening is made of.
struct Parts {
	Count listing, description, offers, identity, map, value;
};

void add(Count& to, const Exchange& exchange)
{
	to.toDevice += exchange.toDevice;
	to.fromDevice += exchange.fromDevice;
	++to.exchanges;
}

Parts partsOf(const std::vector<Exchange>& exchanges, bool modbusMap)
{
	// The device's list: description, session, ReadMany, Batch, pushes, then the map
	// where there is one, then the identity.
	const std::uint32_t map = modbusMap ? 5 : 0, identity = modbusMap ? 6 : 5;
	Parts parts;
	for (const auto& exchange : exchanges) {
		using Kind = Exchange::Kind;
		if (exchange.kind == Kind::Values)
			add(parts.value, exchange);
		else if (exchange.kind == Kind::List || exchange.kind == Kind::Stat)
			add(parts.listing, exchange);
		else if (exchange.file == 0)
			add(parts.description, exchange);
		else if (exchange.file == identity)
			add(parts.identity, exchange);
		else if (map != 0 && exchange.file == map)
			add(parts.map, exchange);
		else
			add(parts.offers, exchange);
	}
	return parts;
}

struct Opening {
	Count first, whole;
	Parts parts;
	std::size_t description = 0;
};

// From Connect to the first value, which is asked for in the slot that hears of the
// session being ready; then until the session has read all it reads by itself.
Opening opened(Program& program, Board& board, bool modbusMap)
{
	(void)board.exchanges();
	const auto before = board.count();
	Opening result;
	bool asked = false, came = false;
	const auto hears = QObject::connect(
	    &program.session, &qt::ConnectionSession::stateChanged, &program.session, [&] {
		    if (asked || !program.session.ready())
			    return;
		    asked = true;
		    const auto submitted = program.session.readFieldValue(
		        program.idOf(QStringLiteral("Device/Group00/Value00")),
		        [&](const auto& value) noexcept {
			        WIRE_CHECK(value.hasValue(), "the first value did not come");
			        came = true;
			        result.first = board.count() - before;
		        });
		    WIRE_CHECK(submitted, "the first value was refused");
	    });
	WIRE_CHECK(program.connect(board.transport()),
	           "no connection: " + program.session.lastError().toStdString());
	WIRE_CHECK(await([&] {
		           return came;
	           }),
	           "no first value came");
	QObject::disconnect(hears);
	WIRE_CHECK(program.settle(board), "the connection went");
	using Map = qt::ConnectionSession::ModbusMapState;
	WIRE_CHECK(program.session.identityState() == qt::ConnectionSession::IdentityState::Known &&
	               program.session.pushSupported() &&
	               (program.session.modbusMapState() == Map::Known) == modbusMap,
	           "the opening left something unread");
	result.whole = board.count() - before;
	result.parts = partsOf(board.exchanges(), modbusMap);
	result.description = board.descriptorBytes();
	return result;
}
} // namespace

void addWatching(Table& table, Line line)
{
	const bool serial = line == Line::Serial;
	table.heading(serial ? "Values watched, serial line" : "Values watched, TCP");
	if (serial)
		table.columns({"Values", "Each is", "They come", "Bytes to the device", "Bytes from it",
		               "Exchanges", "Pushes", "Share that is values", "Reckoned ms",
		               "Times a second"},
		              3);
	else
		table.columns({"Values", "Each is", "They come", "Bytes to the device", "Bytes from it",
		               "Exchanges", "Pushes", "Share that is values"},
		              3);
	Connected on(line);
	const auto add = [&](std::size_t values, const char* of, const std::string& how,
	                     const Count& count) {
		const auto share = percent(double(values * sizeof(float)), double(count.bytes()));
		if (serial)
			table.row({number(values), of, how, number(count.toDevice), number(count.fromDevice),
			           number(count.exchanges), number(count.pushes), share, timeCell(line, count),
			           timesASecond(lineMs(count))});
		else
			table.row({number(values), of, how, number(count.toDevice), number(count.fromDevice),
			           number(count.exchanges), number(count.pushes), share});
	};
	const std::pair<Of, const char*> kinds[]{{Of::Scalars, "a Field"},
	                                         {Of::Members, "a member of a struct of 16"},
	                                         {Of::Elements, "an element of `float[1024]`"}};
	for (const auto& [of, words] : kinds) {
		for (const std::size_t values : {10, 50, 300}) {
			Watching watching(on.program, of, values);
			if (of == Of::Elements && serial) {
				// The Field is read whole or not at all, and no frame holds it.
				const auto before = on.board->count();
				WIRE_CHECK(!watching.cycle() && on.program.session.ready() &&
				               on.board->count().bytes() == before.bytes(),
				           "a Field of 4,096 bytes went over the serial line");
				continue;
			}
			add(values, words, "read", round(*on.board, watching));
			WIRE_CHECK(watching.values() == values && watching.falseValues() == 0,
			           "not every value came as it is");
		}
		if (of != Of::Scalars)
			continue;
		for (const std::size_t values : {10, 50, 300}) {
			Watching watching(on.program, of, values);
			watching.subscribe(periodMs);
			WIRE_CHECK(on.program.settle(*on.board), "the connection went");
			const auto before = watching.values();
			const auto count = round(*on.board, watching);
			add(values, words,
			    watching.polled() == 0
			        ? "pushed"
			        : number(watching.pushed()) + " pushed, " + number(watching.polled()) + " read",
			    count);
			WIRE_CHECK(watching.values() - before == values && watching.falseValues() == 0,
			           "not every value came as it is");
		}
		WIRE_CHECK(on.program.settle(*on.board), "the connection went");
	}
	// A push names whole scalar Fields: neither a struct nor an array is taken.
	for (const char* path : {"Blocks/Block00", "Scope/Wave"}) {
		const auto id = on.program.idOf(QLatin1String(path));
		const bool asked = on.program.session.watch({&id, 1}, {}, [](const auto&, qint64) {
		});
		WIRE_CHECK(asked && await([&] {
			           return on.program.session.watchState() ==
			                  qt::ConnectionSession::WatchState::Refused;
		           }),
		           "the device pushes a Field that is no scalar");
	}
	table.words(std::string("Not possible today: a member or an element pushed, for a push "
	                        "carries whole scalar Fields") +
	            (serial ? "; and an element of the array at all, for its Field has 4 096 bytes and "
	                      "a frame of this line takes a value of 2 016."
	                    : "."));
}

void addRequests(Table& table)
{
	table.heading("One request, alone and beside 300 values");
	table.columns({"Request", "Beside it", "Line", "Bytes to the device", "Bytes from it",
	               "Exchanges", "Pushes", "Reckoned ms"},
	              3);
	for (const auto line : {Line::Serial, Line::Tcp}) {
		Connected on(line);
		const auto add = [&](const Press& press, const char* beside, const Count& count) {
			table.row({press.name, beside, name(line), number(count.toDevice),
			           number(count.fromDevice), number(count.exchanges), number(count.pushes),
			           timeCell(line, count)});
		};
		for (const auto& press : presses(on.program)) {
			add(press, "nothing", pressed(on, press, nullptr));
			{
				Watching read(on.program, Of::Scalars, 300);
				add(press, "300 values read", pressed(on, press, &read));
			}
			{
				Watching pushed(on.program, Of::Scalars, 300);
				pushed.subscribe(periodMs);
				WIRE_CHECK(on.program.settle(*on.board), "the connection went");
				add(press, pushed.polled() == 0 ? "300 pushed" : "167 pushed, 133 read",
				    pressed(on, press, &pushed));
			}
			WIRE_CHECK(on.program.settle(*on.board), "the connection went");
		}
	}
	table.heading("What a subscription costs beside its pushes");
	table.words("Written once to begin it, and the same again each time half of its lease is over "
	            "(5 s of 10 s, unless the program says otherwise).");
	table.columns({"Values", "Line", "Bytes to the device", "Bytes from it", "Reckoned ms"}, 2);
	for (const auto line : {Line::Serial, Line::Tcp}) {
		Connected on(line);
		for (const std::size_t values : {10, 50, 300}) {
			// The end of the one before is written too.
			WIRE_CHECK(on.program.settle(*on.board), "the connection went");
			(void)on.board->exchanges();
			Watching watching(on.program, Of::Scalars, values);
			const auto before = on.board->count();
			// One lease is the shortest there may be, and is renewed while this waits.
			const bool renewed = line == Line::Serial && values == 50;
			watching.subscribe(periodMs, renewed ? 3000 : 60000);
			WIRE_CHECK(await([&] {
				           return (on.board->count() - before).exchanges == (renewed ? 2 : 1);
			           }),
			           "the subscription was not written, or its lease not renewed");
			const auto begun = on.board->exchanges();
			for (const auto& write : begun)
				WIRE_CHECK(write.kind == Exchange::Kind::Write &&
				               write.toDevice == begun[0].toDevice &&
				               write.fromDevice == begun[0].fromDevice,
				           "a renewal is the WRITE of the subscription again");
			const Count count{begun[0].toDevice, begun[0].fromDevice, 1, 0};
			table.row({number(watching.pushed()), name(line), number(count.toDevice),
			           number(count.fromDevice), timeCell(line, count)});
		}
	}
}

void addFiles(Table& table)
{
	table.heading("A file of 64 KiB");
	table.columns({"Way", "Beside it", "Line", "Bytes to the device", "Bytes from it", "Exchanges",
	               "Pushes", "Share that is the file", "Times the values came", "Reckoned ms"},
	              3);
	for (const auto line : {Line::Serial, Line::Tcp}) {
		Connected on(line);
		const auto add = [&](const char* way, const char* beside, const Transfer& transfer) {
			const auto& count = transfer.count;
			table.row({way, beside, name(line), number(count.toDevice), number(count.fromDevice),
			           number(count.exchanges), number(count.pushes),
			           percent(double(watched::fileBytes), double(count.bytes())),
			           number(transfer.rounds), timeCell(line, count)});
		};
		const std::pair<const char*, Transfer (*)(Connected&, Watching*)> ways[]{
		    {"from the device", fileRead}, {"to the device", fileWritten}};
		for (const auto& [way, run] : ways) {
			WIRE_CHECK(on.program.settle(*on.board), "the connection went");
			add(way, "nothing", run(on, nullptr));
			{
				Watching read(on.program, Of::Scalars, 50);
				add(way, "50 values read, in turn with it", run(on, &read));
			}
			if (line != Line::Serial)
				continue;
			// How many pushes fall into it is a question of time: that of the line.
			Watching pushed(on.program, Of::Scalars, 50);
			pushed.subscribe(periodMs);
			WIRE_CHECK(on.program.settle(*on.board), "the connection went");
			on.board->passWithTheLine(tableBaud, exchangeMs);
			const auto transfer = run(on, &pushed);
			on.board->passWithTheLine(0, 0);
			add(way, "50 values pushed, 10 times a second", transfer);
		}
		WIRE_CHECK(on.program.settle(*on.board), "the connection went");
	}
}

void addOpening(Table& table)
{
	table.heading("From Connect to the first value");
	table.columns({"Fields", "Modbus map", "Line", "Description, bytes", "Bytes to the first value",
	               "Exchanges to it", "Reckoned ms to it", "Bytes until all is read",
	               "Exchanges until then", "Reckoned ms until then"},
	              3);

	struct Made {
		const char* fields;
		bool map;
		Line line;
		Opening opening;
	};

	std::vector<Made> all;
	for (const auto line : {Line::Serial, Line::Tcp})
		for (const bool thousand : {false, true})
			for (const bool map : {false, true}) {
				const auto board =
				    boardOf(line, thousand ? makeThousand(line, map) : makeHundred(line, map));
				Program program;
				const auto first = opened(program, *board, map);
				// The same program, the same device, once more.
				program.session.disconnect();
				const auto again = opened(program, *board, map);
				WIRE_CHECK(first.whole.bytes() == again.whole.bytes() &&
				               first.first.bytes() == again.first.bytes(),
				           "a known device costs another number of bytes: say so in the table");
				all.push_back({thousand ? "1 000" : "100", map, line, first});
				table.row({all.back().fields, map ? "yes" : "no", name(line),
				           number(first.description), number(first.first.bytes()),
				           number(first.first.exchanges), timeCell(line, first.first),
				           number(first.whole.bytes()), number(first.whole.exchanges),
				           timeCell(line, first.whole)});
			}
	table.words("A device the program has seen before costs the same: every row was counted for "
	            "the first connection and for the second, and the two are equal.");
	table.heading("What the opening is made of");
	table.columns({"Fields", "Modbus map", "Line", "The list of files and their sizes",
	               "The description", "The session and what the device offers", "The identity",
	               "The map", "The value"},
	              3);
	for (const auto& made : all) {
		const auto cell = [](const Count& count) {
			return number(count.bytes()) + " in " + number(count.exchanges);
		};
		const auto& parts = made.opening.parts;
		table.row({made.fields, made.map ? "yes" : "no", name(made.line), cell(parts.listing),
		           cell(parts.description), cell(parts.offers), cell(parts.identity),
		           made.map ? cell(parts.map) : "", cell(parts.value)});
	}
}
} // namespace wire_cost
