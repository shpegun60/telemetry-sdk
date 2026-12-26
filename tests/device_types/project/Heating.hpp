// A header of the program; "room/Limit" in a comment is nobody's use of it. MIT.
#ifndef TELEMETRY_TESTS_DEVICE_TYPES_PROJECT_HEATING_HPP
#define TELEMETRY_TESTS_DEVICE_TYPES_PROJECT_HEATING_HPP
#pragma once
#include <integration/qt/ConnectionSession.hpp>

void warmer(telemetry::integration::qt::ConnectionSession& session, QObject* window);
#endif
