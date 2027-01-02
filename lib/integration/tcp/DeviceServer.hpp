/*
 * @file DeviceServer.hpp
 * @brief A Model served over TCP or a frame link (UART), ready to use: one object, no heap.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * What a device needs to be opened by the SDK's hosts - the Qt
 * ConnectionSession, the CLI, the client - over a TCP byte stream: the packed
 * descriptor, a Workspace, the EncodedProfile (session.bin, read-many.bin,
 * batch.bin), the application's own files, optional pushes (subscribe.bin)
 * and the Server, built together and kept in the right order. It owns no
 * socket and no task: the application feeds it bytes and sends what it gives.
 * A link that delimits its own frames - COBS over a UART - feeds
 * receiveFrame() instead of receive(), one frame at a time; the profile is
 * the same, so a host opens it the same way. Such a link has no accept():
 * a host's write of session.bin begins its connection.
 *
 *   resource::telemetry::v3::IdentityFile identity;     // doc/user/GettingStarted.md, step 11
 *   tcp::DeviceServer<model, {.files = 2, .pushFields = 32}> server{
 *       resource::file(telemetry::protocol::identity::path, identity),
 *       resource::file("/logs/events.csv", eventLog)};
 *   server.accept();                                    // a connection was accepted
 *   const auto fed = server.receive(chunk);             // fed.consumed bytes taken
 *   for (auto out = server.outgoing(nowMs); !out.empty(); out = server.outgoing(nowMs)) {
 *       socketSend(out);                                // a reply first, else a push
 *       server.sent();
 *   }
 *
 *   if (const auto frame = cobsReceived())              // a UART: one decoded frame
 *       (void)server.receiveFrame(frame);               // then outgoing()/sent() as above
 *
 * With a Modbus map (doc/ModbusMap.md), .modbus = true takes the Modbus
 * server first and lists its /telemetry/modbus.bin after the telemetry's
 * files; with TELEMETRY_MODBUS at 0 the option is accepted and lists nothing:
 *
 *   telemetry::modbus::Server<modbusMap> modbus;
 *   tcp::DeviceServer<model, {.files = 1, .modbus = true}> server{
 *       modbus, resource::file("/logs/events.csv", eventLog)};
 *
 * Every part stays reachable (profile(), server(), push()) for those who want
 * them; nothing here is required to use the SDK.
 */
#ifndef TELEMETRY_INTEGRATION_TCP_DEVICE_SERVER_HPP
#define TELEMETRY_INTEGRATION_TCP_DEVICE_SERVER_HPP
#pragma once

#include <integration/encoded/ListEndpoint.hpp>
#include <integration/tcp/EncodedProfile.hpp>
#include <integration/tcp/Server.hpp>
#include <resource/FileSystem.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace telemetry::integration::tcp {

// What a DeviceServer holds, chosen at compile time.
struct DeviceServerOptions {
	// The largest request it takes and the largest reply it builds, in bytes,
	// the frame's header included. read-many.bin and batch.bin announce what they
	// leave for a body, so a host splits what does not fit.
	std::size_t rxBytes = 512;
	std::size_t txBytes = 2048;
	// How many files of the application's own follow the telemetry's, in the
	// order the constructor takes them.
	std::size_t files = 0;
	// How many values a host may have pushed at once: whole Fields, members of a struct,
	// elements of an array, or several of them that stand together as one; 12 bytes and a
	// half of RAM each. 0 serves no subscribe.bin. A host built before SDK 1.8.0 polls them.
	std::size_t pushFields = 0;
	// The largest push frame: 41 bytes, the values, and two to three bits for each of them.
	std::size_t pushBytes = protocol::encoded::subscribe::defaultPushBytes;
	// The constructor takes a Modbus server first and lists its modbus.bin.
	bool modbus = false;
	// This link serves only what fits its buffers, on purpose: one Model over a
	// large link and a small one. false: a buffer too small for any one Field,
	// Command or Service of the Model does not compile.
	bool partOfModel = false;
	// The largest Field of which a part may be pushed, a member or some elements. 0: one that
	// fits txBytes, for its parts are cut in the buffer of the replies. A larger one needs a
	// buffer of this size of its own: 4,096 for the elements of a float[1024].
	std::size_t partBytes = 0;
	// How many lists of values a host may have at once, each of pushFields of them and with a
	// period of its own. The SDK's own session has one; a host of your own may have more.
	std::size_t pushLists = 1;
};

