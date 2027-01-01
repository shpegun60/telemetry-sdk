// Times, of a hundred each: the middle one, and what 95 and 99 of them stay under. MIT.
#include "Times.hpp"
#include "Table.hpp"

#include <integration/files/Client.hpp>
#include <integration/qt/DeviceListener.hpp>
#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace wire_cost {
namespace {
namespace cl = telemetry::client;
namespace files = telemetry::integration::files;
namespace ds = telemetry::descriptor;
constexpr int waitMs = 40000;

double milliseconds(const QElapsedTimer& since)
{
	return double(since.nsecsElapsed()) / 1e6;
}

class Measured {
public:
	void add(double value)
	{
		values_.push_back(value);
	}

	// The smallest value that this many of a hundred stay under.
	double of(int percent) const
	{
		if (values_.empty())
			return 0;
		auto sorted = values_;
		std::sort(sorted.begin(), sorted.end());
		const auto at = std::size_t(std::ceil(double(sorted.size()) * percent / 100)) - 1;
		return sorted[std::min(at, sorted.size() - 1)];
	}

	void print(const std::string& what, const std::string& note = {}) const
	{
		std::printf("| %s | %zu | %.1f | %.1f | %.1f | %s |\n", what.c_str(), values_.size(),
		            of(50), of(95), of(99), note.c_str());
		std::fflush(stdout);
	}

private:
	std::vector<double> values_;
};

class Times {
public:
	explicit Times(const TimesOptions& options) : options_(options)
	{}

	int run()
	{
		awaitWithoutSleeping();
		std::printf("| What | Times | Median, ms | 95 of 100, ms | 99 of 100, ms | |\n"
		            "| --- | ---: | ---: | ---: | ---: | --- |\n");
		const auto ids = openings();
		std::size_t before = 0;
		for (const std::size_t wanted : {10, 50, 300}) {
			const auto count = std::min(wanted, ids.size());
			if (count == before)
				break;
			before = count;
			values({ids.begin(), ids.begin() + std::ptrdiff_t(count)});
		}
		// Those beside them: as many as the device has, 300 at the most.
		const std::vector<std::uint32_t> beside(
		    ids.begin(), ids.begin() + std::ptrdiff_t(std::min<std::size_t>(300, ids.size())));
		requests({});
		if (!beside.empty())
			requests(beside);
		file();
		return 0;
	}

private:
	void connect()
	{
		WIRE_CHECK(program_.connect(options_.transport()),
		           "no connection: " + program_.session.lastError().toStdString());
	}

	// Quiet once nothing was on its way for a while: what the session reads by itself is in.
	void settle()
	{
		using Identity = qt::ConnectionSession::IdentityState;
		using Map = qt::ConnectionSession::ModbusMapState;
		QElapsedTimer quiet;
		quiet.start();
		WIRE_CHECK(await(
		               [&] {
			               if (program_.session.busy() ||
			                   program_.session.identityState() == Identity::Reading ||
			                   program_.session.modbusMapState() == Map::Reading)
				               quiet.restart();
			               return quiet.elapsed() >= 200 || !program_.session.ready();
		               },
		               120000) &&
		               program_.session.ready(),
		           "the connection went: " + program_.session.lastError().toStdString());
	}

	// The Fields of 4 bytes that hold one value, in the order of the description.
	std::vector<std::uint32_t> scalars() const
	{
		std::vector<std::uint32_t> ids;
		const auto storage = program_.session.storage();
		for (const auto& field : storage->schema.endpoints(ds::Category::Field)) {
			const auto* type = storage->schema.type(field.typeId);
			if (type && type->kind == telemetry::TypeKind::Scalar && type->wireBytes == 4)
				ids.push_back(field.id);
		}
		return ids;
	}

