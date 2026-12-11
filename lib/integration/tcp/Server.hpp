/*
 * @file Server.hpp
 * @brief One-connection native TCP adapter to existing Resource and Encoded dispatchers.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * One application owner serializes ingress, model/workspace access and closure.
 * Never from an interrupt: an ISR queues the bytes, the owner loop calls
 * receive() or receiveFrame() (TELEMETRY_ASSERT_OWNER() checks it if defined).
 * A byte stream (TCP) feeds receive(); a link that delimits its own frames
 * (COBS over a UART) feeds receiveFrame(), one request per frame.
 * The adapter creates no socket, task, heap allocation or execution queue.
 * Borrowed storage remains alive through all actual transport TX/RX completion.
 */
#ifndef TELEMETRY_INTEGRATION_TCP_SERVER_HPP
#define TELEMETRY_INTEGRATION_TCP_SERVER_HPP
#pragma once

#include <integration/tcp/Framing.hpp>
#include <integration/tcp/ReadManyProfile.hpp>
#include <integration/encoded/Dispatcher.hpp>
#include <resource/protocol/Protocol.hpp>
#include <telemetry/Config.hpp>
#include <type_traits>

namespace telemetry::integration::tcp {
class EncodedProfile;

// Why a Server closed itself when it was built: it answers nothing then, and
// receive() says Closed. None for a Server built right.
enum class ServerFault : std::uint8_t {
	None,
	// The receive or the reply buffer is empty.
	EmptyBuffer,
	// The receive buffer, the reply buffer and the Workspace's storage share bytes.
	BuffersOverlap,
	// The file table does not begin with the profile's own files, in their order.
	TableOrder,
	// The profile object lies inside a buffer or the Workspace's storage.
	ProfileInBuffer
};

// Public methods:
// - Server(): Borrow one stable Model, Workspace, file table and disjoint RX/TX buffers.
// - receive(): Assemble one request and dispatch only when a complete reply fits.
// - receiveFrame(): Dispatch one request a frame link delivered whole; a refusal keeps it open.
// - reply()/releaseReply(): Borrow and retire the single pending reply after transport handoff.
// - close()/closed(): Revoke ingress without claiming physical buffer release.
// - reset(): Serve a new connection on the same objects.
// - fault(): Why the Server closed itself when it was built.
// - session()/lastRequestId(): Inspect connection-bound Encoded replay guards.
class Server {
public:
	Server(ModelView model, Workspace& workspace, resource::FileSystemView files, Output rx,
	       Output tx) noexcept
	    : model_(model), workspace_(workspace), files_(files), reader_(rx), tx_(tx)
	{
		if (rx.empty() || tx.empty())
			refuse(ServerFault::EmptyBuffer);
		else if (buffersOverlap(rx, tx) || buffersOverlap(rx, workspace.storage()) ||
		         buffersOverlap(tx, workspace.storage()))
			refuse(ServerFault::BuffersOverlap);
	}

	// Explicit optional profile; its Resource providers bind a nonzero session
	// once before Encoded traffic. No Resource callback reenters this Server.
	Server(ModelView model, Workspace& workspace, ReadManyProfile& profile, Output rx,
	       Output tx) noexcept
	    : Server(model, workspace, profile.files(), rx, tx)
	{
		configureProfile(profile, rx);
	}

	template<class Profile>
	    requires std::is_same_v<Profile, EncodedProfile>
	Server(ModelView model, Workspace& workspace, Profile& profile, Output rx, Output tx) noexcept
	    : Server(model, workspace, profile.files(), rx, tx)
	{
		configureProfile(profile, rx);
	}

	// A profile with the application's own files after its system ones: files
	// is a table that begins with profile.systemFiles(), in their order (see
	// resource::filesystem). A table that does not is refused: the Server
	// closes, as with overlapping buffers. The Server borrows the table: it, the
	// profile and every provider in it stay alive at stable addresses for the
	// Server's lifetime, as with the plain file table.
	template<class Profile>
	    requires(std::is_same_v<Profile, EncodedProfile> ||
	             std::is_same_v<Profile, ReadManyProfile>)
	Server(ModelView model, Workspace& workspace, Profile& profile, resource::FileSystemView files,
	       Output rx, Output tx) noexcept
	    : Server(model, workspace, files, rx, tx)
	{
		const auto system = profile.files();
		bool begins = files.size() >= system.size();
		for (std::size_t i = 0; begins && i < system.size(); ++i)
			begins = files.path(static_cast<resource::FileIndex>(i)) ==
			         system.path(static_cast<resource::FileIndex>(i));
		if (!begins) {
			refuse(ServerFault::TableOrder);
			return;
		}
		configureProfile(profile, rx);
	}