// Why a DeviceServer answers nothing: a Server fault, or push limits that make
// no capability. None for one built right.
enum class DeviceServerFault : std::uint8_t {
	None,
	EmptyBuffer,
	BuffersOverlap,
	TableOrder,
	ProfileInBuffer,
	// pushFields or pushBytes make no subscribe.bin a host could use.
	PushLimits
};

namespace detail {
// The push part, present only when the device pushes.
template<std::size_t Fields, std::size_t Bytes, std::size_t PartBytes, std::size_t Lists>
struct DevicePushes {
	using Endpoint = encoded::BasicListEndpoint<Fields, Lists>;

	// reply: the server's buffer for its replies, free whenever a push is made.
	DevicePushes(ModelView model, Workspace& workspace, std::span<std::byte> reply,
	             std::size_t rxBytes) noexcept
	    : endpoint(model, buffer, PartBytes > reply.size() ? std::span<std::byte>(parts) : reply,
	               workspace, limits(rxBytes))
	{}

	// A list comes in pieces as long as one request takes.
	static constexpr typename Endpoint::Limits limits(std::size_t rxBytes) noexcept
	{
		typename Endpoint::Limits result{};
		constexpr std::size_t header = resource::protocol::wire::writeRequestHeaderSize;
		const auto piece = rxBytes > header ? rxBytes - header : 0;
		result.pieceBytes = static_cast<std::uint16_t>(piece < 0xffff ? piece : 0xffff);
		return result;
	}

	// The files were listed from the start (list), or a request of the session
	// or another one of a file came.
	void heard(bool list, bool ofSession) noexcept
	{
		if (ofSession)
			quiet = false;
		else if (list)
			quiet = true;
		counting = false;
	}

	// Whether a push due now is held back. The quiet runs from the first moment
	// the line is free after the last file request, so what a slow line takes
	// to send the reply is not part of it.
	[[nodiscard]] bool held(std::uint32_t now, bool writable) noexcept
	{
		if (!quiet)
			return false;
		if (!counting || !writable) {
			counting = writable;
			since = now;
		} else if (now - since >= quietMs) {
			quiet = false;
		}
		return quiet;
	}

	// Longer than a host waits between two requests of its opening.
	static constexpr std::uint32_t quietMs = 1000;

	std::array<std::byte, Bytes> buffer{};
	std::array<std::byte, PartBytes> parts{};
	Endpoint endpoint;
	std::uint32_t since = 0;
	bool quiet = false;
	bool counting = false; // since holds
};

template<std::size_t Bytes, std::size_t PartBytes, std::size_t Lists>
struct DevicePushes<0, Bytes, PartBytes, Lists> {
	DevicePushes(ModelView, Workspace&, std::span<std::byte>, std::size_t) noexcept
	{}
};

// The largest request and reply bodies a capability file names.
struct BodyLimits {
	std::uint16_t request = 0;
	std::uint16_t reply = 0;
};

// What buffers of rx and tx bytes leave for a body after the frame's header, at
// most the protocol's own. When either is too small for the least a capability
// may name, both limits are that least: no ReadMany of a Field fits it, nor any
// Batch item with an argument or a value, so a host sends none.
[[nodiscard]] constexpr BodyLimits bodyLimits(std::size_t rx, std::size_t tx, BodyLimits least,
                                              BodyLimits most) noexcept
{
	constexpr std::size_t header = protocol::encoded::headerBytes;
	if (rx < header + least.request || tx < header + least.reply)
		return least;
	return {rx - header < most.request ? static_cast<std::uint16_t>(rx - header) : most.request,
	        tx - header < most.reply ? static_cast<std::uint16_t>(tx - header) : most.reply};
}

// What a buffer must hold whole. The compiler prints it beside the sizes when
// a buffer is too small, so the reader sees what asks for the bytes.
enum class LargestFrame : std::uint8_t {
	SmallestBatch, // what batch.bin may name at the least
	FieldWrite,
	FieldRead,
	Command,
	ServiceRequest,
	ServiceReply
};

struct BufferNeed {
	std::size_t bytes = 0;
	LargestFrame what = LargestFrame::SmallestBatch;