	// Leaves the last connection open, and says what its device has to watch.
	std::vector<std::uint32_t> openings()
	{
		Measured first;
		for (int i = 0; i < std::min(options_.times, 10); ++i) {
			if (i != 0) {
				settle();
				program_.session.disconnect();
			}
			QElapsedTimer since;
			since.start();
			connect();
			const auto ids = program_.session.storage()->schema.endpoints(ds::Category::Field);
			WIRE_CHECK(!ids.empty(), "the device has no Field");
			bool came = false;
			WIRE_CHECK(program_.session.readFieldValue(ids.front().id,
			                                           [&](const auto&) noexcept {
				                                           first.add(milliseconds(since));
				                                           came = true;
			                                           }),
			           "the first value was refused");
			WIRE_CHECK(await(
			               [&] {
				               return came;
			               },
			               waitMs),
			           "no first value came");
		}
		settle();
		const auto ids = scalars();
		first.print("From Connect to the first value",
		            "description of " + number(program_.session.descriptorTotal()) + " bytes, " +
		                number(ids.size()) + " Fields of one value of 4 bytes");
		return ids;
	}

	void values(std::vector<std::uint32_t> ids)
	{
		const auto words = number(ids.size()) + " values ";
		{
			Watching watching(program_, ids);
			Measured rounds;
			for (int i = 0; i < options_.times; ++i) {
				QElapsedTimer since;
				since.start();
				WIRE_CHECK(watching.cycle(), "a round of values was lost");
				rounds.add(milliseconds(since));
			}
			char rate[64];
			std::snprintf(rate, sizeof rate, "%.1f a second", 1000 / rounds.of(50));
			rounds.print(words + "read, one round", rate);
		}
		if (!program_.session.pushSupported())
			return;
		// As fast as the device can: each push begins when the one before is out.
		Watching watching(program_, ids);
		Measured apart;
		qint64 last = 0;
		watching.onPush = [&](qint64 arrivalNs) {
			if (last != 0)
				apart.add(double(arrivalNs - last) / 1e6);
			last = arrivalNs;
		};
		watching.subscribe(program_.session.pushCapability()->minPeriodMs);
		WIRE_CHECK(await(
		               [&] {
			               return watching.pushes() > std::uint64_t(options_.times);
		               },
		               options_.times * 2000),
		           "the pushes stopped");
		watching.onPush = {};
		char rate[64];
		std::snprintf(rate, sizeof rate, "%.1f a second, %zu of the values",
		              1000 / std::max(apart.of(50), 0.001), watching.pushed());
		apart.print(words + "pushed, from one to the next", rate);
		program_.session.stopWatching();
		settle();
	}

	// One request after the other, each pressed at another moment of the round beside it.
	template<class Ask>
	void request(const std::string& what, const std::vector<std::uint32_t>& beside, Ask&& ask)
	{
		Watching watching(program_, beside);
		Measured times;
		for (int i = 0; i < options_.times; ++i) {
			QElapsedTimer pause;
			pause.start();
			const auto goOn = [&] {
				if (!beside.empty() && watching.idle())
					WIRE_CHECK(!watching.lost() && watching.submit(), "a portion was lost");
			};
			(void)await(
			    [&] {
				    goOn();
				    return pause.elapsed() >= 5 + i * 7 % 50;
			    },
			    waitMs);
			QElapsedTimer since;
			since.start();
			bool over = false;
			ask([&](bool ok) noexcept {
				WIRE_CHECK(ok, what + " did not succeed");
				times.add(milliseconds(since));
				over = true;
			});
			WIRE_CHECK(await(
			               [&] {
				               if (!over)
					               goOn();
				               return over;
			               },
			               waitMs),
			           what + " came to no end");
			WIRE_CHECK(await(
			               [&] {
				               return watching.idle();
			               },
			               waitMs),
			           "a portion came to no end");
		}
		times.print(what +
		            (beside.empty() ? "" : ", beside " + number(beside.size()) + " values read"));
	}

