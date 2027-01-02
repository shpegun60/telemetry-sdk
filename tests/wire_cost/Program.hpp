// The computer's side as a program has it: one ConnectionSession, used from the
// owner's loop, and the values it watches cut into requests as the client's
// Watchlist cuts them. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_PROGRAM_HPP
#define TELEMETRY_TESTS_WIRE_COST_PROGRAM_HPP
#pragma once

#include "Board.hpp"
#include <integration/qt/ConnectionSession.hpp>
#include <functional>
#include <string>

namespace wire_cost {
namespace qt = telemetry::integration::qt;

// Ends the program: what is counted after a surprise is worth nothing.
[[noreturn]] void fail(const char* file, int line, const std::string& what);
#define WIRE_CHECK(ok, what)                                                                       \
	do {                                                                                           \
		if (!(ok))                                                                                 \
			::wire_cost::fail(__FILE__, __LINE__, what);                                           \
	} while (false)

// Turns the owner's loop until this holds; false after this long.
bool await(const std::function<bool()>& done, int milliseconds = 20000);
// From here on it never leaves the processor alone: where a time is measured, a sleep
// of this computer would be in it.
void awaitWithoutSleeping();

class Program {
public:
	Program();
	// Connects and waits until the session is ready; false when it did not become so.
	bool connect(std::unique_ptr<qt::SessionTransport> transport);
	// Until what the session reads by itself once it is ready is read: the identity,
	// what the device can push, the Modbus map. False when the connection went.
	bool settle(Board& board);
	std::uint32_t idOf(const QString& path) const;

	qt::ConnectionSession session;
};

// What is watched: whole Fields, members of structs, or elements of one array.
enum class Of {
	Scalars,
	Members,
	Elements
};

// Whether the value that came for this place is what the device holds there, for a device whose
// every value says its place.
using Right = std::function<bool(std::size_t place, std::uint32_t raw)>;
// The same, said by the value itself.
Right holds(std::function<float(std::size_t place)> value);

// How many of so many values of 4 bytes one push of this device holds, and its bytes on a serial
// line.
struct Room {
	std::size_t values = 0, bytes = 0;
};

Room roomIn(const qt::ConnectionSession& session, std::size_t values);

// So many values of one kind, read or pushed as the client's Watchlist does it:
// scalars by ReadMany in portions of what the device announces; of a struct or an
// array the whole Field, several of them in one Batch; by push each value for itself, as
// many as one push holds, the rest of the scalars read.
class Watching {
public:
	// A Field that is read whole for the first so many of its f32.
	struct Whole {
		std::uint32_t id = 0;
		std::size_t values = 0, bytes = 0;
	};

	// From ids, in the order watched.
	Watching(Program& program, std::vector<std::uint32_t> scalars, Right right = {});
	// From whole Fields, whose values are counted one after the other.
	Watching(Program& program, std::vector<Whole> wholes, Right right);
	// From values of any kind by their paths, which are only pushed.
	Watching(Program& program, QStringList parts, Right right);
	// From the watched device's structs or its array.
	Watching(Program& program, Of of, std::size_t count);
	~Watching();

	// Has as many of the values pushed as one push holds, and waits for the first. The lease is
	// long: no renewal falls into a count. Of a device built before SDK 1.8.0 scalars alone.
	void subscribe(std::uint32_t periodMs, std::uint32_t leaseMs = 60000);
	// The next portion; false when the session refused it.
	bool submit();
	// Whether the last portion is over, and how it ended.
	bool idle() const noexcept;
	bool lost() const noexcept;
	// Every portion, one after the other; false when one was lost.
	bool cycle();

	std::size_t portions() const noexcept;
	std::size_t pushed() const noexcept;
	std::size_t polled() const noexcept;
	// Values that came, by reading and by push.
	std::uint64_t values() const noexcept;
	std::uint64_t pushes() const noexcept;
	// Values that came and were not what the device holds.
	std::uint64_t falseValues() const noexcept;
	// Of the last refusal, in words.
	const QString& problem() const noexcept;
	// Called for each push, with when it arrived.
	std::function<void(qint64 arrivalNs)> onPush;

private:
	struct State;
	void plan();

	Program& program_;
	std::shared_ptr<State> state_;
};
} // namespace wire_cost
#endif
