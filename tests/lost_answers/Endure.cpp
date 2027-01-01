// A bad line for an hour. MIT.
#include "Endure.hpp"
#include "Bench.hpp"

#include <integration/files/Client.hpp>
#include <QtCore/QDateTime>
#include <algorithm>
#include <cstdio>
#include <random>

namespace lost_answers {
namespace {
namespace files = telemetry::integration::files;
namespace ds = telemetry::descriptor;

class Enduring {
public:
	Enduring(const std::function<std::unique_ptr<qt::SessionTransport>()>& way, double seconds,
	         bool says)
	    : way_(way), seconds_(seconds), says_(says)
	{}

	Endured run()
	{
		connect();
		since_.start();
		QElapsedTimer minute, file;
		minute.start();
		file.start();
		std::vector<std::byte> first;
		while (double(since_.elapsed()) / 1000 < seconds_) {
			// Nine readings of the one that counts, then a round of the others.
			for (int i = 0; i < 9; ++i)
				counted();
			round();
			if (file.elapsed() > 10000 || result_.files == 0) {
				const auto bytes = description();
				file.restart();
				if (first.empty())
					first = bytes;
				else if (!bytes.empty())
					result_.falseFiles += bytes != first;
			}
			if (says_ && minute.elapsed() >= 60000) {
				minute.restart();
				say();
			}
			if (!session_.ready())
				again();
		}
		if (says_)
			say();
		result_.lost += session_.lostAnswers();
		return result_;
	}

private:
	void connect()
	{
		// While the device is found out nothing is asked again, so a bad line may need more
		// than one try for it, and a slow one its time.
		const auto opened = [this] {
			return session_.connectTransport(way_()) &&
			       await(
			           [this] {
				           return (session_.ready() && !session_.busy()) ||
				                  !session_.lastError().isEmpty();
			           },
			           180000) &&
			       session_.ready();
		};
		if (!opened() && !opened() && !opened()) {
			std::fprintf(stderr, "No connection: %s\n", qUtf8Printable(session_.lastError()));
			std::exit(1);
		}
		counts_ = session_.endpoint(QStringLiteral("line/TimesRead")).id();
		if (!session_.endpoint(QStringLiteral("line/TimesRead"))) {
			std::fprintf(stderr, "The device has no line/TimesRead: it is not the image of a bad "
			                     "line\n");
			std::exit(1);
		}
		ids_.clear();
		const auto storage = session_.storage();
		for (const auto& field : storage->schema.endpoints(ds::Category::Field)) {
			const auto* type = storage->schema.type(field.typeId);
			if (type && type->kind == telemetry::TypeKind::Scalar && type->wireBytes == 4 &&
			    field.id != counts_ && ids_.size() < 32)
				ids_.push_back(field.id);
		}
		(void)await(
		    [this] {
			    return session_.pushSupported();
		    },
		    1000);
		if (session_.pushSupported() && !ids_.empty())
			(void)session_.watch(std::span(ids_).first(std::min<std::size_t>(3, ids_.size())),
			                     {.periodMs = 200, .leaseMs = 3000}, [this](const auto&, qint64) {
				                     ++result_.pushes;
			                     });
		else
			result_.pushes = 1; // a device without pushes: nothing to wait for
	}

	void again()
	{
		++result_.connections;
		result_.lost += session_.lostAnswers();
		std::printf("The connection ended: %s\n", qUtf8Printable(session_.lastError()));
		std::fflush(stdout);
		connect();
	}

	bool finish(const bool& over)
	{
		return await(
		    [&over] {
			    return over;
		    },
		    60000, Loop::Runs);
	}

