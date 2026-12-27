// What both halves of the serial port's check share. MIT.
#ifndef TELEMETRY_TESTS_SERIAL_PORT_CHECKS_HPP
#define TELEMETRY_TESTS_SERIAL_PORT_CHECKS_HPP
#pragma once

#include "FakePort.hpp"
#include <integration/qt/SerialLink.hpp>
#include <integration/qt/SerialTransport.hpp>
#include <functional>

void check(bool right, const QString& what);
bool await(const std::function<bool()>& done, int milliseconds = 5000);

inline void use(telemetry::integration::qt::SerialTransport& transport, const fake::Driver& driver,
                int openLimit = telemetry::integration::qt::SerialLink::openLimitMs)
{
	telemetry::integration::qt::SerialSeam::link(transport).setPorts(
	    [driver] {
		    return std::make_unique<fake::Port>(driver);
	    },
	    openLimit);
}

// Programs that end while their port is in use, each a process of its own.
void programsThatEnd(const QString& self);
int endingProgram(int& argc, char** argv);
#endif
