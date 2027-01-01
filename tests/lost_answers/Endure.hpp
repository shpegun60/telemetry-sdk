// A device on a bad line, read for an hour: for a board, by hand, and for a moment in
// the check. MIT.
#ifndef TELEMETRY_TESTS_LOST_ANSWERS_ENDURE_HPP
#define TELEMETRY_TESTS_LOST_ANSWERS_ENDURE_HPP
#pragma once

#include <integration/qt/SessionTransport.hpp>
#include <functional>
#include <memory>

namespace lost_answers {
// What came of it.
struct Endured {
	quint64 readings = 0, rounds = 0, files = 0, pushes = 0;
	quint64 lost = 0;        // as the session counts
	quint64 leftOut = 0;     // numbers of line/TimesRead that never came: its answer was lost
	quint64 backwards = 0;   // numbers that came again or out of their order
	quint64 connections = 0; // that ended
	quint64 falseFiles = 0;  // that were not the same bytes as the first time

	bool good() const noexcept
	{
		return readings != 0 && files != 0 && pushes != 0 && connections == 0 && backwards == 0 &&
		       falseFiles == 0 && leftOut <= lost;
	}
};

// Reads line/TimesRead without a pause, and beside it rounds of every value of 4 bytes,
// the description as a file, and three values pushed. Says how it goes once a minute.
Endured
endure(const std::function<std::unique_ptr<telemetry::integration::qt::SessionTransport>()>& way,
       double seconds, bool says);
} // namespace lost_answers
#endif