	Server(const Server&) = delete;
	Server& operator=(const Server&) = delete;
	Server(Server&&) = delete;
	Server& operator=(Server&&) = delete;

	[[nodiscard]] FeedResult receive(Input bytes) noexcept
	{
		TELEMETRY_ASSERT_OWNER();
		if (closed_)
			return {Status::Closed, 0};
		if (handling_)
			return {Status::Reentrant, 0};
		if (txBytes_ != 0)
			return {Status::Blocked, 0};
		auto result = reader_.feed(bytes);
		if (result.status != Status::Ready) {
			if (reader_.failed())
				close();
			return result;
		}
		result.status = dispatch();
		if (result.status != Status::Ready)
			close();
		return result;
	}

	// One whole request in one frame, as a link that delimits its own frames
	// (COBS over a UART) delivers it. A frame that is not exactly one
	// well-formed request, or a request the dispatchers refuse, gets no reply
	// and the Server stays open: there is no stream to lose its place in, so
	// the next frame starts clean. consumed is the whole frame, or 0 when
	// Closed, Reentrant or Blocked (a reply still waits: offer it again later).
	[[nodiscard]] FeedResult receiveFrame(Input frame) noexcept
	{
		TELEMETRY_ASSERT_OWNER();
		if (closed_)
			return {Status::Closed, 0};
		if (handling_)
			return {Status::Reentrant, 0};
		if (txBytes_ != 0)
			return {Status::Blocked, 0};
		reader_.reset();
		const auto fed = reader_.feed(frame);
		auto status = fed.status;
		if (status == Status::NeedMore || (status == Status::Ready && fed.consumed != frame.size()))
			status = Status::Invalid; // cut short, or more than one request
		if (status == Status::Ready)
			status = dispatch();
		if (closed_)
			return {Status::Closed, frame.size()};
		if (status != Status::Ready)
			reader_.reset();
		return {status, frame.size()};
	}

	[[nodiscard]] Input reply() const noexcept
	{
		return !closed_ ? Input{tx_}.first(txBytes_) : Input{};
	}

	void releaseReply() noexcept
	{
		txBytes_ = 0;
	}

	void close() noexcept
	{
		closed_ = true;
		reader_.close();
		txBytes_ = 0;
	}

	[[nodiscard]] bool closed() const noexcept
	{
		return closed_;
	}

	// A new connection on the same objects: no session, no request seen, no
	// reply pending, the reader empty and open again. The transport no longer
	// borrows reply(). With a profile, reset the profile too (DeviceServer's
	// accept() does both). A Server that closed itself when it was built stays
	// closed: see fault().
	void reset() noexcept
	{
		if (fault_ != ServerFault::None || handling_)
			return;
		closed_ = false;
		txBytes_ = 0;
		session_ = 0;
		lastRequestId_ = 0;
		reader_.reset();
	}

	[[nodiscard]] ServerFault fault() const noexcept
	{
		return fault_;
	}

	// The connection's session: the one its first Encoded request carried,
	// or - with a profile - the one session.bin bound before that request,
	// so a subscribe.bin write may come first (doc/DevicePushedValues.md).
	[[nodiscard]] std::uint32_t session() const noexcept
	{
		if (session_ == 0 && profile_ && profileOps_->bound(profile_))
			return profileOps_->session(profile_);
		return session_;
	}