	void requests(const std::vector<std::uint32_t>& beside)
	{
		const auto& session = program_.session;
		if (!options_.write.isEmpty()) {
			const auto field = session.endpoint(options_.write);
			WIRE_CHECK(field && field.writable(),
			           "no Field to write: " + options_.write.toStdString());
			// What it holds, written again: nothing of the device changes.
			QVariant held;
			bool read = false;
			field.read(&program_.session, [&](const auto& answer) {
				WIRE_CHECK(answer, "the value could not be read");
				held = answer.value();
				read = true;
			});
			WIRE_CHECK(await(
			               [&] {
				               return read;
			               },
			               waitMs),
			           "the value could not be read");
			request("A value written", beside, [&](auto done) {
				WIRE_CHECK(field.write(held,
				                       [done](const auto& result) noexcept {
					                       done(bool(result.operation));
				                       }),
				           "the write was refused");
			});
		}
		if (!options_.command.isEmpty()) {
			const auto command = session.endpoint(options_.command);
			WIRE_CHECK(command, "no Command " + options_.command.toStdString());
			request("A Command", beside, [&](auto done) {
				WIRE_CHECK(command.call([done](const auto& result) noexcept {
					done(bool(result.operation));
				}),
				           "the Command was refused");
			});
		}
	}

	resource::FileIndex indexOf(const QString& path) const
	{
		const auto at = program_.session.discoveredPaths().indexOf(path);
		WIRE_CHECK(at >= 0, "the device lists no " + path.toStdString());
		return resource::FileIndex(at);
	}

	template<class Run>
	void carried(const std::string& what, Run& run, cl::Status started, const QElapsedTimer& since,
	             std::uint64_t& bytes)
	{
		WIRE_CHECK(started == cl::Status::Ok, "the file was not begun");
		WIRE_CHECK(await(
		               [&] {
			               (void)run.poll();
			               return run.finished();
		               },
		               600000),
		           "the file came to no end");
		const double took = milliseconds(since);
		Measured once;
		once.add(took);
		char rate[64];
		std::snprintf(rate, sizeof rate, "%.1f KiB a second", double(bytes) / 1.024 / took);
		once.print(what + ", " + number(bytes) + " bytes", rate);
	}

	void file()
	{
		std::vector<std::byte> held;
		if (!options_.readFile.isEmpty()) {
			std::uint64_t bytes = 0;
			const auto sink = [&bytes](cl::Input piece) noexcept {
				bytes += piece.size();
				return true;
			};
			files::FileReader<qt::ConnectionSession, decltype(sink)> reader(program_.session, sink);
			QElapsedTimer since;
			since.start();
			carried("A file from the device", reader, reader.start(indexOf(options_.readFile)),
			        since, bytes);
			WIRE_CHECK(reader.state() == files::ReadState::Complete, "the file was not read");
		}
		if (!options_.writeFile.isEmpty()) {
			std::uint64_t bytes = watched::fileBytes;
			const std::vector<std::byte> given(watched::fileBytes, std::byte{0x55});
			files::FileWriter<qt::ConnectionSession> writer(program_.session);
			QElapsedTimer since;
			since.start();
			carried("A file to the device", writer,
			        writer.start(indexOf(options_.writeFile), given), since, bytes);
			WIRE_CHECK(writer.state() == files::WriteState::Complete,
			           "the file was not written: it takes 64 KiB, no more and no less");
		}
	}

	const TimesOptions options_;
	Program program_;
};
} // namespace

int measureTimes(const TimesOptions& options)
{
	return Times(options).run();
}

int serveDevice(quint16 port)
{
	const auto device = makeWatched(Line::Tcp);
	qt::DeviceListener listener(*device);
	// This computer's only: the protocol has no login.
	WIRE_CHECK(listener.listen(port), "no port: " + listener.errorString().toStdString());
	std::printf("serving 127.0.0.1:%u\n", unsigned(listener.port()));
	std::fflush(stdout);
	return QCoreApplication::exec();
}
} // namespace wire_cost
