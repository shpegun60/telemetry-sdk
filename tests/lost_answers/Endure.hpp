// A device on a bad line, read for an hour: for a board, by hand, and for a moment in
// the check. MIT.
#ifndef TELEMETRY_TESTS_LOST_ANSWERS_ENDURE_HPP
#define TELEMETRY_TESTS_LOST_ANSWERS_ENDURE_HPP
#pragma once

#include <integration/qt/SessionTransport.hpp>
#include <functional>
#include <memory>
#include <string>

namespace lost_answers {
// What came of it, all of it held against the device's own word.
struct Endured {
	quint64 readings = 0, late = 0; // of line/TimesRead; late: its getter took its time
	quint64 rounds = 0, pushes = 0, values = 0, files = 0;
	bool pushing = false;    // the device has pushes, and they came all the while
	quint64 lost = 0;        // as the session counts: each was asked for again
	quint64 damaged = 0;     // bytes, as the device counts: a loss has one of these at least
	quint64 leftOut = 0;     // numbers of line/TimesRead that never came
	quint64 old = 0;         // a count that was not above the last one of that Field
	quint64 misplaced = 0;   // a value of another Field, or none
	quint64 falseFiles = 0;  // not byte for byte what the connection began with
	quint64 connections = 0; // that ended

	// What is not as it should be, in words; empty when all is.
	std::string wrong() const;
};

// Reads line/TimesRead without a pause, and beside it the places (board/Places.hpp) with
// ReadMany, a Batch and one by one, in another order each time, the description as a
// file, and twelve places pushed. Says how it goes once a minute.
Endured
endure(const std::function<std::unique_ptr<telemetry::integration::qt::SessionTransport>()>& way,
       qint32 baud, double seconds, bool says);
} // namespace lost_answers
#endif