	[[nodiscard]] std::uint32_t lastRequestId() const noexcept
	{
		return lastRequestId_;
	}

private:
	// Dispatch the request the reader holds: Ready with the reply in tx_ and
	// the reader released, or why there is no reply.
	[[nodiscard]] Status dispatch() noexcept
	{
		handling_ = true;
		const auto request = reader_.frame();
		auto status = Status::Ready;
		std::size_t written = 0;
		if (request[0] == std::byte{0x54}) {
			const auto parsed = protocol::encoded::parse(request);
			if (!parsed || parsed.header.reply ||
			    (profile_ && (!profileOps_->bound(profile_) ||
			                  parsed.header.session != profileOps_->session(profile_))) ||
			    (session_ != 0 && parsed.header.session != session_) ||
			    parsed.header.requestId <= lastRequestId_) {
				status = Status::Invalid;
			} else {
				if (profile_)
					profileOps_->freeze(profile_);
				if (session_ == 0)
					session_ = parsed.header.session;
				lastRequestId_ = parsed.header.requestId;
				const auto dispatched =
				    profile_ ? profileOps_->dispatch(model_, workspace_, session_, request, tx_,
				                                     profile_)
				             : encoded::dispatchEncoded(model_, workspace_, session_, request, tx_);
				if (dispatched)
					written = dispatched.written;
				else
					status = dispatched.status == encoded::EncodedDispatchStatus::BufferTooSmall
					             ? Status::TooLarge
					             : Status::Invalid;
			}
		} else {
			const auto dispatched = resource::protocol::process(files_, request, tx_);
			written = dispatched.written;
			// A short malformed-request reply has no unambiguous stream boundary;
			// a frame link keeps the same rule, so a host sees one behaviour.
			if (written <= 1) {
				written = 0;
				status = Status::Invalid;
			}
		}
		handling_ = false;
		if (closed_)
			return Status::Closed;
		if (status == Status::Ready && written == 0)
			status = Status::Invalid;
		if (status != Status::Ready)
			return status;
		txBytes_ = written;
		reader_.release();
		return Status::Ready;
	}

	ModelView model_;
	Workspace& workspace_;
	resource::FileSystemView files_;
	FrameReader reader_;
	Output tx_;
	std::size_t txBytes_ = 0;
	std::uint32_t session_ = 0, lastRequestId_ = 0;

	struct ProfileOps {
		bool (*bound)(const void*) noexcept;
		std::uint32_t (*session)(const void*) noexcept;
		void (*freeze)(void*) noexcept;
		encoded::EncodedDispatchResult (*dispatch)(ModelView, Workspace&, std::uint32_t, Input,
		                                           Output, const void*) noexcept;
	};

	void* profile_ = nullptr;
	const ProfileOps* profileOps_ = nullptr;

	// Only instantiated by the chosen optional constructor. A legacy server
	// acquires no Batch dispatcher link root merely by including this header.
	template<class Profile>
	void configureProfile(Profile& profile, Output rx) noexcept
	{
		static const ProfileOps operations{
		    +[](const void* value) noexcept {
			    return static_cast<const Profile*>(value)->bound();
		    },
		    +[](const void* value) noexcept {
			    if constexpr (std::is_same_v<Profile, ReadManyProfile>)
				    return static_cast<const Profile*>(value)->capability().session;
			    else
				    return static_cast<const Profile*>(value)->batchCapability().session;
		    },
		    +[](void* value) noexcept {
			    static_cast<Profile*>(value)->frozen_ = true;
		    },
		    +[](ModelView model, Workspace& workspace, std::uint32_t session, Input request,
		        Output response, const void* value) noexcept {
			    const auto& selected = *static_cast<const Profile*>(value);
			    if constexpr (std::is_same_v<Profile, ReadManyProfile>)
				    return encoded::dispatchEncoded(model, workspace, session, request, response,
				                                    selected.capability());
			    else
				    return selected.dispatch(model, workspace, session, request, response);
		    }};
		profile_ = &profile;
		profileOps_ = &operations;
		const Input control{reinterpret_cast<const std::byte*>(&profile), sizeof(profile)};
		if (buffersOverlap(rx, control) || buffersOverlap(tx_, control) ||
		    buffersOverlap(workspace_.storage(), control))
			refuse(ServerFault::ProfileInBuffer);
	}

	// A fault found while building: closed for good, the first reason kept.
	void refuse(ServerFault fault) noexcept
	{
		if (fault_ == ServerFault::None)
			fault_ = fault;
		close();
	}

	bool closed_ = false, handling_ = false;
	ServerFault fault_ = ServerFault::None;
};
} // namespace telemetry::integration::tcp
#endif // TELEMETRY_INTEGRATION_TCP_SERVER_HPP
