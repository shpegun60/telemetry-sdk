/*
 * @file Discovery.hpp
 * @brief A device's descriptor and capability files found and read before admission: no Qt, no heap.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Before a client can be admitted it needs the device's descriptor, and for
 * ReadMany, Batch and pushes the capability files its session binds. This is
 * the sequential Resource discovery every host uses: list the files, stat and
 * read /telemetry/descriptor.bin, then, as the profile asks, check and write
 * /telemetry/session.bin and read /telemetry/read-many.bin and batch.bin. It
 * builds each raw Resource request (request()) and takes each reply (accept());
 * the transport, its framing and its timing stay the caller's. A client on a
 * microcontroller hands it a buffer for the descriptor (useBuffer()); a host
 * grows one (setStorage()) - the Qt transports do, through DescriptorBootstrap.
 * The capability records are kept in the object, 24 bytes each.
 *
 *   files::DescriptorDiscovery discovery;
 *   discovery.useBuffer(descriptorBuffer);
 *   discovery.resetOptionalEncoded(session);
 *   while (!discovery.complete()) {
 *       const auto built = discovery.request(tx);
 *       ... send tx.first(built.written), receive one reply ...
 *       if (!discovery.accept(reply))
 *           return discovery.refusal();
 *   }
 *   ... check discovery.descriptor()'s fingerprint, then admit the session ...
 */
#ifndef TELEMETRY_INTEGRATION_FILES_DISCOVERY_HPP
#define TELEMETRY_INTEGRATION_FILES_DISCOVERY_HPP
#pragma once

#include <resource/protocol/Packets.hpp>
#include <telemetry/type/WireTypes.hpp>
#include <wire/BatchWire.hpp>
#include <wire/ReadManyWire.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

namespace telemetry::integration::files {

// Public methods: the reset forms, storage and listing hooks, request, accept,
// and what discovery found or refused.
class DescriptorDiscovery {
public:
	// Why discovery refused a device.
	enum class Refusal : std::uint8_t {
		None,
		// A reply that does not follow the Resource protocol, or a broken list.
		Protocol,
		// The list is complete and has no /telemetry/descriptor.bin.
		NoDescriptor,
		// The device refused to stat or read the descriptor, or it is not readable.
		DescriptorUnreadable,
		// The descriptor's size is outside what a client accepts, or larger
		// than the storage given for it.
		DescriptorSize,
		// Reading the descriptor gave more or fewer bytes than its Stat size.
		DescriptorLength,
		// A ReadMany, Batch or session file is missing, malformed or refused.
		Capability
	};

	static constexpr std::size_t capabilityBytes = protocol::encoded::read_many::capabilityBytes;
	static_assert(capabilityBytes == protocol::encoded::batch::capabilityBytes);

	// Storage for the descriptor's size bytes, asked once its Stat says the
	// size; an empty or shorter span refuses it as DescriptorSize. It must
	// stay valid and unchanged until the next reset. A copy of a discovery
	// shares its storage and its hooks.
	using Storage = std::span<std::byte> (*)(void* context, std::size_t size) noexcept;
	// Each path the device lists, in its order, borrowed for the call.
	using Listed = void (*)(void* context, std::string_view path) noexcept;

	// The descriptor goes into buffer, at most its size; replaces a Storage hook.
	void useBuffer(std::span<std::byte> buffer) noexcept
	{
		buffer_ = buffer;
		storage_ = nullptr;
		storageContext_ = nullptr;
	}

	// A hook asked for the descriptor's storage; replaces a buffer.
	void setStorage(Storage storage, void* context) noexcept
	{
		buffer_ = {};
		storage_ = storage;
		storageContext_ = context;
	}

	void setListed(Listed listed, void* context) noexcept
	{
		listed_ = listed;
		listedContext_ = context;
	}

	// The Descriptor alone; requireReadMany also read-many.bin, refused as
	// Capability when the device lists none. The hooks stay.
	void reset(bool requireReadMany = false) noexcept
	{
		state_ = State{};
		state_.requireReadMany = requireReadMany;
	}

	// Optional named TCP profile. Both control/capability files must be present
	// together; their absence retains the Descriptor-only legacy contract.
	void resetOptionalReadMany(std::uint32_t requestedSession) noexcept
	{
		reset();
		state_.optionalReadMany = true;
		state_.requestedSession = requestedSession;
	}

	void resetOptionalEncoded(std::uint32_t requestedSession) noexcept
	{
		resetOptionalReadMany(requestedSession);
		state_.optionalBatch = true;
	}

