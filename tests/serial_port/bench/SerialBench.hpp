// The serial ports of a bench that is not there: plugged in and pulled out,
// taken, forbidden or slow to open, with a device, a silent one or a talking
// one at the far end. While it exists they are the ports of the computer, for every
// transport and every list of the program; none of this computer is opened. MIT.
#ifndef TELEMETRY_TESTS_SERIAL_BENCH_BENCH_HPP
#define TELEMETRY_TESTS_SERIAL_BENCH_BENCH_HPP
#pragma once

#include "SerialPeer.hpp"
#include <integration/qt/SerialPort.hpp>
#include <QtCore/QStringList>
#include <memory>

namespace serial_bench {
namespace qt = telemetry::integration::qt;

enum class FarEnd {
	Telemetry,
	Silent,
	Talker
};

struct BenchPort {
	FarEnd farEnd = FarEnd::Telemetry;
	int baud = 115200; // the device's own; another one at this end is noise
	bool taken = false, forbidden = false;
	int openMs = 0; // how long the driver takes to open it
	PeerOptions peer = {};
	// Which board it is, by its USB number; the port's name where nothing is said.
	QString board = {};
};

class SerialBench {
public:
	// device: what is served behind each port that says nothing else.
	explicit SerialBench(std::function<Served()> device);
	// The computer has its own ports again.
	~SerialBench();
	SerialBench(const SerialBench&) = delete;
	SerialBench& operator=(const SerialBench&) = delete;
	void plug(const qt::SerialPorts::Port& entry, const BenchPort& port = {});
	void unplug(const QString& name);
	void setTaken(const QString& name, bool taken);
	void setReplyAfter(const QString& name, int milliseconds);
	void sendStray(const QString& name);
	// How long looking for the ports takes.
	void setListMs(int milliseconds);
	// The next this many looks see what is there now and do not come back
	// before letLooksGo(), as when a driver does not answer.
	void holdLooks(int looks);
	void letLooksGo();
	// Of the port as it is plugged in now.
	quint64 requests(const QString& name) const;
	quint64 pushes(const QString& name) const;
	quint64 bytesToClient(const QString& name) const;
	quint64 bytesToDevice(const QString& name) const;
	// Opens that are under way or done and not closed.
	int openCount() const;
	int listCount() const;

	struct State;

private:
	const std::function<Served()> device_;
	std::shared_ptr<State> state_;
};
} // namespace serial_bench
#endif