	constexpr void raise(std::size_t payload, LargestFrame cause) noexcept
	{
		if (protocol::encoded::headerBytes + payload > bytes) {
			bytes = protocol::encoded::headerBytes + payload;
			what = cause;
		}
	}
};

// The largest single request a host may send for this Model: a Batch or a
// ReadMany is split to what the device announces, one write or call is not.
template<const auto& model>
[[nodiscard]] consteval BufferNeed largestRequest() noexcept
{
	using Fields = typename std::remove_cvref_t<decltype(model)>::FieldCatalogs;
	BufferNeed need;
	need.raise(protocol::encoded::batch::minRequestPayload, LargestFrame::SmallestBatch);
	const auto fields = model.fieldIndex();
	for (std::uint32_t group = 0; group < fields.count(); ++group)
		for (std::uint32_t entry = 0; entry < fields.catalogs()[group].count; ++entry)
			if (::telemetry::descriptor::detail::Writable<Fields>::at(group, entry))
				need.raise(fields.catalogs()[group].entries[entry].wireBytes,
				           LargestFrame::FieldWrite);
	need.raise(model.maxCommandRequestWireSize(), LargestFrame::Command);
	need.raise(model.maxServiceRequestWireSize(), LargestFrame::ServiceRequest);
	return need;
}

template<const auto& model>
[[nodiscard]] consteval BufferNeed largestReply() noexcept
{
	BufferNeed need;
	need.raise(protocol::encoded::batch::minReplyPayload, LargestFrame::SmallestBatch);
	need.raise(model.maxFieldWireSize(), LargestFrame::FieldRead);
	need.raise(model.maxServiceResponseWireSize(), LargestFrame::ServiceReply);
	return need;
}

// The numbers are template arguments, so every compiler shows them with the
// refusal: the bytes given, the bytes needed and what needs them.
template<std::size_t given, std::size_t needed, LargestFrame what>
struct RxBytes : std::true_type {
	static_assert(given >= needed,
	              "DeviceServerOptions::rxBytes is too small for this Model. See RxBytes<given, "
	              "needed, what> in this message: give it the bytes needed, or .partOfModel = true "
	              "when this link is meant to serve only what fits");
};

template<std::size_t given, std::size_t needed, LargestFrame what>
struct TxBytes : std::true_type {
	static_assert(given >= needed,
	              "DeviceServerOptions::txBytes is too small for this Model. See TxBytes<given, "
	              "needed, what> in this message: give it the bytes needed, or .partOfModel = true "
	              "when this link is meant to serve only what fits");
};

template<const auto& model, std::size_t rx, std::size_t tx, bool pushes>
struct BuffersServe {
	static constexpr BufferNeed request = largestRequest<model>();
	static constexpr BufferNeed reply = largestReply<model>();
	static constexpr bool value = RxBytes<rx, request.bytes, request.what>::value &&
	                              TxBytes<tx, reply.bytes, reply.what>::value;
};
} // namespace detail

