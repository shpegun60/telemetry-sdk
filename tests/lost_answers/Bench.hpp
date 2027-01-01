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

bool await(const std::function<bool()>& done, int milliseconds = 20000);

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
};

std::vector<Kind> readings();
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
};

// The checks, each with the lines they need.
void checkReadings();
void checkSilence();
void checkSlowGetters();
void checkChanges();
void checkLease();
} // namespace lost_answers
#endif
