// What does not compile, each in a file of its own beside this one; `// here` marks the
// line the compiler has to name. MIT.
#ifndef TELEMETRY_TESTS_DEVICE_TYPES_ERRORS_HEAD_HPP
#define TELEMETRY_TESTS_DEVICE_TYPES_ERRORS_HEAD_HPP
#pragma once
#include <thermostat/Device.hpp>

inline const auto nothing = [](const auto&) {
};
#endif
