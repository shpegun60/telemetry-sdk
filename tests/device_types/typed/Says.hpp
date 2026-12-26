// What a part of a program knows of the types: the sets it sees, and why a connection
// of it may not begin. MIT.
#ifndef TELEMETRY_TESTS_DEVICE_TYPES_SAYS_HPP
#define TELEMETRY_TESTS_DEVICE_TYPES_SAYS_HPP
#pragma once
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/DeviceTypes.hpp>
#include <cstdio>

static inline void say(const char* who)
{
	namespace qt = telemetry::integration::qt;
	std::printf("%s |", who);
	for (const auto& set : qt::deviceTypes())
		std::printf(" %s %d", qUtf8Printable(set.name), int(set.descriptor.size()));
	qt::ConnectionSession session;
	const bool begins = session.connectTcpReference(QStringLiteral("127.0.0.1"), 1);
	std::printf(" | %s\n", begins ? "begins" : qUtf8Printable(session.lastError()));
}
#endif
