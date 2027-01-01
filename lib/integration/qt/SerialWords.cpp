/*
 * @file SerialWords.cpp
 * @brief The words of a serial connection's failures.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 */
#include "SerialWords.hpp"
#include <QtCore/QLocale>

namespace telemetry::integration::qt {
QString SerialWords::rate(qint32 baud)
{
	return QLocale(QLocale::English, QLocale::UnitedStates).toString(baud);
}

QString SerialWords::unnamed()
{
	return QStringLiteral("No serial port is named.");
}

QString SerialWords::failure(const SerialProblem& problem, const QString& port, qint32 baud)
{
	switch (problem.fault) {
		case SerialFault::None:
			return {};
		case SerialFault::Absent:
			return QStringLiteral("There is no port %1 now. Is the device plugged in?").arg(port);
		case SerialFault::Taken:
			return QStringLiteral(
			           "%1 is in use by another program. Close it there, then connect again.")
			    .arg(port);
		case SerialFault::NotPermitted: {
			const auto group =
			    problem.detail.isEmpty() ? QStringLiteral("dialout") : problem.detail;
			return QStringLiteral("You may not open %1. Add yourself to the %2 group (sudo usermod "
			                      "-aG %2 $USER), then log out and in again.")
			    .arg(port, group);
		}
		case SerialFault::BadRate:
			return QStringLiteral("%1 does not work at %2 baud. Choose another baud rate.")
			    .arg(port, rate(baud));
		case SerialFault::Slow:
			return QStringLiteral("%1 is not opening: its driver does not answer. Unplug the "
			                      "device and plug it in again; a Bluetooth one must be on and "
			                      "near.")
			    .arg(port);
		case SerialFault::Failed:
			return QStringLiteral("%1 did not open: %2").arg(port, problem.detail);
		case SerialFault::Gone:
			return QStringLiteral(
			           "%1 is gone. Was the cable pulled out, or the device switched off?")
			    .arg(port);
		case SerialFault::Stopped:
			return QStringLiteral("%1 stopped working: %2").arg(port, problem.detail);
	}
	return {};
}

QString SerialWords::noAnswer(const QString& port, qint32 baud)
{
	return QStringLiteral("No answer on %1. Is the device running, and at %2 baud?")
	    .arg(port, rate(baud));
}

QString SerialWords::notTelemetry(const QString& port, qint32 baud)
{
	return QStringLiteral("Not a Telemetry device on %1: something answers, but not in the "
	                      "Telemetry protocol. Check the port and the baud rate (%2).")
	    .arg(port, rate(baud));
}

QString SerialWords::stoppedAnswering(const QString& port)
{
	return QStringLiteral("The device on %1 stopped answering:").arg(port);
}

QString SerialWords::fellSilent(const QString& port)
{
	return QStringLiteral("The device on %1 stopped answering. Connect again when it runs.")
	    .arg(port);
}

QString SerialWords::losesAnswers(const QString& port, const QString& what)
{
	return QStringLiteral("The line on %1 loses answers: %2 was asked for three times and did not "
	                      "arrive. A shorter or a shielded cable helps, or a lower baud rate.")
	    .arg(port, what);
}

QString SerialWords::wrongAnswer(const QString& port)
{
	return QStringLiteral("The device on %1 gave an answer that cannot be read. Connect again; if "
	                      "it stays so, restart the device.")
	    .arg(port);
}

QString SerialWords::notSent(const QString& port)
{
	return QStringLiteral("%1 stopped working: it did not take a whole request").arg(port);
}

QString SerialWords::tooLarge(std::size_t frameBytes)
{
	return QStringLiteral("The request or its reply is too large for a serial line (at most %1 "
	                      "bytes a frame)")
	    .arg(rate(qint32(frameBytes)));
}
} // namespace telemetry::integration::qt
