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

// So many values of one kind, read or pushed as the client's Watchlist does it:
// scalars by ReadMany in portions of what the device announces; of a struct or an
// array the whole Field, several of them in one Batch; scalars by push as far as
// one subscription goes, the rest read.
class Watching {
public:
	// From ids, in the order watched; known says what each must read, for a device of
	// this program's own.
	Watching(Program& program, std::vector<std::uint32_t> scalars,
	         std::function<float(std::size_t)> known = {});
	// From the watched device's structs or its array.
	Watching(Program& program, Of of, std::size_t count);
	~Watching();

	// Subscribes to as many of the values as one subscription and one push take, and
	// waits for the first push. The lease is long: no renewal falls into a count.
	void subscribe(std::uint32_t periodMs, std::uint32_t leaseMs = 60000);
	// How long a portion waits for its reply, for the limit a program gives a reading:
	// 30 s unless it is told otherwise.
	void setLimit(std::uint32_t milliseconds) noexcept;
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