// Public methods:
// - DeviceServer(): Build every part for the Model; the application's files in order.
// - accept(): Start over for a newly accepted connection.
// - receive(): Take stream bytes; at most one request at a time.
// - receiveFrame(): Take one frame of a frame link (UART); a new host's session.bin accepts.
// - outgoing()/sent(): The next bytes to send - a reply first, else a due push - and their handoff.
// - close()/closed(): End the connection's service.
// - fault(): Why it answers nothing, if it was built wrong.
// - session(): The connection's session, once the host has chosen it.
// - profile()/server()/push(): The parts, for those who want them.
template<const auto& model, DeviceServerOptions options = {}>
class DeviceServer {
	static constexpr bool pushes = options.pushFields != 0;
	static constexpr bool modbusFile = options.modbus && TELEMETRY_MODBUS != 0;
	static constexpr std::size_t systemFiles = 4;
	static constexpr std::size_t fileCount =
	    systemFiles + (pushes ? 1 : 0) + (modbusFile ? 1 : 0) + options.files;
	static_assert(options.rxBytes != 0 && options.txBytes != 0,
	              "A DeviceServer needs both buffers");
	// The write of a list's head, or of one item behind it.
	static_assert(!pushes || options.rxBytes >= resource::protocol::wire::writeRequestHeaderSize +
	                                                protocol::encoded::lists::listHeaderBytes,
	              "Pushes need 36 bytes of rxBytes at the least");
	static_assert(options.pushBytes > protocol::encoded::headerBytes,
	              "A push frame must hold its header and a body");
	// Whatever one request or reply of this Model takes, the buffers hold.
	static_assert(std::conditional_t<
	              options.partOfModel, std::true_type,
	              detail::BuffersServe<model, options.rxBytes, options.txBytes, pushes>>::value);
	static constexpr detail::BodyLimits batchLimits = detail::bodyLimits(
	    options.rxBytes, options.txBytes,
	    {protocol::encoded::batch::minRequestPayload, protocol::encoded::batch::minReplyPayload},
	    {protocol::encoded::batch::maxRequestPayload, protocol::encoded::batch::maxReplyPayload});
	static constexpr detail::BodyLimits readManyLimits =
	    detail::bodyLimits(options.rxBytes, options.txBytes,
	                       {protocol::encoded::read_many::minRequestPayload,
	                        protocol::encoded::read_many::minReplyPayload},
	                       {protocol::encoded::read_many::maxRequestPayload,
	                        protocol::encoded::read_many::maxReplyPayload});

public:
	// The descriptor the hosts read, packed once into constant storage.
	static constexpr auto descriptor = ::telemetry::descriptor::Descriptor{model};
	static constexpr auto packedDescriptor = ::telemetry::descriptor::packDescriptor<descriptor>();

	// The application's own files, after descriptor.bin, session.bin,
	// read-many.bin, batch.bin and - with pushes - subscribe.bin. Their
	// providers are borrowed and stay alive at stable addresses.
	template<class... Entry>
	    requires(!options.modbus && sizeof...(Entry) == options.files &&
	             (std::same_as<Entry, resource::FileEntry> && ...))
	explicit DeviceServer(Entry... files) noexcept
	    : profile_(announced()), pushes_(model.view(), workspace_, tx_, options.rxBytes),
	      table_(table(files...)),
	      server_(model.view(), workspace_, profile_, table_.view(), rx_, tx_)
	{
		settle();
	}

	// .modbus = true: the Modbus server first (a telemetry::modbus::Server of
	// a map of this Model), borrowed and alive at a stable address; its
	// modbus.bin follows the telemetry's files, before the application's.
	template<class Modbus, class... Entry>
	    requires(options.modbus && sizeof...(Entry) == options.files &&
	             (std::same_as<Entry, resource::FileEntry> && ...) &&
	             requires(Modbus& server) { server.file(); })
	explicit DeviceServer(Modbus& modbus, Entry... files) noexcept
	    : profile_(announced()), pushes_(model.view(), workspace_, tx_, options.rxBytes),
	      table_(modbusTable(modbus, files...)),
	      server_(model.view(), workspace_, profile_, table_.view(), rx_, tx_)
	{
		settle();
	}

	DeviceServer(const DeviceServer&) = delete;
	DeviceServer& operator=(const DeviceServer&) = delete;
	DeviceServer(DeviceServer&&) = delete;
	DeviceServer& operator=(DeviceServer&&) = delete;

	// A connection was accepted: everything starts over - no session, no
	// subscription, nothing received or waiting to be sent. Call it before the
	// connection's first bytes, once the transport has let go of what
	// outgoing() last gave.
	void accept() noexcept
	{
		out_ = {};
		replying_ = false;
		if constexpr (pushes) {
			pushes_.endpoint.end();
			pushes_.quiet = false;
		}
		profile_.reset();
		server_.reset();
	}

