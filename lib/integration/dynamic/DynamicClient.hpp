/*
 * @file DynamicClient.hpp
 * @brief Owner-only runtime endpoint contracts over the existing bounded client FIFO.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_INTEGRATION_DYNAMIC_DYNAMIC_CLIENT_HPP
#define TELEMETRY_INTEGRATION_DYNAMIC_DYNAMIC_CLIENT_HPP
#pragma once

#include <client/DeviceClient.hpp>
#include <telemetry/runtime/DynamicValueView.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

namespace telemetry::integration::read_many::detail {
struct ReadManyAccess;
}

namespace telemetry::integration::batch::detail {
struct BatchAccess;
}

namespace telemetry::integration::dynamic {

enum class ValueStatus : std::uint8_t {
	Ok,
	Stale,
	NoValue,
	TypeMismatch,
	InvalidPayload
};

// The original operation outcome is independent of runtime value availability.
// Both operation.payload and value borrow storage only until the callback ends.
struct DynamicResult {
	client::ResultView operation{};
	ValueStatus valueStatus = ValueStatus::Stale;
	runtime::DynamicValueView value{};

	[[nodiscard]] bool hasValue() const noexcept
	{
		return valueStatus == ValueStatus::Ok && value.valid();
	}
};

// Application evidence, not a driver probe. The caller has actually released all
// old TX/DMA borrows, excluded old frames and closed/reset the old peer session,
// including a partially received RPC request. No method establishes those facts.
struct Quiescence {
	std::uint32_t session = 0;
	bool txReleased = false;
	bool oldFramesExcluded = false;
	bool remoteSessionClosed = false;
};

template<std::size_t N = 8, std::size_t PayloadBytes = 4096, std::size_t CallbackBytes = 192>
class DynamicClient;

// A PC's profile: N requests in flight, a 16 KiB request pool, and callback
// room for a ReadMany's or a Batch's completion, whose results are larger than
// one read's (the defaults' 192 bytes fit only single operations). It holds
// its pool and callback slots inline - some 40 KiB at N = 16 - so make it a
// member or put it on the heap. Pair it with runtime::OwnedSchema, whose
// tables are sized from the descriptor.
template<std::size_t N = 16>
using HostDynamicClient = DynamicClient<N, 16384, 1536>;

// Only DynamicClient can issue a binding. All endpoint contracts are copied;
// no name or pointer into a metadata row is retained.
// Bindings borrow the issuing client's identity and must not outlive that object.
class EndpointBinding {
public:
	EndpointBinding() noexcept = default;

	[[nodiscard]] client::Operation operation() const noexcept
	{
		return operation_;
	}

	[[nodiscard]] descriptor::Category category() const noexcept
	{
		return category_;
	}

	[[nodiscard]] std::uint32_t id() const noexcept
	{
		return id_;
	}

	[[nodiscard]] TypeId requestType() const noexcept
	{
		return requestType_;
	}

	[[nodiscard]] TypeId responseType() const noexcept
	{
		return responseType_;
	}

	[[nodiscard]] std::uint32_t requestBytes() const noexcept
	{
		return requestBytes_;
	}

	[[nodiscard]] std::uint32_t responseBytes() const noexcept
	{
		return responseBytes_;
	}

	[[nodiscard]] std::uint32_t session() const noexcept
	{
		return session_;
	}

private:
	const void* client_ = nullptr;
	const runtime::RuntimeSchemaWorkspace* workspace_ = nullptr;
	std::uint64_t epoch_ = 0, schemaGeneration_ = 0;
	std::uint32_t session_ = 0, id_ = 0, requestBytes_ = 0, responseBytes_ = 0;
	TypeId requestType_ = 0, responseType_ = 0;
	client::Operation operation_ = client::Operation::FieldRead;
	descriptor::Category category_ = descriptor::Category::Field;
	std::uint8_t capabilities_ = 0;
	template<std::size_t, std::size_t, std::size_t>
	friend class DynamicClient;
};

struct EndpointResult {
	client::Status status = client::Status::NotAdmitted;
	EndpointBinding endpoint{};

	[[nodiscard]] explicit operator bool() const noexcept
	{
		return status == client::Status::Ok;
	}
};

namespace detail {

struct BytesOnlyCodec {
	static constexpr std::size_t scratchBytes = 1, scratchAlign = 1;
};

// Callable ownership can execute user code too. An enclosing publication or
// callback guard survives nested owner processing until all temporaries retire.
struct CallbackScope {
	bool& active;
	bool previous;

	explicit CallbackScope(bool& value) noexcept : active(value), previous(value)
	{
		active = true;
	}

	~CallbackScope()
	{
		active = previous;
	}

	CallbackScope(const CallbackScope&) = delete;
	CallbackScope& operator=(const CallbackScope&) = delete;
};

struct AdmissionState {
	runtime::RuntimeSchema schema{};
	client::Backend* backend = nullptr;
	std::array<std::byte, descriptor::descriptorHeaderBytes> header{};
	std::uint32_t session = 0;
	bool active = false;
	mutable bool revoked = false;

	[[nodiscard]] bool schemaCurrent() const noexcept
	{
		return active && !revoked && schema.valid();
	}

	[[nodiscard]] bool identityCurrent() const noexcept
	{
		if (!active || revoked)
			return false;
		if (!schema.valid() || !backend || backend->session() != session) {
			revoked = true;
			return false;
		}
		return true;
	}

	[[nodiscard]] bool current() const noexcept
	{
		return identityCurrent() && backend->ready() && !backend->recoveryRequired();
	}
};

// The core sees only this small policy, never RuntimeSchema or its indexes.
struct RuntimeAdmission {
	static constexpr bool allowTyped = false;
	AdmissionState* state = nullptr;

	[[nodiscard]] bool acceptsDescriptor(client::Input header) const noexcept
	{
		return state && state->schemaCurrent() && header.size() == state->header.size() &&
		       std::equal(header.begin(), header.end(), state->header.begin());
	}

	[[nodiscard]] bool current() const noexcept
	{
		return state && state->current();
	}
};

// A plain value as a Field's canonical bytes (D2): the Field's own scalar, or
// an enum's underlying one, little-endian. 0 when the type is not a scalar or
// an enum, or the value does not fit it.
template<class I, class T>
[[nodiscard]] constexpr bool plainInteger(T value, I& out) noexcept
{
	if constexpr (std::is_same_v<T, bool>) {
		return false; // a bool is not a number
	} else if constexpr (std::is_floating_point_v<T>) {
		if (!std::isfinite(value) || std::trunc(value) != value)
			return false;
		// I holds [-2^D, 2^D) signed or [0, 2^D) unsigned, D its value bits;
		// 2^D is exact as a double, so the bounds compare exactly.
		constexpr double span =
		    2.0 * static_cast<double>(I{1} << (std::numeric_limits<I>::digits - 1));
		constexpr double low = std::is_signed_v<I> ? -span : 0.0;
		constexpr double high = span;
		if (static_cast<double>(value) < low || static_cast<double>(value) >= high)
			return false;
		out = static_cast<I>(value);
		return true;
	} else {
		if (!std::in_range<I>(value))
			return false;
		out = static_cast<I>(value);
		return true;
	}
}

template<class U>
constexpr void plainBytes(U bits, std::array<std::byte, 8>& out) noexcept
{
	for (std::size_t i = 0; i < sizeof(U); ++i)
		out[i] = static_cast<std::byte>((static_cast<std::uint64_t>(bits) >> (8 * i)) & 0xffu);
}

template<class T>
[[nodiscard]] inline std::size_t encodePlain(const runtime::RuntimeSchema& schema, TypeId id,
                                             T value, std::array<std::byte, 8>& out) noexcept
{
	const auto* type = schema.type(id);
	if (!type)
		return 0;
	const auto* scalar = type->kind == TypeKind::Enum ? schema.type(type->relatedTypeId) : type;
	if (!scalar || scalar->kind != TypeKind::Scalar)
		return 0;
	const auto integer = [&]<class I>(I) -> std::size_t {
		I number{};
		if (!plainInteger(value, number))
			return 0;
		plainBytes(static_cast<std::make_unsigned_t<I>>(number), out);
		return sizeof(I);
	};
	switch (scalar->scalarCode) {
		case ScalarCode::Bool:
			if constexpr (!std::is_same_v<T, bool>) {
				return 0; // a number is not a bool
			} else {
				out[0] = value ? std::byte{1} : std::byte{0};
				return 1;
			}
		case ScalarCode::U8:
			return integer(std::uint8_t{});
		case ScalarCode::S8:
			return integer(std::int8_t{});
		case ScalarCode::U16:
			return integer(std::uint16_t{});
		case ScalarCode::S16:
			return integer(std::int16_t{});
		case ScalarCode::U32:
			return integer(std::uint32_t{});
		case ScalarCode::S32:
			return integer(std::int32_t{});
		case ScalarCode::U64:
			return integer(std::uint64_t{});
		case ScalarCode::S64:
			return integer(std::int64_t{});
		case ScalarCode::F32:
			if constexpr (std::is_same_v<T, bool>) {
				return 0;
			} else {
				plainBytes(std::bit_cast<std::uint32_t>(static_cast<float>(value)), out);
				return 4;
			}
		case ScalarCode::F64:
			if constexpr (std::is_same_v<T, bool>) {
				return 0;
			} else {
				plainBytes(std::bit_cast<std::uint64_t>(static_cast<double>(value)), out);
				return 8;
			}
	}
	return 0;
}
} // namespace detail

// Why endpoint(path) refused a path, or why a path handle refuses an operation.
enum class PathStatus : std::uint8_t {
	Ok,
	NotAdmitted,  // no current admission to resolve against
	NoEndpoint,   // no endpoint at the path (or a flat path naming two families)
	NoMember,     // the .member or [i] part does not exist
	MemberOfCall, // a member path of a Command or Service
	WrongKind,    // read/write on a Command or Service, call on a Field
	ReadOnly,     // write on a read-only Field
	MemberWrite,  // write on a member: the wire writes whole Fields
	NotPushable,  // watch on a struct, an array or a part of a Field: a device pushes scalars
	Repeated,     // watch naming a Field twice
	TooMany       // watch naming more Fields than it holds
};

[[nodiscard]] constexpr std::string_view kindName(descriptor::Category category) noexcept
{
	return category == descriptor::Category::Field     ? std::string_view{"Field"}
	       : category == descriptor::Category::Command ? std::string_view{"Command"}
	                                                   : std::string_view{"Service"};
}

// The wording the JS clients and the generated JS device throw for the same
// refusal, written into out (cut to fit); returns its full length. kind is the
// endpoint's kind name and method the refused call: "read", "write" or "call".
inline std::size_t describePath(PathStatus status, std::string_view path, std::string_view kind,
                                std::string_view method, std::span<char> out) noexcept
{
	std::size_t size = 0;
	const auto put = [&](std::string_view text) noexcept {
		for (const char c : text) {
			if (size < out.size())
				out[size] = c;
			++size;
		}
	};
	const auto quoted = [&] {
		put("\"");
		put(path);
		put("\"");
	};
	switch (status) {
		case PathStatus::Ok:
			break;
		case PathStatus::NotAdmitted:
			put("No admitted descriptor to resolve path ");
			quoted();
			break;
		case PathStatus::NoEndpoint:
			put("No endpoint at path ");
			quoted();
			break;
		case PathStatus::NoMember:
			put("No member at path ");
			quoted();
			break;
		case PathStatus::MemberOfCall:
			quoted();
			put(" names a member of a ");
			put(kind);
			put(": only a Field's members are readable");
			break;
		case PathStatus::WrongKind:
			quoted();
			put(" is a ");
			put(kind);
			put(": ");
			put(method);
			put(method == "call" ? "() takes a Command or Service" : "() takes a Field");
			break;
		case PathStatus::ReadOnly:
			quoted();
			put(" is a read-only Field");
			break;
		case PathStatus::MemberWrite:
			quoted();
			put(" is a member: write() takes a whole Field");
			break;
		case PathStatus::NotPushable:
			quoted();
			put(" is not pushed: watch() takes a whole Field of a number, a bool or an enum");
			break;
		case PathStatus::Repeated:
			quoted();
			put(" names a Field the watch already holds");
			break;
		case PathStatus::TooMany:
			put("Too many paths for one watch");
			break;
	}
	return size;
}

// One owner serializes this object, workspace reset/reparse, backend and port.
// The backend is exclusively borrowed. Stop producers, close and process until
// drained before destruction; physical port release is a separate obligation.
// CallbackBytes includes the internal binding snapshot as well as the user
// callable. Oversized callbacks fail the existing DelegateSlot compile-time fit.
template<std::size_t N, std::size_t PayloadBytes, std::size_t CallbackBytes>
class DynamicClient {
	using Core = client::DeviceClient<detail::BytesOnlyCodec, N, PayloadBytes, CallbackBytes, 1, 1,
	                                  client::NoLock, detail::RuntimeAdmission>;

public:
	explicit DynamicClient(client::Backend& backend, client::Clock clock) noexcept
	    : backend_(backend), state_{.backend = &backend},
	      core_(backend, clock, detail::RuntimeAdmission{&state_}), lastSession_(backend.session()),
	      quiescent_(backend.session() == 0 && !backend.ready() && !backend.completed() &&
	                 !backend.recoveryRequired())
	{}

	DynamicClient(const DynamicClient&) = delete;
	DynamicClient& operator=(const DynamicClient&) = delete;
	DynamicClient(DynamicClient&&) = delete;
	DynamicClient& operator=(DynamicClient&&) = delete;
	~DynamicClient() = default;

	// A failed admission neither publishes a binding nor consumes its epoch.
	// Replacing any earlier binding requires explicit quiescence evidence first.
	[[nodiscard]] client::Status admit(const runtime::RuntimeSchema& schema,
	                                   client::Input observedHeader, std::uint32_t session) noexcept
	{
		if (closed_)
			return client::Status::Closed;
		if (backend_.recoveryRequired())
			return client::Status::RecoveryRequired;
		if (callbackActive_ || core_.pending() != 0 || !quiescent_)
			return client::Status::Busy;
		if (!schema.valid())
			return client::Status::NotAdmitted;
		const auto descriptorBytes = schema.descriptor();
		if (observedHeader.size() != state_.header.size() ||
		    descriptorBytes.size() < state_.header.size() ||
		    !std::equal(observedHeader.begin(), observedHeader.end(), descriptorBytes.begin()))
			return client::Status::NotAdmitted;
		if (session == 0 || session <= lastSession_)
			return client::Status::InvalidArgument;
		if (epoch_ == std::numeric_limits<std::uint64_t>::max())
			return client::Status::IdsExhausted;
		const auto previous = state_;
		state_.schema = schema;
		state_.session = session;
		state_.active = true;
		state_.revoked = false;
		std::copy(observedHeader.begin(), observedHeader.end(), state_.header.begin());
		const auto result = core_.admitDescriptor(observedHeader, session);
		if (result != client::Status::Ok) {
			state_ = previous;
			return result;
		}
		++epoch_;
		lastSession_ = session;
		quiescent_ = false;
		return client::Status::Ok;
	}

	[[nodiscard]] EndpointResult bind(client::Operation operation,
	                                  std::uint32_t endpointId) const noexcept
	{
		const auto gate = submissionGate();
		if (gate != client::Status::Ok)
			return {gate, {}};
		descriptor::Category category;
		if (!categoryFor(operation, category))
			return {client::Status::InvalidArgument, {}};
		const auto* endpoint = find(category, endpointId);
		if (!endpoint)
			return {client::Status::InvalidArgument, {}};
		const auto permission = permissionFor(operation, endpoint->capabilities);
		if (permission != client::Status::Ok)
			return {permission, {}};
		EndpointBinding binding;
		binding.client_ = this;
		binding.workspace_ = state_.schema.owner();
		binding.schemaGeneration_ = state_.schema.generation();
		binding.epoch_ = epoch_;
		binding.session_ = state_.session;
		binding.id_ = endpointId;
		binding.operation_ = operation;
		binding.category_ = category;
		binding.capabilities_ = endpoint->capabilities;
		contract(operation, *endpoint, binding.requestType_, binding.responseType_);
		const auto* request = state_.schema.type(binding.requestType_);
		const auto* response = state_.schema.type(binding.responseType_);
		if (!request || !response)
			return {client::Status::InvalidArgument, {}};
		binding.requestBytes_ = request->wireBytes;
		binding.responseBytes_ = response->wireBytes;
		return {client::Status::Ok, binding};
	}

	[[nodiscard]] bool isCurrent(const EndpointBinding& binding) const noexcept
	{
		return isCurrent() && binding.client_ == this && binding.epoch_ == epoch_ &&
		       binding.workspace_ == state_.schema.owner() &&
		       binding.schemaGeneration_ == state_.schema.generation() &&
		       binding.session_ == state_.session;
	}

	[[nodiscard]] bool isCurrent() const noexcept
	{
		return !closed_ && state_.identityCurrent();
	}

	template<class F>
	[[nodiscard]] client::Submission submit(const EndpointBinding& endpoint, client::Input payload,
	                                        F&& callback, std::uint32_t timeoutMs = 30000) noexcept
	{
		static_assert(std::is_nothrow_invocable_v<std::decay_t<F>&, const DynamicResult&>,
		              "Dynamic completion must be noexcept");
		static_assert(std::is_nothrow_constructible_v<std::decay_t<F>, F&&>,
		              "Dynamic completion ownership must not throw");
		const auto gate = submissionGate();
		if (gate != client::Status::Ok)
			return {gate, {}};
		if (!isCurrent(endpoint))
			return {client::Status::NotAdmitted, {}};
		if constexpr (std::is_pointer_v<std::remove_reference_t<F>>)
			if (!callback)
				return {client::Status::InvalidArgument, {}};
		if (!contractsMatch(endpoint) || payload.size() != endpoint.requestBytes_)
			return {client::Status::InvalidArgument, {}};
		if (endpoint.requestType_ != 0 && !state_.schema.view(endpoint.requestType_, payload))
			return {client::Status::CodecError, {}};
		// Freeze the request before user callable moves/destructors can reenter.
		// This scope also prevents replacing admission before core reservation.
		detail::CallbackScope publication{callbackActive_};
		const auto frozen = endpoint;
		auto completion = [this, endpoint = frozen, fn = std::forward<F>(callback)](
		                      const client::ResultView& operation) mutable noexcept {
			detail::CallbackScope callback{callbackActive_};
			const auto result = complete(endpoint, operation);
			fn(result);
		};
		const auto capturedGate = submissionGate();
		if (capturedGate != client::Status::Ok)
			return {capturedGate, {}};
		if (!isCurrent(frozen))
			return {client::Status::NotAdmitted, {}};
		// User callable ownership can change caller bytes after the first check.
		// Recheck before the core copies them; its later callable moves follow that copy.
		if (frozen.requestType_ != 0 && !state_.schema.view(frozen.requestType_, payload))
			return {client::Status::CodecError, {}};
		return core_.submitEncoded({frozen.operation_, frozen.id_, payload, frozen.responseBytes_},
		                           std::move(completion), timeoutMs);
	}

	template<class F>
	[[nodiscard]] client::Submission readField(const EndpointBinding& endpoint, F&& callback,
	                                           std::uint32_t timeoutMs = 30000) noexcept
	{
		return submitOperation(client::Operation::FieldRead, endpoint, {},
		                       std::forward<F>(callback), timeoutMs);
	}

	template<class F>
	[[nodiscard]] client::Submission writeField(const EndpointBinding& endpoint,
	                                            client::Input payload, F&& callback,
	                                            std::uint32_t timeoutMs = 30000) noexcept
	{
		return submitOperation(client::Operation::FieldWrite, endpoint, payload,
		                       std::forward<F>(callback), timeoutMs);
	}

	// The Static client's names (A1); readField and writeField are the older ones.
	template<class F>
	[[nodiscard]] client::Submission read(const EndpointBinding& endpoint, F&& callback,
	                                      std::uint32_t timeoutMs = 30000) noexcept
	{
		return readField(endpoint, std::forward<F>(callback), timeoutMs);
	}

	template<class F>
	[[nodiscard]] client::Submission write(const EndpointBinding& endpoint, client::Input payload,
	                                       F&& callback, std::uint32_t timeoutMs = 30000) noexcept
	{
		return writeField(endpoint, payload, std::forward<F>(callback), timeoutMs);
	}

	// A whole scalar or enum Field written from a plain value (D2): a number,
	// a bool or an enum's integer, encoded as the Field's own scalar - its
	// canonical little-endian bytes - with no DynamicValueWriter:
	//   client.write(gain, 1.5f, callback);
	// Refused with InvalidArgument, nothing sent, when the Field is not a
	// scalar or an enum, or the value does not fit it: an integer out of its
	// range, a fraction or a non-finite number for an integer, a bool for a
	// number or a number for a bool. A floating Field takes any number,
	// rounded as C++ converts it. Other refusals are write()'s.
	template<class T, class F>
	    requires std::is_arithmetic_v<T>
	[[nodiscard]] client::Submission write(const EndpointBinding& endpoint, T value, F&& callback,
	                                       std::uint32_t timeoutMs = 30000) noexcept
	{
		const auto gate = submissionGate();
		if (gate != client::Status::Ok)
			return {gate, {}};
		if (endpoint.operation_ != client::Operation::FieldWrite)
			return {client::Status::InvalidArgument, {}};
		if (!isCurrent(endpoint))
			return {client::Status::NotAdmitted, {}};
		std::array<std::byte, 8> bytes{};
		const auto size = detail::encodePlain(state_.schema, endpoint.requestType_, value, bytes);
		if (size == 0 || size != endpoint.requestBytes_)
			return {client::Status::InvalidArgument, {}};
		return writeField(endpoint, client::Input{bytes.data(), size}, std::forward<F>(callback),
		                  timeoutMs);
	}

	template<class F>
	[[nodiscard]] client::Submission command(const EndpointBinding& endpoint, client::Input payload,
	                                         F&& callback, std::uint32_t timeoutMs = 30000) noexcept
	{
		return submitOperation(client::Operation::Command, endpoint, payload,
		                       std::forward<F>(callback), timeoutMs);
	}

	template<class F>
	[[nodiscard]] client::Submission command(const EndpointBinding& endpoint, F&& callback,
	                                         std::uint32_t timeoutMs = 30000) noexcept
	{
		return command(endpoint, {}, std::forward<F>(callback), timeoutMs);
	}

	template<class F>
	[[nodiscard]] client::Submission service(const EndpointBinding& endpoint, client::Input payload,
	                                         F&& callback, std::uint32_t timeoutMs = 30000) noexcept
	{
		return submitOperation(client::Operation::Service, endpoint, payload,
		                       std::forward<F>(callback), timeoutMs);
	}

	template<class F>
	[[nodiscard]] client::Submission service(const EndpointBinding& endpoint, F&& callback,
	                                         std::uint32_t timeoutMs = 30000) noexcept
	{
		return service(endpoint, {}, std::forward<F>(callback), timeoutMs);
	}

	// A handle by path (plan section 15), from endpoint(): cheap to copy, it keeps
	// the endpoint's identity and its member's place, and binds on each call, so it
	// works until another admission (then NotAdmitted). read() of a member path
	// delivers the member's view; write() takes whole Fields; call() takes the
	// request payload. A refused operation returns InvalidArgument (ReadOnly for a
	// read-only write) and accepts() names the reason for describePath(). The
	// handle of a path that did not resolve refuses the same way, accepts() saying
	// why (NoEndpoint, NoMember, MemberOfCall), so a chained
	// endpoint(path).handle.read() with a misspelt path is not mistaken for NotAdmitted.
	class PathHandle {
	public:
		PathHandle() noexcept = default;

		[[nodiscard]] descriptor::Category category() const noexcept
		{
			return category_;
		}

		[[nodiscard]] std::uint32_t id() const noexcept
		{
			return id_;
		}

		[[nodiscard]] bool member() const noexcept
		{
			return member_;
		}

		// The value type read() delivers: the Field's or its member's; a call's request type.
		[[nodiscard]] TypeId valueType() const noexcept
		{
			return leafType_;
		}

		// Ok, or why read (FieldRead), write (FieldWrite) or call (Command/Service) is
		// refused - for a handle whose path did not resolve, why it did not: a
		// chained endpoint(path).handle.read() with a misspelt path is NoEndpoint.
		[[nodiscard]] PathStatus accepts(client::Operation operation) const noexcept
		{
			if (resolved_ != PathStatus::Ok)
				return resolved_;
			const bool field = category_ == descriptor::Category::Field;
			if (operation == client::Operation::FieldRead)
				return field ? PathStatus::Ok : PathStatus::WrongKind;
			if (operation == client::Operation::FieldWrite) {
				if (!field)
					return PathStatus::WrongKind;
				if (member_)
					return PathStatus::MemberWrite;
				return capabilities_ & static_cast<std::uint8_t>(descriptor::Capability::Writable)
				           ? PathStatus::Ok
				           : PathStatus::ReadOnly;
			}
			return field ? PathStatus::WrongKind : PathStatus::Ok;
		}

		template<class F>
		[[nodiscard]] client::Submission read(F&& callback,
		                                      std::uint32_t timeoutMs = 30000) const noexcept
		{
			if (const auto status = accepts(client::Operation::FieldRead); status != PathStatus::Ok)
				return {refusal(status), {}};
			const auto bound = binding(client::Operation::FieldRead);
			if (!bound)
				return {bound.status, {}};
			if (!member_)
				return client_->readField(bound.endpoint, std::forward<F>(callback), timeoutMs);
			return client_->readField(
			    bound.endpoint,
			    [owner = client_, leaf = leafType_, offset = offset_, size = size_,
			     fn = std::forward<F>(callback)](const DynamicResult& whole) mutable noexcept {
				    DynamicResult part{whole.operation, whole.valueStatus, {}};
				    if (whole.hasValue()) {
					    const auto bytes = whole.value.bytes();
					    const auto view =
					        bytes && offset + size <= bytes.value.size()
					            ? owner->state_.schema.view(leaf, bytes.value.subspan(offset, size))
					            : runtime::Result<runtime::DynamicValueView>{
					                  runtime::Status::InvalidPayload, {}};
					    part.valueStatus = view ? ValueStatus::Ok : ValueStatus::InvalidPayload;
					    if (view)
						    part.value = view.value;
				    }
				    fn(part);
			    },
			    timeoutMs);
		}

		template<class F>
		[[nodiscard]] client::Submission write(client::Input payload, F&& callback,
		                                       std::uint32_t timeoutMs = 30000) const noexcept
		{
			const auto status = accepts(client::Operation::FieldWrite);
			if (status != PathStatus::Ok)
				return {refusal(status), {}};
			const auto bound = binding(client::Operation::FieldWrite);
			if (!bound)
				return {bound.status, {}};
			return client_->writeField(bound.endpoint, payload, std::forward<F>(callback),
			                           timeoutMs);
		}

		// The Field written from a plain value, as DynamicClient::write(binding,
		// value, callback) encodes it (D2):
		//   client.endpoint("adc/channel1/Gain").handle.write(1.5f, callback);
		template<class T, class F>
		    requires std::is_arithmetic_v<T>
		[[nodiscard]] client::Submission write(T value, F&& callback,
		                                       std::uint32_t timeoutMs = 30000) const noexcept
		{
			const auto status = accepts(client::Operation::FieldWrite);
			if (status != PathStatus::Ok)
				return {refusal(status), {}};
			const auto bound = binding(client::Operation::FieldWrite);
			if (!bound)
				return {bound.status, {}};
			return client_->write(bound.endpoint, value, std::forward<F>(callback), timeoutMs);
		}

		template<class F>
		[[nodiscard]] client::Submission call(client::Input payload, F&& callback,
		                                      std::uint32_t timeoutMs = 30000) const noexcept
		{
			if (const auto status = accepts(client::Operation::Command); status != PathStatus::Ok)
				return {refusal(status), {}};
			const auto operation = category_ == descriptor::Category::Command
			                           ? client::Operation::Command
			                           : client::Operation::Service;
			const auto bound = binding(operation);
			if (!bound)
				return {bound.status, {}};
			return operation == client::Operation::Command
			           ? client_->command(bound.endpoint, payload, std::forward<F>(callback),
			                              timeoutMs)
			           : client_->service(bound.endpoint, payload, std::forward<F>(callback),
			                              timeoutMs);
		}

		template<class F>
		[[nodiscard]] client::Submission call(F&& callback,
		                                      std::uint32_t timeoutMs = 30000) const noexcept
		{
			return call(client::Input{}, std::forward<F>(callback), timeoutMs);
		}

	private:
		[[nodiscard]] EndpointResult binding(client::Operation operation) const noexcept
		{
			if (!client_ || client_->epoch_ != epoch_)
				return {client::Status::NotAdmitted, {}};
			return client_->bind(operation, id_);
		}

		// The submission status for a refusal: no admission is NotAdmitted, a
		// read-only write ReadOnly, anything else about the path InvalidArgument.
		[[nodiscard]] static client::Status refusal(PathStatus status) noexcept
		{
			return status == PathStatus::NotAdmitted ? client::Status::NotAdmitted
			       : status == PathStatus::ReadOnly  ? client::Status::ReadOnly
			                                         : client::Status::InvalidArgument;
		}

		PathStatus resolved_ = PathStatus::NotAdmitted;
		DynamicClient* client_ = nullptr;
		std::uint64_t epoch_ = 0;
		std::uint32_t id_ = 0, offset_ = 0, size_ = 0;
		TypeId leafType_ = 0;
		descriptor::Category category_ = descriptor::Category::Field;
		std::uint8_t capabilities_ = 0;
		bool member_ = false;
		friend class DynamicClient;
	};

	struct PathResult {
		PathStatus status = PathStatus::NotAdmitted;
		PathHandle handle{};

		[[nodiscard]] explicit operator bool() const noexcept
		{
			return status == PathStatus::Ok;
		}
	};

	// Resolve group/.../endpoint, then .member and [i] for part of a Field, once
	// against the current admission (RuntimeSchema::resolvePath). A refusal names
	// its reason; describePath(status, path, ...) gives the shared wording.
	[[nodiscard]] PathResult endpoint(std::string_view path) noexcept
	{
		const auto refused = [](PathStatus status) noexcept {
			PathHandle handle;
			handle.resolved_ = status;
			return PathResult{status, handle};
		};
		if (!isCurrent())
			return refused(PathStatus::NotAdmitted);
		const auto target = state_.schema.resolvePath(path);
		if (!target)
			return refused(target.status == runtime::Status::MemberNotFound ||
			                       target.status == runtime::Status::IndexOutOfRange
			                   ? PathStatus::NoMember
			                   : PathStatus::NoEndpoint);
		const auto& found = *target.value.endpoint;
		const auto leaf = target.value.handle.leafType();
		PathHandle handle;
		handle.client_ = this;
		handle.epoch_ = epoch_;
		handle.id_ = found.id;
		handle.category_ = found.category;
		handle.capabilities_ = found.capabilities;
		handle.member_ = leaf != found.typeId;
		handle.leafType_ = leaf;
		handle.offset_ = target.value.handle.wireOffset();
		const auto* type = state_.schema.type(leaf);
		handle.size_ = type ? type->wireBytes : 0;
		if (handle.member_ && found.category != descriptor::Category::Field)
			return refused(PathStatus::MemberOfCall);
		handle.resolved_ = PathStatus::Ok;
		return {PathStatus::Ok, handle};
	}

	// Revocation is synchronous and callback-free; owner processing performs drain.
	void invalidate() noexcept
	{
		state_.active = false;
		core_.invalidateAdmission();
	}

	// A proof cannot be supplied from a callback or while any request is occupied.
	// Closing here is local bookkeeping AFTER the caller's remote/driver cleanup.
	[[nodiscard]] bool confirmQuiescence(Quiescence proof) noexcept
	{
		if (callbackActive_ || core_.pending() != 0 || !proof.txReleased ||
		    !proof.oldFramesExcluded || !proof.remoteSessionClosed ||
		    proof.session != backend_.session() || (state_.active && state_.current()))
			return false;
		backend_.close();
		if (backend_.recoveryRequired() && !core_.confirmSessionClosed(proof.session))
			return false;
		state_.active = false;
		quiescent_ = true;
		return true;
	}

	void process(std::uint32_t now) noexcept
	{
		core_.process(now);
	}

	[[nodiscard]] client::Packet nextPacket() noexcept
	{
		return core_.nextPacket();
	}

	[[nodiscard]] bool prepareHandoff(std::uint32_t session, std::uint32_t requestId) noexcept
	{
		return core_.prepareHandoff(session, requestId);
	}

	[[nodiscard]] bool onSendAccepted(std::uint32_t session, std::uint32_t requestId) noexcept
	{
		return core_.onSendAccepted(session, requestId);
	}

	[[nodiscard]] bool onReply(client::Input bytes, std::uint32_t session,
	                           std::uint32_t requestId) noexcept
	{
		return core_.onReply(bytes, session, requestId);
	}

	[[nodiscard]] bool cancel(client::RequestHandle handle) noexcept
	{
		return core_.cancel(handle);
	}

	[[nodiscard]] std::size_t pending() const noexcept
	{
		return core_.pending();
	}

	[[nodiscard]] bool recoveryRequired() const noexcept
	{
		return backend_.recoveryRequired();
	}

	[[nodiscard]] std::uint32_t session() const noexcept
	{
		return state_.session;
	}

	[[nodiscard]] bool drained() const noexcept
	{
		return core_.drained();
	}

	void close() noexcept
	{
		closed_ = true;
		state_.active = false;
		core_.close();
	}

	// A raw Resource List, Stat, Read, Write or Save for the device's files on this client's
	// queue, under the same admission as every other request. No endpoint and
	// no schema are involved; the caller parses the reply inside its callback.
	template<class F>
	[[nodiscard]] client::Submission submitResource(client::Input request, std::uint32_t replyBytes,
	                                                F&& callback,
	                                                std::uint32_t timeoutMs = 30000) noexcept
	{
		const auto gate = submissionGate();
		if (gate != client::Status::Ok)
			return {gate, {}};
		return core_.submitResource(request, replyBytes, std::forward<F>(callback), timeoutMs);
	}

private:
	friend struct ::telemetry::integration::read_many::detail::ReadManyAccess;
	friend struct ::telemetry::integration::batch::detail::BatchAccess;

	[[nodiscard]] client::Status submissionGate() const noexcept
	{
		if (closed_)
			return client::Status::Closed;
		if (backend_.recoveryRequired())
			return client::Status::RecoveryRequired;
		return state_.current() ? client::Status::Ok : client::Status::NotAdmitted;
	}

	[[nodiscard]] static bool categoryFor(client::Operation operation,
	                                      descriptor::Category& category) noexcept
	{
		switch (operation) {
			case client::Operation::FieldRead:
			case client::Operation::FieldWrite:
				category = descriptor::Category::Field;
				return true;
			case client::Operation::Command:
				category = descriptor::Category::Command;
				return true;
			case client::Operation::Service:
				category = descriptor::Category::Service;
				return true;
			case client::Operation::ReadMany:
			case client::Operation::Batch:
			case client::Operation::Resource:
				return false;
		}
		return false;
	}

	[[nodiscard]] static client::Status permissionFor(client::Operation operation,
	                                                  std::uint8_t capabilities) noexcept
	{
		if (operation == client::Operation::FieldWrite &&
		    !(capabilities & static_cast<std::uint8_t>(descriptor::Capability::Writable)))
			return client::Status::ReadOnly;
		if (operation == client::Operation::FieldRead &&
		    !(capabilities & static_cast<std::uint8_t>(descriptor::Capability::Readable)))
			return client::Status::InvalidArgument;
		return client::Status::Ok;
	}

	static void contract(client::Operation operation, const runtime::RuntimeEndpoint& endpoint,
	                     TypeId& request, TypeId& response) noexcept
	{
		request = operation == client::Operation::FieldRead ? 0 : endpoint.typeId;
		response = operation == client::Operation::FieldRead ? endpoint.typeId
		           : operation == client::Operation::Service ? endpoint.responseTypeId
		                                                     : 0;
	}

	[[nodiscard]] const runtime::RuntimeEndpoint* find(descriptor::Category category,
	                                                   std::uint32_t id) const noexcept
	{
		for (const auto& endpoint : state_.schema.endpoints(category))
			if (endpoint.id == id)
				return &endpoint;
		return nullptr;
	}

	[[nodiscard]] bool contractsMatch(const EndpointBinding& binding) const noexcept
	{
		const auto* endpoint = find(binding.category_, binding.id_);
		if (!endpoint || endpoint->capabilities != binding.capabilities_ ||
		    permissionFor(binding.operation_, endpoint->capabilities) != client::Status::Ok)
			return false;
		TypeId request, response;
		contract(binding.operation_, *endpoint, request, response);
		const auto* requestType = state_.schema.type(request);
		const auto* responseType = state_.schema.type(response);
		return request == binding.requestType_ && response == binding.responseType_ &&
		       requestType && responseType && requestType->wireBytes == binding.requestBytes_ &&
		       responseType->wireBytes == binding.responseBytes_;
	}

	[[nodiscard]] DynamicResult complete(const EndpointBinding& endpoint,
	                                     const client::ResultView& operation) const noexcept
	{
		DynamicResult result{operation, ValueStatus::Stale, {}};
		if (!isCurrent(endpoint))
			return result;
		result.valueStatus = ValueStatus::NoValue;
		if (!operation.succeeded())
			return result;
		// A reply of another operation cannot be read as this one's (A2, G2);
		// TypeMismatch is for a schema whose types no longer match the binding.
		if (operation.operation != endpoint.operation_) {
			result.valueStatus = ValueStatus::InvalidPayload;
			return result;
		}
		if (!contractsMatch(endpoint)) {
			result.valueStatus = ValueStatus::TypeMismatch;
			return result;
		}
		if (endpoint.responseType_ == 0)
			return result;
		const auto value = state_.schema.view(endpoint.responseType_, operation.payload);
		if (!value) {
			result.valueStatus = ValueStatus::InvalidPayload;
			return result;
		}
		result.valueStatus = ValueStatus::Ok;
		result.value = value.value;
		return result;
	}

	template<class F>
	client::Submission submitOperation(client::Operation operation, const EndpointBinding& endpoint,
	                                   client::Input payload, F&& callback,
	                                   std::uint32_t timeoutMs) noexcept
	{
		const auto gate = submissionGate();
		if (gate != client::Status::Ok)
			return {gate, {}};
		if (endpoint.operation_ != operation)
			return {client::Status::InvalidArgument, {}};
		return submit(endpoint, payload, std::forward<F>(callback), timeoutMs);
	}

	client::Backend& backend_;
	detail::AdmissionState state_;
	Core core_;
	std::uint64_t epoch_ = 0;
	std::uint32_t lastSession_ = 0;
	bool closed_ = false, callbackActive_ = false, quiescent_ = true;
};

} // namespace telemetry::integration::dynamic
#endif // TELEMETRY_INTEGRATION_DYNAMIC_DYNAMIC_CLIENT_HPP