	// A serial link (COBS over a UART) opens whatever profile the device
	// lists: the one TCP serves when it lists session.bin - requestedSession is
	// written there, as resetOptionalEncoded() does - else the older epoch
	// profile when it lists read-many.bin alone - the session is the one
	// read-many.bin names (epochSession()) - else the Descriptor alone,
	// refused as Capability when requireReadMany.
	void resetSerial(std::uint32_t requestedSession, bool requireReadMany = false) noexcept
	{
		resetOptionalEncoded(requestedSession);
		state_.serial = true;
		state_.serialRequireReadMany = requireReadMany;
	}

	// Whether the device chose the session (the epoch profile on a serial
	// link): read-many.bin names it. Meaningful once complete().
	[[nodiscard]] bool epochSession() const noexcept
	{
		return state_.epochSession;
	}

	[[nodiscard]] resource::protocol::Op operation() const noexcept
	{
		return state_.operation;
	}

	[[nodiscard]] bool complete() const noexcept
	{
		return state_.complete;
	}

	// The descriptor's bytes read so far; all of them once complete(). The
	// caller validates its fingerprint.
	[[nodiscard]] std::span<const std::byte> descriptor() const noexcept
	{
		return std::span<const std::byte>{state_.descriptor}.first(state_.descriptorReceived);
	}

	// The read-many.bin and batch.bin records as read, each empty until it is.
	// complete() also requires their canonical syntax when selected.
	[[nodiscard]] std::span<const std::byte> capability() const noexcept
	{
		return std::span<const std::byte>{state_.capability}.first(state_.capabilityReceived);
	}

	[[nodiscard]] std::span<const std::byte> batchCapability() const noexcept
	{
		return std::span<const std::byte>{state_.batchCapability}.first(
		    state_.batchCapabilityReceived);
	}

	// The next raw Resource request; BufferTooSmall once complete or when
	// output is too small.
	[[nodiscard]] resource::protocol::client::BuildResult
	request(std::span<std::byte> output) const noexcept
	{
		namespace rc = resource::protocol::client;
		using Op = resource::protocol::Op;
		const auto& s = state_;
		if (s.complete)
			return {rc::BuildStatus::BufferTooSmall, 0};
		if (s.operation == Op::List)
			return rc::makeList(output, s.cursor);
		if (s.writingSession) {
			std::array<std::byte, 4> bytes{};
			for (unsigned i = 0; i < 4; ++i)
				bytes[i] = std::byte((s.requestedSession >> (8 * i)) & 0xffu);
			return s.sessionIndex ? rc::makeWrite(output, *s.sessionIndex, 0, bytes, true)
			                      : rc::BuildResult{rc::BuildStatus::BufferTooSmall, 0};
		}
		const auto index = s.checkingSession ? s.sessionIndex
		                   : s.readingCapability
		                       ? (s.readingBatch ? s.batchIndex : s.capabilityIndex)
		                       : s.index;
		if (!index)
			return {rc::BuildStatus::BufferTooSmall, 0};
		return s.operation == Op::Stat ? rc::makeStat(output, *index)
		                               : rc::makeRead(output, *index, s.cursor);
	}

