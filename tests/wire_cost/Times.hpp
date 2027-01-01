// The same scenarios by the clock, against a device that is really there. By hand,
// never in a check: README.md. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_TIMES_HPP
#define TELEMETRY_TESTS_WIRE_COST_TIMES_HPP
#pragma once

#include "Program.hpp"
#include <QtCore/QStringList>

namespace wire_cost {
struct TimesOptions {
	std::function<std::unique_ptr<qt::SessionTransport>()> transport;
	int times = 100;
	// What may be written, called and carried, by path; nothing of a device is touched
	// that was not named. A value is written as it was read.
	QString write, command, readFile, writeFile;
};

int measureTimes(const TimesOptions& options);
// The watched device behind a TCP port of this computer, until it is stopped.
int serveDevice(quint16 port);
} // namespace wire_cost
#endif
