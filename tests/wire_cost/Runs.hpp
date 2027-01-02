// Values by the ten, the fifty and the three hundred against a board that holds an image of
// examples/nucleo_h7s3l8/measure: polled, pushed and by Modbus RTU, each for so many seconds,
// with what the board's own meters say of it. By hand, never in a check but on a board that is not
// there: README.md. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_RUNS_HPP
#define TELEMETRY_TESTS_WIRE_COST_RUNS_HPP
#pragma once

#include <QtCore/QList>
#include <QtCore/QString>

namespace wire_cost {
struct RunsOptions {
	QString port;
	double seconds = 30; // each
	QList<int> bauds{115200, 921600};
};

// 0 when every run came to its end and no value was under another's name.
int measureRuns(const RunsOptions& options);
} // namespace wire_cost
#endif