	// Each reading of it is one more than the one before; what is left out was counted by
	// the device and never came here.
	void counted()
	{
		bool over = false;
		const auto submitted = session_.readFieldValue(counts_, [&](const auto& result) noexcept {
			over = true;
			if (!result.hasValue())
				return;
			const auto times = result.value.template get<std::uint32_t>().value;
			if (last_ != 0 && times <= last_)
				++result_.backwards;
			else if (last_ != 0)
				result_.leftOut += times - last_ - 1;
			last_ = times;
			++result_.readings;
		});
		if (submitted)
			(void)finish(over);
	}

	void round()
	{
		if (ids_.empty())
			return;
		bool over = false;
		const auto submitted = session_.readMany(ids_, [&](const auto& result) noexcept {
			over = true;
			result_.rounds += bool(result.operation);
		});
		if (submitted)
			(void)finish(over);
	}

	std::vector<std::byte> description()
	{
		std::vector<std::byte> bytes;
		const auto sink = [&bytes](cl::Input piece) noexcept {
			bytes.insert(bytes.end(), piece.begin(), piece.end());
			return true;
		};
		files::FileReader<qt::ConnectionSession, decltype(sink)> reader(session_, sink);
		if (reader.start(0) != cl::Status::Ok)
			return {};
		(void)await(
		    [&] {
			    (void)reader.poll();
			    return reader.finished();
		    },
		    120000, Loop::Runs);
		if (reader.state() != files::ReadState::Complete)
			return {};
		++result_.files;
		return bytes;
	}

	void say()
	{
		std::printf(
		    "%s  %.0f min: %llu readings of the count, %llu rounds of %zu values, %llu files, "
		    "%llu pushes; %llu answers lost, %llu numbers left out, %llu out of order, %llu "
		    "files that differ, %llu connections ended\n",
		    qUtf8Printable(QDateTime::currentDateTime().toString(QStringLiteral("hh:mm:ss"))),
		    double(since_.elapsed()) / 60000, qulonglong(result_.readings),
		    qulonglong(result_.rounds), ids_.size(), qulonglong(result_.files),
		    qulonglong(result_.pushes), qulonglong(result_.lost + session_.lostAnswers()),
		    qulonglong(result_.leftOut), qulonglong(result_.backwards),
		    qulonglong(result_.falseFiles), qulonglong(result_.connections));
		std::fflush(stdout);
	}

	const std::function<std::unique_ptr<qt::SessionTransport>()>& way_;
	const double seconds_;
	const bool says_;
	qt::ConnectionSession session_;
	QElapsedTimer since_;
	std::vector<std::uint32_t> ids_;
	std::uint32_t counts_ = 0, last_ = 0;
	Endured result_;
};
} // namespace

Endured endure(const std::function<std::unique_ptr<qt::SessionTransport>()>& way, double seconds,
               bool says)
{
	return Enduring(way, seconds, says).run();
}

// The program for the board, tried on a line in memory that loses one frame in some fifteen,
// and never the same reading three times, which would end the connection by right.
void checkEnduring()
{
	const auto line = makeSerialLine();
	// One frame as the device is found out, by its files, which costs that try; then from
	// the first reading of a value on.
	line->play({[open = false, found = 0, left = 10u,
	             random = std::minstd_rand{7}](const Frame& f) mutable {
		            open = open || f.operation != 0;
		            if (!open)
			            return ++found == 5 ? Fate::Lost : Fate::Passes;
		            if (--left != 0)
			            return Fate::Passes;
		            left = 10 + unsigned(random() % 11);
		            return Fate::Lost;
	            },
	            {}});
	const auto result = endure(
	    [&line] {
		    return line->transport();
	    },
	    12, false);
	const auto what = std::to_string(result.readings) + " readings, " +
	                  std::to_string(result.lost) + " lost, " + std::to_string(result.leftOut) +
	                  " left out, " + std::to_string(result.backwards) + " out of order, " +
	                  std::to_string(result.connections) + " connections ended, " +
	                  std::to_string(result.files) + " files";
	CHECK(result.good(), what);
	CHECK(result.lost > 5 && result.leftOut > 0, what + ": the line was too good");
}
} // namespace lost_answers
