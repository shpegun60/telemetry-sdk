/*
 * @file SerialWords.hpp
 * @brief What a serial connection says when it does not work.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * Private to qt_serial_transport. Each kind of failure in one sentence or two:
 * what happened, at its start and with the port in it, then what to do next.
 */
#ifndef TELEMETRY_INTEGRATION_QT_SERIAL_WORDS_HPP
#define TELEMETRY_INTEGRATION_QT_SERIAL_WORDS_HPP
#pragma once

#include "SerialPort.hpp"
#include <cstddef>

namespace telemetry::integration::qt {
struct SerialWords {
	// "115,200": grouped the same on every computer.
	static QString rate(qint32 baud);
	// open() was called and no port was given.
	static QString unnamed();
	static QString failure(const SerialProblem& problem, const QString& port, qint32 baud);
	// The port is open and nothing came back.
	static QString noAnswer(const QString& port, qint32 baud);
	// Something came back that is no Telemetry reply.
	static QString notTelemetry(const QString& port, qint32 baud);
	// A connected device stopped answering. The transport's own text for it is
	// this and " exchange timed out".
	static QString stoppedAnswering(const QString& port);
	// The same, found by a request that was not answered in its time.
	static QString fellSilent(const QString& port);
	// It answers, and the line lost the answer to one request each time: what was asked for.
	static QString losesAnswers(const QString& port, const QString& what);
	// It answered as a Telemetry device before, and now with something else.
	static QString wrongAnswer(const QString& port);
	// The port took only a part of a request.
	static QString notSent(const QString& port);
	static QString tooLarge(std::size_t frameBytes);
};
} // namespace telemetry::integration::qt
#endif
