// A device at the end of a serial line that loses what it is told to lose. The
// port is in memory, the COBS endpoint and the DeviceServer behind it are real,
// and the device counts what it was made to do. MIT.
#ifndef TELEMETRY_TESTS_LOST_ANSWERS_LINE_HPP
#define TELEMETRY_TESTS_LOST_ANSWERS_LINE_HPP
#pragma once

#include <integration/qt/SessionTransport.hpp>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace lost_answers {
using Input = std::span<const std::byte>;

// What the device did, by its own count: each of these is a function of its own.
struct Done {
	std::atomic<unsigned> reads{0}, writes{0}, commands{0}, services{0}, pieces{0}, saves{0};
	std::atomic<unsigned> fileReads{0};
	// Writes of the value that stood there already.
	std::atomic<unsigned> writtenAgain{0};
	std::atomic<float> level{0};
	// What the line did to its bytes, as line/DamagedBytes tells it.
	std::atomic<std::uint32_t> damaged{0};
	// How long the last getter would have taken; the line is as late with the answer.
	std::atomic<std::uint32_t> takesMs{0};
	// Script::mixesUp.
	std::atomic<bool> mixesUp{false};
};

// One frame on the line.
struct Frame {
	bool toDevice = false;
	// A reading of the Field that no device has, or its answer.
	bool probe = false;
	// Of the Encoded protocol: the operation, and the number; zero for a file's.
	unsigned operation = 0;
	std::uint32_t number = 0;
	// How many frames of this kind went this way before: requests, answers, probes
	// and their answers each have a count of their own.
	unsigned nth = 0;
	Input body;
};

enum class Fate {
	Passes,
	Lost,
	EndDamaged, // its last byte, so that it runs into the next one
	Twice
};

struct Script {
	// Asked for each frame once the connection is open.
	std::function<Fate(const Frame&)> fate = {};
	// How long the device works on this request before it answers.
	std::function<int(const Frame&)> worksMs = {};
	// Each byte, either way, becomes another one with this likelihood; the same seed
	// damages the same bytes of the same traffic. Of pushes too where it says so.
	double damage = 0;
	bool damagesPushes = false;
	std::uint64_t seed = 0;
	// Three faults for the hour's program to find. Losses of which the device knows nothing,
	// as if a program asked again without need; one reading of a place in ten that is
	// its neighbour's; a byte of a file that is another one before the frame is made.
	bool untold = false, mixesUp = false, forges = false;
	// What leaves the device, as a later one would say it: an answer or a push, before it is framed.
	std::function<void(std::vector<std::byte>&)> says = {};
};

// What went over the line since the connection was open.
struct Seen {
	unsigned requests = 0, answers = 0, probes = 0, probeAnswers = 0, pushes = 0;
	unsigned damagedBytes = 0;
};

class Line {
public:
	virtual ~Line() = default;
	virtual std::unique_ptr<telemetry::integration::qt::SessionTransport> transport() = 0;
	// From here on, and its counts from nought.
	virtual void play(Script script) = 0;
	virtual Seen seen() const = 0;
	virtual const Done& done() const = 0;

protected:
	Line() = default;
};

// Over a serial port in memory, or over TCP on this computer, where nothing is lost
// and only worksMs counts.
std::unique_ptr<Line> makeSerialLine(qint32 baud = 115200);
std::unique_ptr<Line> makeTcpLine();
} // namespace lost_answers
#endif
