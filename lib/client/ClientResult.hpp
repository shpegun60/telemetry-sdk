/* Portable asynchronous client results. Authors: Ruslan Kovtun (shpegun60), codexAi. MIT. */
#ifndef TELEMETRY_LIB_TELEMETRY_CLIENT_CLIENTRESULT_HPP
#define TELEMETRY_LIB_TELEMETRY_CLIENT_CLIENTRESULT_HPP
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace telemetry::client {
using Input = std::span<const std::byte>;
using Output = std::span<std::byte>;
enum class Operation : std::uint8_t {
	FieldWrite = 1,
	Command = 2,
	Service = 3,
	FieldRead = 4,
	ReadMany = 5,
	Batch = 6,
	// A raw Resource List, Stat, Read, Write or Save on the same queue, for the
	// device's files. Its payload is the complete Resource request; it has no
	// endpoint. Read-only as an operation: a backend that admits Write and Save
	// tells them apart by the request's first byte.
	// Client-only: it never appears in an Encoded header, and 7 stays reserved
	// in the Encoded operation space so no future operation collides with it.
	Resource = 7
};

[[nodiscard]] constexpr bool isReadOnly(Operation operation) noexcept
{
	return operation == Operation::FieldRead || operation == Operation::ReadMany ||
	       operation == Operation::Resource;
}
enum class Status : std::uint8_t {
	Ok,
	QueueFull,
	PayloadFull,
	NotAdmitted,
	ReadOnly,
	Closed,
	Cancelled,
	Timeout,
	SessionLost,
	OutcomeUnknown,
	MalformedReply,
	TransportError,
	CodecError,
	BufferTooSmall,
	InvalidArgument,
	Busy,
	RecoveryRequired,
	IdsExhausted,
	Unsupported
};

// Status describes client/transport/decode completion. Dispatch and endpoint
// status retain their independent protocol values. All byte/value views borrow
// storage only until the completion callback returns.
struct ResultView {
	Status status = Status::Ok;
	Operation operation = Operation::FieldRead;
	std::uint8_t dispatch = 0;
	std::uint8_t endpointStatus = 0;
	std::uint8_t codec = 0;
	Input payload{};

	[[nodiscard]] bool succeeded() const noexcept
	{
		return status == Status::Ok && dispatch == 0 &&
		       (endpointStatus == 0 || (operation == Operation::Command && endpointStatus == 1));
	}

	[[nodiscard]] explicit operator bool() const noexcept
	{
		return succeeded();
	}

	[[nodiscard]] bool executed() const noexcept
	{
		return status == Status::Ok && dispatch == 0 && operation == Operation::Command &&
		       endpointStatus == 0;
	}

	[[nodiscard]] bool accepted() const noexcept
	{
		return status == Status::Ok && dispatch == 0 && operation == Operation::Command &&
		       endpointStatus == 1;
	}
};

inline constexpr std::uint32_t maxTimeoutMs = UINT32_C(0x7fffffff);
// The limit of a request whose caller names none. May still change.
inline constexpr std::uint32_t defaultTimeoutMs = 30000;
// A result's value - a typed operation's, a ReadMany or Batch item's:
// read and decoded (Ok), not read in this exchange (Stale), not there
// (NoValue), or a reply that cannot be read as it (InvalidPayload). One enum
// for all four clients (A1, A2): dynamic::, read_many:: and batch:: name it
// as ValueStatus too.
// The numbers are explicit and fixed because a program stores them: the UX
// recordings keep them in their value_status columns, and the client's JSON
// export writes them. 3 was the Dynamic client's TypeMismatch, which no client
// produced; it is reserved and never reused, so InvalidPayload keeps the 4 the
// recordings already hold.
enum class ValueStatus : std::uint8_t {
	Ok = 0,
	Stale = 1,
	NoValue = 2,
	InvalidPayload = 4
};
static_assert(static_cast<unsigned>(ValueStatus::Ok) == 0);
static_assert(static_cast<unsigned>(ValueStatus::Stale) == 1);
static_assert(static_cast<unsigned>(ValueStatus::NoValue) == 2);
static_assert(static_cast<unsigned>(ValueStatus::InvalidPayload) == 4);

template<class T>
struct Result : ResultView {
	const T* object = nullptr;
	// The response value's own status, apart from the operation's (A2, G1): a
	// reply the device sent that cannot be read as the response - its length
	// or its operation not the request's - leaves status Ok, for the device
	// did it, and sets InvalidPayload here, with no value. Check hasValue()
	// before value().
	ValueStatus valueStatus = ValueStatus::NoValue;

	[[nodiscard]] bool hasValue() const noexcept
	{
		return succeeded() && object != nullptr;
	}

	[[nodiscard]] const T& value() const noexcept
	{
		if (!hasValue())
			std::abort();
		return *object;
	}
};

// An operation with no response value (a write, a Command, a Service that
// answers nothing): its value status is always NoValue, as in the JS client,
// so code that reads valueStatus reads it on every result.
template<>
struct Result<void> : ResultView {
	ValueStatus valueStatus = ValueStatus::NoValue;
};

// Application evidence, not a driver probe, that an admitted session is over
// (A5, G4): the caller has actually released all old TX/DMA borrows, excluded
// old frames and closed/reset the old peer session, including a partially
// received RPC request. No method establishes those facts. Every client
// requires it before admitting again, so a wire session may repeat: the old
// frames are kept out by this evidence, not by the session's number.
struct Quiescence {
	std::uint32_t session = 0;
	bool txReleased = false;
	bool oldFramesExcluded = false;
	bool remoteSessionClosed = false;
};

// A handle is scoped to one live client instance, not only a reusable slot.
struct RequestHandle {
	const void* owner = nullptr;
	std::uint64_t sequence = 0;
	std::uint32_t generation = 0;
	friend bool operator==(RequestHandle, RequestHandle) = default;

	[[nodiscard]] explicit operator bool() const noexcept
	{
		return owner && sequence;
	}
};

struct Submission {
	Status status = Status::InvalidArgument;
	RequestHandle handle{};

	[[nodiscard]] explicit operator bool() const noexcept
	{
		return status == Status::Ok;
	}

	[[nodiscard]] RequestHandle value() const noexcept
	{
		return handle;
	}
};

// The function and its context must outlive the client. With multiple producers,
// read() may run concurrently in submission calls and on the owner thread.
struct Clock {
	void* context = nullptr;
	std::uint32_t (*read)(void*) noexcept = nullptr;

	[[nodiscard]] std::uint32_t now() const noexcept
	{
		return read(context);
	}
};

inline constexpr bool expired(std::uint32_t now, std::uint32_t deadline) noexcept
{
	return (now - deadline) < UINT32_C(0x80000000);
}

} // namespace telemetry::client
#endif // TELEMETRY_LIB_TELEMETRY_CLIENT_CLIENTRESULT_HPP