	// One reply to the last request(). False, with refusal() saying why,
	// when it refuses the device; only Protocol leaves the stream untrustworthy.
	[[nodiscard]] bool accept(std::span<const std::byte> bytes) noexcept
	{
		namespace rc = resource::protocol::client;
		using Op = resource::protocol::Op;
		auto& s = state_;
		if (s.complete)
			return refuse(Refusal::Protocol);
		if (s.operation == Op::List) {
			const auto reply = rc::parseList(bytes);
			if (!reply || reply.shortError || reply.response.status != resource::Status::Ok ||
			    ++s.pages > 4096 ||
			    reply.response.paths.size() >
			        std::numeric_limits<resource::Cursor>::max() - s.cursor ||
			    reply.response.next != s.cursor + reply.response.paths.size() ||
			    reply.response.next > std::numeric_limits<resource::FileIndex>::max())
				return refuse(Refusal::Protocol);
			auto index = s.cursor;
			for (const auto path : reply.response.paths) {
				if (listed_)
					listed_(listedContext_, path);
				// One path listed twice is a broken list, not a missing file.
				if (path == "/telemetry/descriptor.bin") {
					if (s.index)
						return refuse(Refusal::Protocol);
					s.index = static_cast<resource::FileIndex>(index);
				}
				if ((s.requireReadMany || s.optionalReadMany) &&
				    path == "/telemetry/read-many.bin") {
					if (s.capabilityIndex)
						return refuse(Refusal::Protocol);
					s.capabilityIndex = static_cast<resource::FileIndex>(index);
				}
				if (s.optionalReadMany && path == "/telemetry/session.bin") {
					if (s.sessionIndex)
						return refuse(Refusal::Protocol);
					s.sessionIndex = static_cast<resource::FileIndex>(index);
				}
				if (s.optionalBatch && path == "/telemetry/batch.bin") {
					if (s.batchIndex)
						return refuse(Refusal::Protocol);
					s.batchIndex = static_cast<resource::FileIndex>(index);
				}
				++index;
			}
			if (!reply.response.eof && reply.response.next == s.cursor)
				return refuse(Refusal::Protocol);
			s.cursor = reply.response.next;
			if (reply.response.eof) {
				s.listed = true;
				if (!s.index)
					return refuse(Refusal::NoDescriptor);
				if (s.serial && s.serialRequireReadMany && !s.capabilityIndex)
					return refuse(Refusal::Capability);
				if (s.serial && !s.sessionIndex) {
					// The epoch profile lists no batch.bin; one without
					// session.bin is a broken profile.
					if (s.batchIndex)
						return refuse(Refusal::Capability);
					s.optionalReadMany = s.optionalBatch = false;
					s.requireReadMany = s.epochSession = bool(s.capabilityIndex);
				}
				if ((s.requireReadMany && !s.capabilityIndex) ||
				    (s.optionalReadMany &&
				     (!s.requestedSession ||
				      bool(s.capabilityIndex || s.batchIndex) != bool(s.sessionIndex))))
					return refuse(Refusal::Capability);
				s.operation = Op::Stat;
			}
		} else if (s.operation == Op::Stat) {
			const auto reply = rc::parseStat(bytes);
			if (!reply)
				return refuse(Refusal::Protocol);
			if (s.checkingSession) {
				if (reply.shortError || reply.response.status != resource::Status::Ok ||
				    reply.response.size != 4 ||
				    !resource::has(reply.response.flags, resource::FileFlag::Writable))
					return refuse(Refusal::Capability);
				s.checkingSession = false;
				s.writingSession = true;
				s.operation = Op::Write;
				return true;
			}
			const auto unusable =
			    s.readingCapability ? Refusal::Capability : Refusal::DescriptorUnreadable;
			if (reply.shortError || reply.response.status != resource::Status::Ok ||
			    !resource::has(reply.response.flags, resource::FileFlag::Readable))
				return refuse(unusable);
			if (s.readingCapability
			        ? reply.response.size != capabilityBytes
			        : (reply.response.size < descriptorHeaderBytes ||
			           reply.response.size > telemetry::Limits::maxDescriptorBytes)) {
				if (!s.readingCapability)
					s.descriptorSize = reply.response.size;
				return refuse(s.readingCapability ? Refusal::Capability : Refusal::DescriptorSize);
			}
			s.size = reply.response.size;
			if (!s.readingCapability) {
				s.descriptorTotal = s.size;
				const auto storage =
				    storage_ ? storage_(storageContext_, static_cast<std::size_t>(s.size))
				             : buffer_;
				if (storage.size() < s.size) {
					s.descriptorSize = s.size;
					return refuse(Refusal::DescriptorSize);
				}
				s.descriptor = storage.first(static_cast<std::size_t>(s.size));
			}
			s.cursor = 0;
			s.cursorOnlyReads = 0;
			s.operation = Op::Read;
		} else if (s.operation == Op::Read) {
			const auto reply = rc::parseRead(bytes);
			if (!reply)
				return refuse(Refusal::Protocol);
			if (reply.shortError || reply.response.status != resource::Status::Ok)
				return refuse(s.readingCapability ? Refusal::Capability
				                                  : Refusal::DescriptorUnreadable);
			auto& received = s.readingCapability ? (s.readingBatch ? s.batchCapabilityReceived
			                                                       : s.capabilityReceived)
			                                     : s.descriptorReceived;
			const auto destination =
			    s.readingCapability
			        ? std::span<std::byte>{s.readingBatch ? s.batchCapability : s.capability}
			        : s.descriptor;
			const auto count = reply.response.data.size();
			const auto next = reply.response.next;
			// READ cursors are opaque provider state, independent of file size.
			// Bound storage by accumulated bytes and cursor-only progress by a
			// separate budget; neither arriving bytes nor cursor changes reset
			// the transport's absolute discovery deadline.
			// A device that answers without moving on is broken; one whose file
			// is longer or shorter than it listed has a broken file, and the
			// file itself is what a user downloads to see why.
			if (!reply.response.eof && count == 0 &&
			    (next == s.cursor || ++s.cursorOnlyReads > 4096))
				return refuse(Refusal::Protocol);
			if (received > s.size || count > s.size - received ||
			    (reply.response.eof && count != s.size - received))
				return refuse(s.readingCapability ? Refusal::Capability
				                                  : Refusal::DescriptorLength);
			for (std::size_t i = 0; i < count; ++i)
				destination[received + i] = reply.response.data[i];
			received += count;
			s.cursor = next;
			if (reply.response.eof) {
				if (!s.readingCapability && s.optionalReadMany &&
				    (s.capabilityIndex || s.batchIndex)) {
					s.checkingSession = true;
					s.operation = Op::Stat;
					s.cursor = 0;
					s.size = 0;
				} else if (!s.readingCapability && s.requireReadMany) {
					s.readingCapability = true;
					s.operation = Op::Stat;
					s.cursor = 0;
					s.size = 0;
				} else {
					if (s.readingCapability) {
						if (s.readingBatch) {
							const auto parsed =
							    protocol::encoded::batch::parseCapability(batchCapability());
							if (!parsed || parsed.value.session != s.requestedSession)
								return refuse(Refusal::Capability);
						} else {
							const auto parsed =
							    protocol::encoded::read_many::parseCapability(capability());
							if (!parsed ||
							    (s.optionalReadMany && parsed.value.session != s.requestedSession))
								return refuse(Refusal::Capability);
						}
						if (!s.readingBatch && s.batchIndex) {
							s.readingBatch = true;
							s.operation = Op::Stat;
							s.cursor = 0;
							s.size = 0;
							return true;
						}
					}
					s.complete = true;
				}
			}
		} else if (s.operation == Op::Write && s.writingSession) {
			const auto reply = rc::parseWrite(bytes, 4);
			if (!reply)
				return refuse(Refusal::Protocol);
			if (reply.shortError || reply.response.status != resource::Status::Ok ||
			    reply.response.consumed != 4 || !reply.response.complete ||
			    reply.response.next != 4)
				return refuse(Refusal::Capability);
			s.writingSession = false;
			s.readingCapability = true;
			s.readingBatch = !s.capabilityIndex;
			s.operation = Op::Stat;
			s.cursor = 0;
			s.size = 0;
		} else {
			return refuse(Refusal::Protocol);
		}
		return true;
	}