	// Bytes from the connection, a chunk of any size. It takes at most one
	// request: consumed says how many bytes; with a reply still to send it
	// takes none (Blocked). Feed the rest after sent().
	[[nodiscard]] FeedResult receive(Input bytes) noexcept
	{
		// A subscription is written as a file of the session, so the push
		// endpoint learns the session before the request that may write it.
		if constexpr (pushes)
			pushes_.endpoint.bind(server_.session());
		return server_.receive(bytes);
	}

	// One frame from a link that delimits its own (COBS over a UART): one
	// whole request, refused without a reply when it is not. Such a link has
	// no connection to accept. A host writes session.bin once a connection, so
	// a second write of it is the next host: it starts over as accept() does
	// and is taken as the first. A Resource LIST from cursor 0 is not: a host
	// lists the files whenever it likes. It may be the next host's first
	// request, though, so it quiets the pushes of the session until a request
	// of that session comes, or for about a second after the last file request.
	// While a reply or a push still waits to be sent neither is taken (Blocked,
	// consumed 0): offer the frame again after sent(). After close() a LIST
	// from cursor 0 opens the server again.
	[[nodiscard]] FeedResult receiveFrame(Input frame) noexcept
	{
		const bool list = listsFromStart(frame);
		const bool next = !server_.closed() && server_.session() != 0 && choosesSession(frame);
		if (list || next) {
			if (!out_.empty() || !server_.reply().empty())
				return {Status::Blocked, 0};
			if (next || server_.closed())
				accept();
		}
		if constexpr (pushes)
			pushes_.endpoint.bind(server_.session());
		const auto fed = server_.receiveFrame(frame);
		if constexpr (pushes)
			if (fed.status == Status::Ready)
				pushes_.heard(list, frame[0] == encodedMark || writesFile(frame, systemFiles));
		return fed;
	}

	// What to send next: the reply to the last request first, else a push that
	// is due, else nothing. The bytes stay valid and unchanged until sent();
	// until then the same bytes come back. writable false: the transport takes
	// nothing now - no reply is lost, and a push falling due waits for the next
	// call, where it carries the values of that moment. One that waits a whole
	// period is missed, and the host sees it in the sequence.
	[[nodiscard]] Input outgoing(std::uint32_t nowMs, bool writable = true) noexcept
	{
		if (!out_.empty())
			return writable ? out_ : Input{};
		if (server_.closed())
			return {};
		if (const auto reply = server_.reply(); !reply.empty()) {
			if (!writable)
				return {};
			out_ = reply;
			replying_ = true;
			return out_;
		}
		if constexpr (pushes) {
			pushes_.endpoint.bind(server_.session());
			const bool held = pushes_.held(nowMs, writable);
			const auto push = pushes_.endpoint.pump(nowMs, writable && !held);
			if (!push.empty()) {
				out_ = push;
				return out_;
			}
		}
		return {};
	}

	// The transport has taken a copy of what outgoing() gave (or is done with it).
	void sent() noexcept
	{
		if (replying_)
			server_.releaseReply();
		replying_ = false;
		out_ = {};
	}

	// The connection is over: nothing more is taken or given until accept().
	void close() noexcept
	{
		server_.close();
		if constexpr (pushes)
			pushes_.endpoint.end();
		out_ = {};
		replying_ = false;
	}

	[[nodiscard]] bool closed() const noexcept
	{
		return server_.closed();
	}

	[[nodiscard]] DeviceServerFault fault() const noexcept
	{
		return fault_;
	}

	[[nodiscard]] std::uint32_t session() const noexcept
	{
		return server_.session();
	}

	EncodedProfile& profile() noexcept
	{
		return profile_;
	}

	Server& server() noexcept
	{
		return server_;
	}

	// The push endpoint, when the device pushes.
	auto& push() noexcept
	    requires pushes
	{
		return pushes_.endpoint;
	}

