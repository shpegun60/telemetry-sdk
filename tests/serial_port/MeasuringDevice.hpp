// The device behind the ports of the serial checks. MIT.
#ifndef TELEMETRY_TESTS_SERIAL_PORT_MEASURING_DEVICE_HPP
#define TELEMETRY_TESTS_SERIAL_PORT_MEASURING_DEVICE_HPP
#pragma once

#include "bench/SerialPeer.hpp"

// measure/Voltage and measure/Counter, which goes on, and a few files. One device,
// whichever port it is behind: used on one line at a time.
serial_bench::Served measuringDevice();
#endif
