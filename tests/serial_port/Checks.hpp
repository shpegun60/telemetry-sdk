// What the parts of the serial port's check share: counting and waiting. MIT.
#ifndef TELEMETRY_TESTS_SERIAL_PORT_CHECKS_HPP
#define TELEMETRY_TESTS_SERIAL_PORT_CHECKS_HPP
#pragma once

#include "FakePort.hpp"
#include <integration/qt/SerialLink.hpp>
#include <integration/qt/SerialTransport.hpp>
#include <functional>
#include <string_view>

namespace qt = telemetry::integration::qt;

class Tally {
public:
	class Outcome {
	public:
		Outcome(Tally& tally, bool right) : tally_(tally), right_(right)
		{}

		// What was checked, printed at once; true when right. Written after the
		// condition, it is read after it: the words may tell what came of it.
		bool says(const QString& what) const;

	private:
		Tally& tally_;
		const bool right_;
	};

	[[nodiscard]] Outcome operator()(bool right)
	{
		return {*this, right};
	}

	unsigned passed = 0, failed = 0;
};

extern Tally tally;
void check(bool right, const QString& what);
bool await(const std::function<bool()>& done, int milliseconds = 10000);
void settle(int milliseconds);
// The one for this system: a port as Windows names it, or as the others do.
QString ownNamed(const char* onWindows, const char* elsewhere);

inline void use(qt::SerialTransport& transport, const fake::Driver& driver,
                int openLimit = qt::SerialLink::openLimitMs)
{
	qt::SerialSeam::link(transport).setPorts(
	    [driver] {
		    return std::make_unique<fake::Port>(driver);
	    },
	    openLimit);
}

// Programs that end while their port is in use, each a process of its own.
void programsThatEnd(const QString& self);
int endingProgram(int& argc, char** argv);
// One that has the SDK in a library, and unloads that before it ends.
void programsThatUnload(const QString& self);
int unloadingProgram(int& argc, char** argv);
// Programs that end with such a library in them while its drivers come back.
void programsWithLibrary(const QString& self);
int programWithLibrary(int& argc, char** argv);
// Before anything else in a program that std::exit() ends while a driver is stuck:
// when the program goes, the driver comes back, and then no thread may post
// anything to this one. The process ends with 5 if one does.
void postsNothingAtExit(std::function<void()> driverComesBack);

void checkNames(Tally& check);
void checkLooking(Tally& check);
// The program that ends while it looks for the ports. The driver answers "quick",
// or "answered" just after the end, or never, "silent", or "then", while the
// program goes; with "exit" std::exit() ends it. Started by checkLooking() as a process of its own.
int endWhileLooking(int& argc, char** argv, std::string_view driver);
void checkFramer(Tally& check);
void checkLink(Tally& check);
#ifdef Q_OS_LINUX
void checkPseudoTerminal(Tally& check);
#endif
#endif