	[[nodiscard]] resource::FileSystemView files() const noexcept
	{
		return table_.view();
	}

private:
	// The profile of this Model, its files announcing these buffers. Built in
	// place: it is neither copied nor moved.
	[[nodiscard]] static EncodedProfile announced() noexcept
	{
		return EncodedProfile{std::span<const std::byte>(packedDescriptor),
		                      descriptor.fingerprint(),
		                      protocol::encoded::batch::maxItems,
		                      batchLimits.request,
		                      batchLimits.reply,
		                      protocol::encoded::read_many::maxItems,
		                      readManyLimits.request,
		                      readManyLimits.reply};
	}

	// The first byte of an Encoded request; a file request begins with its Op.
	static constexpr std::byte encodedMark{0x54};
	// The places of the profile's session.bin and, behind its files, subscribe.bin.
	static constexpr resource::FileIndex sessionFile = 1;

	// A LIST from cursor 0: the first request of every host's discovery, and of
	// a host that reads its list of files again.
	[[nodiscard]] static bool listsFromStart(Input frame) noexcept
	{
		return frame.size() == resource::protocol::wire::listRequestSize &&
		       frame[0] == std::byte(resource::protocol::Op::List) && zeros(frame.subspan(1));
	}

	// A WRITE to this file: the Op, then its index.
	[[nodiscard]] static bool writesFile(Input frame, resource::FileIndex file) noexcept
	{
		return frame.size() >= resource::protocol::wire::writeRequestHeaderSize &&
		       frame[0] == std::byte(resource::protocol::Op::Write) &&
		       frame[1] == std::byte(file) && zeros(frame.subspan(2, 3));
	}

	// A write of session.bin that a connection's first may be: the whole file in
	// one request - cursor 0, final, four bytes - and a session that is not zero.
	// Another one is refused by the file, and the session goes on.
	[[nodiscard]] static bool choosesSession(Input frame) noexcept
	{
		constexpr std::size_t header = resource::protocol::wire::writeRequestHeaderSize;
		return frame.size() == header + 4 && writesFile(frame, sessionFile) &&
		       zeros(frame.subspan(5, 8)) && frame[13] == std::byte{1} &&
		       frame[14] == std::byte{4} && frame[15] == std::byte{0} &&
		       !zeros(frame.subspan(header));
	}

	[[nodiscard]] static bool zeros(Input bytes) noexcept
	{
		for (const auto byte : bytes)
			if (byte != std::byte{0})
				return false;
		return true;
	}

	void settle() noexcept
	{
		fault_ = static_cast<DeviceServerFault>(server_.fault());
		if constexpr (pushes) {
			if (fault_ == DeviceServerFault::None && !pushes_.endpoint.valid()) {
				fault_ = DeviceServerFault::PushLimits;
				server_.close();
			}
		}
	}

	template<class Modbus, class... Entry>
	resource::FileSystem<fileCount> modbusTable(Modbus& modbus, Entry... files) noexcept
	{
		if constexpr (modbusFile)
			return table(resource::file("/telemetry/modbus.bin", modbus.file()), files...);
		else
			return table(files...);
	}

	template<class... Entry>
	resource::FileSystem<fileCount> table(Entry... files) noexcept
	{
		if constexpr (pushes)
			return resource::filesystem(profile_.systemFiles(), pushes_.endpoint.file(), files...);
		else
			return resource::filesystem(profile_.systemFiles(), files...);
	}

	// One Workspace for requests and pushes: a push is read between replies,
	// never during one.
	alignas(std::max_align_t) std::array<std::byte, model.maxScratch()> scratch_{};
	Workspace workspace_{scratch_};
	EncodedProfile profile_;
	detail::DevicePushes<options.pushFields, options.pushBytes,
	                     (options.partBytes > options.txBytes ? options.partBytes : 0),
	                     options.pushLists>
	    pushes_;
	resource::FileSystem<fileCount> table_;
	std::array<std::byte, options.rxBytes> rx_{};
	std::array<std::byte, options.txBytes> tx_{};
	Server server_;
	Input out_{};
	bool replying_ = false;
	DeviceServerFault fault_ = DeviceServerFault::None;
};
} // namespace telemetry::integration::tcp
#endif // TELEMETRY_INTEGRATION_TCP_DEVICE_SERVER_HPP