	// Why accept() refused, once it has. Only Protocol leaves the stream
	// untrustworthy; the others refuse telemetry on a device whose files were
	// listed correctly and can still be read.
	[[nodiscard]] Refusal refusal() const noexcept
	{
		return state_.refusal;
	}

	// Whether the whole list was read; files can be offered only then.
	[[nodiscard]] bool listed() const noexcept
	{
		return state_.listed;
	}

	// The descriptor's size when DescriptorSize refused it.
	[[nodiscard]] resource::FileSize descriptorSize() const noexcept
	{
		return state_.descriptorSize;
	}

	// Bytes of the descriptor read so far, and its size from Stat; both zero
	// until its Stat is answered.
	[[nodiscard]] std::uint64_t descriptorReceived() const noexcept
	{
		return state_.descriptorReceived;
	}

	[[nodiscard]] std::uint64_t descriptorTotal() const noexcept
	{
		return state_.descriptorTotal;
	}

private:
	static constexpr std::size_t descriptorHeaderBytes = 64;

	[[nodiscard]] bool refuse(Refusal reason) noexcept
	{
		state_.refusal = reason;
		return false;
	}

	struct State {
		std::span<std::byte> descriptor{};
		std::size_t descriptorReceived = 0;
		std::array<std::byte, capabilityBytes> capability{}, batchCapability{};
		std::size_t capabilityReceived = 0, batchCapabilityReceived = 0;
		Refusal refusal = Refusal::None;
		resource::FileSize descriptorSize = 0;
		std::uint64_t descriptorTotal = 0;
		bool listed = false;
		std::optional<resource::FileIndex> index, capabilityIndex, batchIndex, sessionIndex;
		resource::Cursor cursor = 0;
		resource::FileSize size = 0;
		unsigned pages = 0, cursorOnlyReads = 0;
		resource::protocol::Op operation = resource::protocol::Op::List;
		bool complete = false, requireReadMany = false, readingCapability = false;
		bool optionalReadMany = false, checkingSession = false, writingSession = false;
		bool optionalBatch = false, readingBatch = false;
		bool serial = false, serialRequireReadMany = false, epochSession = false;
		std::uint32_t requestedSession = 0;
	};

	State state_{};
	std::span<std::byte> buffer_{};
	Storage storage_ = nullptr;
	void* storageContext_ = nullptr;
	Listed listed_ = nullptr;
	void* listedContext_ = nullptr;
};

} // namespace telemetry::integration::files

#endif // TELEMETRY_INTEGRATION_FILES_DISCOVERY_HPP
