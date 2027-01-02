// A program connected to a device over a line of these checks. MIT.
#ifndef TELEMETRY_TESTS_LOST_ANSWERS_BENCH_HPP
#define TELEMETRY_TESTS_LOST_ANSWERS_BENCH_HPP
#pragma once

#include "Line.hpp"
#include <integration/qt/ConnectionSession.hpp>
#include <QtCore/QElapsedTimer>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lost_answers {
namespace qt = telemetry::integration::qt;
namespace cl = telemetry::client;

// Counts, and says what was expected where it was not.
void check(bool ok, const char* file, int line, const std::string& what);
#define CHECK(ok, what) ::lost_answers::check(bool(ok), __FILE__, __LINE__, what)
unsigned checks() noexcept;
unsigned failures() noexcept;

// Sleeps between two turns, for most of what is waited for here takes its time; where
// one answer follows another it does not, or each would lie until it wakes.
enum class Loop {
	Sleeps,
	Runs
};
bool await(const std::function<bool()>& done, int milliseconds = 20000, Loop loop = Loop::Sleeps);

// How a request ended.
struct Ended {
	bool over = false, good = false;
	cl::Status status = cl::Status::Ok;
	qint64 tookMs = 0;
};

// A reading, or something that changes the device, each with its name and the
// count that the device keeps of it.
struct Kind {
	const char* name;
	std::function<cl::Submission(qt::ConnectionSession&, std::uint32_t limitMs,
	                             std::function<void(bool, cl::Status)>)>
	    send;
	std::function<unsigned(const Done&)> done;
	unsigned eachTime = 1;
	// Whether its answer has a number.
	bool numbered = true;
	// What a person reads when it is lost for good.
	const char* inWords = "a value";
};

// Of the Encoded protocol: a Field, ReadMany, a Batch.
std::vector<Kind> readings();
// Of files: their list, a size, a piece.
std::vector<Kind> fileReadings();
std::vector<Kind> changes();

class Bench {
public:
	explicit Bench(std::unique_ptr<Line> over = makeSerialLine());
	// From here on, on a connection where nothing is left of the opening.
	void play(Script script);
	std::shared_ptr<Ended> ask(const Kind& kind, std::uint32_t limitMs = 30000);
	// The same, to its end.
	Ended asked(const Kind& kind, std::uint32_t limitMs = 30000);

	std::unique_ptr<Line> line;
	qt::ConnectionSession session;
	// How often answerLost() was heard.
	quint64 told = 0;
};

// The checks, each with the lines they need.
void checkReading(const Kind& kind);
void checkRates();
void checkFiles();
void checkSilence();
void checkSlowGetters();
void checkChanges();
void checkLease();
void checkEnduring();
void checkRetries();
} // namespace lost_answers
#endif
