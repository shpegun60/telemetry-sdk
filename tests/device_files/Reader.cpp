// FileReader and the files requests against the real Resource protocol
// handler, without a network: every way a read can end, deterministically. MIT.
#include <integration/files/Client.hpp>
#include <integration/encoded/Backend.hpp>
#include <client/DeviceClient.hpp>
#include <resource/BytesFile.hpp>
#include <resource/FileSystem.hpp>
#include <resource/protocol/Protocol.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <string>
#include <vector>
namespace files = telemetry::integration::files;
namespace cl = telemetry::client;

namespace {
unsigned checks = 0;
unsigned namedCompletions = 0;

template<class Result>
void namedCompletion(const Result&) noexcept
{
	++namedCompletions;
}

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Device files reader check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

// Stat says 10 bytes; reads deliver 25 in pieces of at most 7: a growing log.
struct Growing {
	static constexpr resource::FileSize total = 25;

	[[nodiscard]] resource::FileSize size() const noexcept
	{
		return 10;
	}

	[[nodiscard]] resource::ReadResult read(resource::Cursor cursor,
	                                        resource::Output output) const noexcept
	{
		if (cursor > total)
			return {resource::Status::InvalidCursor, cursor};
		if (cursor == total)
			return {resource::Status::Ok, cursor, 0, true};
		const auto count = std::min<resource::Cursor>({output.size(), total - cursor, 7});
		for (resource::Cursor i = 0; i < count; ++i)
			output[i] = std::byte(cursor + i);
		return {resource::Status::Ok, cursor + count, static_cast<std::uint32_t>(count), false};
	}
};

// Answers without data and without moving its cursor.
struct Stuck {
	[[nodiscard]] resource::FileSize size() const noexcept
	{
		return 4;
	}

	[[nodiscard]] resource::ReadResult read(resource::Cursor cursor,
	                                        resource::Output) const noexcept
	{
		return {resource::Status::Ok, cursor, 0, false};
	}
};

struct WriteOnly {
	[[nodiscard]] resource::FileSize size() const noexcept
	{
		return 4;
	}

	[[nodiscard]] resource::WriteResult write(resource::Cursor, resource::Input, bool) noexcept
	{
		return {resource::Status::Ok, 0, 0, true};
	}
};

std::array<std::byte, 50> patternBytes{};
std::array<std::byte, 0> emptyBytes{};
const resource::BytesFile patternFile{patternBytes};
const resource::BytesFile emptyFile{emptyBytes};
const Growing growing{};
const Stuck stuck{};
WriteOnly writeOnly{};
const auto table = resource::filesystem(
    resource::file("/data/pattern.bin", patternFile), resource::file("/data/empty.csv", emptyFile),
    resource::file("/logs/growing.log", growing), resource::file("/logs/stuck.bin", stuck),
    resource::file("/cfg/write-only.bin", writeOnly));

// A client that queues file requests and lets the test answer each one.
class Device {
public:
	struct Pending {
		std::vector<std::byte> request;
		std::function<void(const cl::ResultView&)> callback;
		std::uint64_t sequence = 0;
	};

	std::size_t replyBytes = 12 + 16;
	cl::Status refuseNext = cl::Status::Ok;
	std::deque<Pending> pending;
	std::uint64_t sequence = 0;

	template<class F>
	cl::Submission submitResource(cl::Input request, std::uint32_t replyLimit, F&& callback,
	                              std::uint32_t timeoutMs) noexcept
	{
		CHECK(replyLimit == files::maxReplyBytes && timeoutMs == 30000);
		if (refuseNext != cl::Status::Ok) {
			const auto status = refuseNext;
			refuseNext = cl::Status::Ok;
			return {status, {}};
		}
		pending.push_back(
		    {{request.begin(), request.end()}, std::forward<F>(callback), ++sequence});
		return {cl::Status::Ok, {this, sequence, 1}};
	}

	bool cancel(cl::RequestHandle handle) noexcept
	{
		for (auto it = pending.begin(); it != pending.end(); ++it) {
			if (it->sequence != handle.sequence)
				continue;
			auto cancelled = std::move(*it);
			pending.erase(it);
			cl::ResultView result{};
			result.status = cl::Status::Cancelled;
			result.operation = cl::Operation::Resource;
			cancelled.callback(result);
			return true;
		}
		return false;
	}

	void answer()
	{
		auto next = std::move(pending.front());
		pending.pop_front();
		std::vector<std::byte> reply(replyBytes);
		const auto written = resource::protocol::process(table.view(), next.request, reply).written;
		cl::ResultView result{};
		result.operation = cl::Operation::Resource;
		result.payload = cl::Input{reply.data(), written};
		next.callback(result);
	}

	void fail(cl::Status status)
	{
		auto next = std::move(pending.front());
		pending.pop_front();
		cl::ResultView result{};
		result.status = status;
		result.operation = cl::Operation::Resource;
		next.callback(result);
	}

	// A well-formed Read reply, not at the end, with the cursor left where it
	// was - with no data or with some: what a misbehaving device could send.
	void noProgress(resource::Cursor cursor, std::uint16_t count = 0)
	{
		auto next = std::move(pending.front());
		pending.pop_front();
		std::vector<std::byte> bytes(12 + count, std::byte{0x33});
		bytes[0] = std::byte{0};
		bytes[9] = std::byte{0};
		bytes[10] = std::byte(count & 0xffu);
		bytes[11] = std::byte(count >> 8);
		for (unsigned i = 0; i < 8; ++i)
			bytes[1 + i] = std::byte((cursor >> (8 * i)) & 0xffu);
		cl::ResultView result{};
		result.operation = cl::Operation::Resource;
		result.payload = bytes;
		next.callback(result);
	}

	void garbage()
	{
		auto next = std::move(pending.front());
		pending.pop_front();
		const std::array<std::byte, 3> bytes{std::byte{0xff}, std::byte{0xff}, std::byte{0xff}};
		cl::ResultView result{};
		result.operation = cl::Operation::Resource;
		result.payload = bytes;
		next.callback(result);
	}
};

struct Collected {
	std::vector<std::byte> bytes;
	bool stopAfterFirst = false;
};

struct Sink {
	Collected* into;

	bool operator()(cl::Input piece) noexcept
	{
		into->bytes.insert(into->bytes.end(), piece.begin(), piece.end());
		return !into->stopAfterFirst;
	}
};

using Reader = files::FileReader<Device, Sink>;

// Answers until the reader ends, polling it as an owner loop would.
void drive(Device& device, Reader& reader)
{
	for (unsigned turn = 0; turn < 1000 && !reader.finished(); ++turn) {
		if (!device.pending.empty())
			device.answer();
		(void)reader.poll();
	}
	CHECK(reader.finished() && device.pending.empty());
}

void listing()
{
	Device device;
	device.replyBytes = 4096;
	std::vector<std::string> paths;
	bool done = false;
	CHECK(files::list(device, 0, [&](const files::ListResult& result) noexcept {
		CHECK(result.succeeded() && result.reply.eof && result.reply.next == 5);
		for (const auto path : result.reply.paths)
			paths.emplace_back(path);
		done = true;
	}));
	device.answer();
	CHECK(done);
	const std::vector<std::string> expected{"/data/pattern.bin", "/data/empty.csv",
	                                        "/logs/growing.log", "/logs/stuck.bin",
	                                        "/cfg/write-only.bin"};
	CHECK(paths == expected);
	bool statted = false;
	CHECK(files::stat(device, 4, [&](const files::StatResult& result) noexcept {
		CHECK(result.succeeded() && result.reply.size == 4 &&
		      !resource::has(result.reply.flags, resource::FileFlag::Readable) &&
		      resource::has(result.reply.flags, resource::FileFlag::Writable));
		statted = true;
	}));
	device.answer();
	CHECK(statted);
}

void complete()
{
	for (std::size_t i = 0; i < patternBytes.size(); ++i)
		patternBytes[i] = std::byte(i * 13 + 1);
	Device device;
	Collected collected;
	Reader reader{device, Sink{&collected}};
	CHECK(reader.state() == files::ReadState::Idle && !reader.finished());
	CHECK(reader.start(0) == cl::Status::Ok && reader.inFlight());
	CHECK(reader.start(0) == cl::Status::Busy); // One read at a time.
	drive(device, reader);
	CHECK(reader.state() == files::ReadState::Complete && reader.size() == 50 &&
	      reader.received() == 50);
	CHECK(collected.bytes.size() == 50 &&
	      std::equal(patternBytes.begin(), patternBytes.end(), collected.bytes.begin()));
	CHECK(device.sequence == 1 + 4); // Stat, then four pieces of at most 16 bytes.

	Collected none;
	Reader empty{device, Sink{&none}};
	CHECK(empty.start(1) == cl::Status::Ok);
	drive(device, empty);
	CHECK(empty.state() == files::ReadState::Complete && empty.received() == 0 &&
	      none.bytes.empty());

	// A file that grows while it is read ends where the device says it ends.
	Collected log;
	Reader grown{device, Sink{&log}};
	CHECK(grown.start(2) == cl::Status::Ok);
	drive(device, grown);
	CHECK(grown.state() == files::ReadState::Complete && grown.size() == 10 &&
	      grown.received() == 25);
	CHECK(log.bytes.size() == 25 && log.bytes[24] == std::byte{24});

	// A reader is reusable once finished.
	collected.bytes.clear();
	CHECK(reader.start(0) == cl::Status::Ok);
	drive(device, reader);
	CHECK(reader.state() == files::ReadState::Complete && collected.bytes.size() == 50);
}

void endings()
{
	Device device;
	Collected collected;

	// The SDK's own server refuses a provider that answers without progress.
	Reader stuckReader{device, Sink{&collected}};
	CHECK(stuckReader.start(3) == cl::Status::Ok);
	drive(device, stuckReader);
	CHECK(stuckReader.state() == files::ReadState::Refused);

	// Another device might send it anyway; the reader stops on its own.
	Reader stalled{device, Sink{&collected}};
	CHECK(stalled.start(0) == cl::Status::Ok);
	device.answer();
	CHECK(stalled.poll() == cl::Status::Ok && stalled.inFlight());
	device.noProgress(0);
	CHECK(stalled.finished() && stalled.state() == files::ReadState::Stalled);

	// Data without a moving cursor would repeat forever; nothing reaches the sink.
	Collected repeated;
	Reader looping{device, Sink{&repeated}};
	CHECK(looping.start(0) == cl::Status::Ok);
	device.answer();
	CHECK(looping.poll() == cl::Status::Ok && looping.inFlight());
	device.noProgress(0, 5);
	CHECK(looping.finished() && looping.state() == files::ReadState::Malformed &&
	      repeated.bytes.empty());

	Reader writeOnlyReader{device, Sink{&collected}};
	CHECK(writeOnlyReader.start(4) == cl::Status::Ok);
	drive(device, writeOnlyReader);
	CHECK(writeOnlyReader.state() == files::ReadState::NotReadable);

	Reader missing{device, Sink{&collected}};
	CHECK(missing.start(99) == cl::Status::Ok);
	drive(device, missing);
	CHECK(missing.state() == files::ReadState::Refused &&
	      missing.deviceStatus() != resource::Status::Ok);

	Collected first;
	first.stopAfterFirst = true;
	Reader stopped{device, Sink{&first}};
	CHECK(stopped.start(0) == cl::Status::Ok);
	drive(device, stopped);
	CHECK(stopped.state() == files::ReadState::SinkStopped && first.bytes.size() == 16 &&
	      stopped.received() == 0);

	Reader timedOut{device, Sink{&collected}};
	CHECK(timedOut.start(0) == cl::Status::Ok);
	device.answer();
	CHECK(timedOut.poll() == cl::Status::Ok && timedOut.inFlight());
	device.fail(cl::Status::Timeout);
	CHECK(timedOut.finished() && timedOut.state() == files::ReadState::Failed &&
	      timedOut.clientStatus() == cl::Status::Timeout);

	Reader broken{device, Sink{&collected}};
	CHECK(broken.start(0) == cl::Status::Ok);
	device.garbage();
	CHECK(broken.finished() && broken.state() == files::ReadState::Malformed);
}

void cancelling()
{
	Device device;
	Collected collected;

	// Cancel while a piece waits in the queue: the queue cancels it at once.
	Reader inFlight{device, Sink{&collected}};
	CHECK(inFlight.start(0) == cl::Status::Ok);
	device.answer();
	CHECK(inFlight.poll() == cl::Status::Ok && inFlight.inFlight());
	inFlight.cancel();
	CHECK(inFlight.finished() && inFlight.state() == files::ReadState::Cancelled);
	CHECK(inFlight.poll() == cl::Status::Ok && device.pending.empty());

	// A piece the queue can no longer cancel completes, and nothing follows it.
	Device sent;
	Collected sentBytes;
	files::FileReader<Device, Sink> late{sent, Sink{&sentBytes}};
	CHECK(late.start(0) == cl::Status::Ok);
	sent.answer();
	CHECK(late.poll() == cl::Status::Ok && late.inFlight());
	auto held = std::move(sent.pending.front());
	sent.pending.pop_front(); // As if already on the wire: cancel finds nothing.
	late.cancel();
	CHECK(!late.finished());
	sent.pending.push_front(std::move(held));
	sent.answer();
	CHECK(late.finished() && late.state() == files::ReadState::Cancelled &&
	      sentBytes.bytes.size() == 16);

	// Cancel between pieces ends it at once.
	Reader between{device, Sink{&collected}};
	CHECK(between.start(0) == cl::Status::Ok);
	device.answer();
	CHECK(between.due());
	between.cancel();
	CHECK(between.finished() && between.state() == files::ReadState::Cancelled &&
	      device.pending.empty());

	// The queue cancelling the request ends the read as cancelled too.
	Reader queueCancelled{device, Sink{&collected}};
	CHECK(queueCancelled.start(0) == cl::Status::Ok);
	device.fail(cl::Status::Cancelled);
	CHECK(queueCancelled.state() == files::ReadState::Cancelled);
}

// Exercise the real queue/Encoded cancellation boundary with deterministic
// transport phases, not a TCP timing assumption. Resource replies have no
// request id on the wire, so abandoning a prepared reply requires recovery.
struct RawCodec {
	static constexpr std::size_t scratchBytes = 64;
	static constexpr std::size_t scratchAlign = alignof(std::max_align_t);
	inline static const std::array<std::byte, 64> header{};

	static cl::Input descriptorHeader() noexcept
	{
		return header;
	}
};

struct WireDevice {
	std::uint32_t now = 0;
	cl::Clock clock{this, +[](void* p) noexcept {
		                return static_cast<WireDevice*>(p)->now;
	                }};
	std::array<std::byte, 128> tx{}, rx{};
	telemetry::integration::encoded::EncodedBackend backend{tx,    rx,    clock, 30000,
	                                                        false, false, true};
	cl::DeviceClient<RawCodec, 4, 128, 128> client{backend, clock};
	unsigned replies = 0;

	WireDevice()
	{
		CHECK(client.admit(RawCodec::header, 1) == cl::Status::Ok);
	}

	~WireDevice()
	{
		CHECK(client.pending() == 0);
		client.close();
		client.process(now);
		CHECK(client.drained());
	}

	cl::Packet offered(std::vector<std::byte>& copy)
	{
		auto packet = client.nextPacket();
		CHECK(packet && packet.reply == cl::ReplyFrame::Resource);
		copy.assign(packet.bytes.begin(), packet.bytes.end());
		packet.bytes = copy;
		return packet;
	}

	void answer(cl::Packet packet, bool prepared = false, bool sent = false,
	            std::size_t replyLimit = 28)
	{
		if (!prepared)
			CHECK(client.prepareHandoff(packet.session, packet.requestId));
		if (!sent)
			CHECK(client.onSendAccepted(packet.session, packet.requestId));
		std::array<std::byte, 128> reply{};
		const auto result = resource::protocol::process(table.view(), packet.bytes,
		                                                cl::Output{reply}.first(replyLimit));
		CHECK(result.written > 0);
		CHECK(client.onReply(cl::Input{reply}.first(result.written), packet.session,
		                     packet.requestId));
		++replies;
	}
};

void passiveStop()
{
	// Stop either the accepted Stat or a non-final Read, at queued, offered,
	// prepared and sent phases. Every accepted request still gets its reply.
	for (bool read : {false, true})
		for (int phase = 0; phase != 4; ++phase) {
			WireDevice wire;
			Collected collected;
			files::FileReader<decltype(wire.client), Sink> reader{wire.client, Sink{&collected},
			                                                      30000, 28};
			CHECK(reader.start(0) == cl::Status::Ok && reader.inFlight());
			if (read) {
				std::vector<std::byte> statCopy;
				wire.answer(wire.offered(statCopy));
				CHECK(reader.due() && reader.poll() == cl::Status::Ok && reader.inFlight());
			}
			std::vector<std::byte> copy;
			cl::Packet packet;
			if (phase >= 1)
				packet = wire.offered(copy);
			if (phase >= 2)
				CHECK(wire.client.prepareHandoff(packet.session, packet.requestId));
			if (phase >= 3)
				CHECK(wire.client.onSendAccepted(packet.session, packet.requestId));
			reader.stopAfterCurrent();
			reader.stopAfterCurrent(); // Idempotent; no second request or cancellation.
			CHECK(!reader.finished() && reader.inFlight() && wire.client.pending() == 1);
			wire.client.process(wire.now);
			CHECK(wire.backend.ready() && !wire.backend.recoveryRequired() && !reader.finished());
			if (phase == 0)
				packet = wire.offered(copy);
			wire.answer(packet, phase >= 2, phase >= 3);
			CHECK(reader.finished() && reader.state() == files::ReadState::Cancelled);
			CHECK(reader.clientStatus() == cl::Status::Ok &&
			      collected.bytes.size() == (read ? 16u : 0u));
			CHECK(wire.replies == (read ? 2u : 1u) && wire.client.pending() == 0);
			CHECK(reader.poll() == cl::Status::Ok && !wire.client.nextPacket());
			CHECK(wire.backend.ready() && !wire.backend.recoveryRequired() &&
			      wire.client.submissionStatus() == cl::Status::Ok);
			// Another user's operation on the same FIFO still completes normally.
			unsigned completed = 0;
			CHECK(files::stat(
			    wire.client, 0,
			    [&](const files::StatResult& result) noexcept {
				    CHECK(result.succeeded());
				    ++completed;
			    },
			    30000, 28));
			wire.answer(wire.offered(copy));
			CHECK(completed == 1 && wire.client.pending() == 0 && wire.backend.ready());
		}
	// Between requests there is nothing to drain and nothing is submitted.
	WireDevice between;
	Collected collected;
	files::FileReader<decltype(between.client), Sink> reader{between.client, Sink{&collected},
	                                                         30000, 28};
	reader.stopAfterCurrent();
	CHECK(reader.state() == files::ReadState::Idle);
	CHECK(reader.start(0) == cl::Status::Ok);
	std::vector<std::byte> copy;
	between.answer(between.offered(copy));
	CHECK(reader.due());
	reader.stopAfterCurrent();
	CHECK(reader.finished() && reader.state() == files::ReadState::Cancelled &&
	      between.client.pending() == 0);

	// A successful final accepted Read is still Complete, not a fabricated
	// cancellation; the final bytes are delivered exactly once to its sink.
	{
		WireDevice wire;
		Collected bytes;
		files::FileReader<decltype(wire.client), Sink> final{wire.client, Sink{&bytes}, 30000, 128};
		CHECK(final.start(0) == cl::Status::Ok);
		wire.answer(wire.offered(copy));
		CHECK(final.poll() == cl::Status::Ok && final.inFlight());
		const auto packet = wire.offered(copy);
		CHECK(wire.client.prepareHandoff(packet.session, packet.requestId));
		CHECK(wire.client.onSendAccepted(packet.session, packet.requestId));
		final.stopAfterCurrent();
		wire.answer(packet, true, true, 128);
		CHECK(final.finished() && final.state() == files::ReadState::Complete &&
		      final.received() == 50);
		CHECK(bytes.bytes.size() == 50 &&
		      std::equal(patternBytes.begin(), patternBytes.end(), bytes.bytes.begin()));
		CHECK(final.poll() == cl::Status::Ok && wire.replies == 2 && wire.client.pending() == 0 &&
		      wire.backend.ready());
	}
	// Logical stop preserves real failures, including the ordinary accepted
	// request deadline. A lost prepared reply still genuinely needs recovery.
	{
		WireDevice wire;
		Collected bytes;
		files::FileReader<decltype(wire.client), Sink> timed{wire.client, Sink{&bytes}, 30000, 28};
		CHECK(timed.start(0) == cl::Status::Ok);
		const auto packet = wire.offered(copy);
		CHECK(wire.client.prepareHandoff(packet.session, packet.requestId));
		CHECK(wire.client.onSendAccepted(packet.session, packet.requestId));
		timed.stopAfterCurrent();
		wire.now = 30000;
		wire.client.process(wire.now);
		CHECK(timed.finished() && timed.state() == files::ReadState::Failed &&
		      timed.clientStatus() == cl::Status::Timeout);
		CHECK(bytes.bytes.empty() && wire.backend.recoveryRequired() && wire.client.pending() == 0);
	}
	{
		WireDevice wire;
		Collected bytes;
		files::FileReader<decltype(wire.client), Sink> refused{wire.client, Sink{&bytes}, 30000,
		                                                       28};
		CHECK(refused.start(99) == cl::Status::Ok);
		const auto packet = wire.offered(copy);
		refused.stopAfterCurrent();
		wire.answer(packet);
		CHECK(refused.finished() && refused.state() == files::ReadState::Refused &&
		      refused.deviceStatus() != resource::Status::Ok);
		CHECK(bytes.bytes.empty() && wire.backend.ready() && wire.client.pending() == 0);
	}
	{
		WireDevice wire;
		Collected bytes;
		files::FileReader<decltype(wire.client), Sink> malformed{wire.client, Sink{&bytes}, 30000,
		                                                         28};
		CHECK(malformed.start(0) == cl::Status::Ok);
		const auto packet = wire.offered(copy);
		CHECK(wire.client.prepareHandoff(packet.session, packet.requestId));
		CHECK(wire.client.onSendAccepted(packet.session, packet.requestId));
		malformed.stopAfterCurrent();
		const std::array junk{std::byte{0xff}};
		CHECK(wire.client.onReply(junk, packet.session, packet.requestId));
		CHECK(malformed.finished() && malformed.state() == files::ReadState::Malformed);
		CHECK(bytes.bytes.empty() && wire.backend.ready() && wire.client.pending() == 0);
	}

	// cancel() withdraws what still waits in the queue (queued, offered) and
	// leaves a request already handed to the transport (prepared, sent) to
	// complete, as stopAfterCurrent() does: no recovery because of a cancel.
	for (int phase = 0; phase != 4; ++phase) {
		WireDevice wire;
		Collected bytes;
		files::FileReader<decltype(wire.client), Sink> cancelled{wire.client, Sink{&bytes}, 30000,
		                                                         28};
		CHECK(cancelled.start(0) == cl::Status::Ok);
		cl::Packet packet;
		std::vector<std::byte> request;
		if (phase >= 1)
			packet = wire.offered(request);
		if (phase >= 2)
			CHECK(wire.client.prepareHandoff(packet.session, packet.requestId));
		if (phase >= 3)
			CHECK(wire.client.onSendAccepted(packet.session, packet.requestId));
		cancelled.cancel();
		wire.client.process(wire.now);
		if (phase < 2) {
			CHECK(cancelled.finished() && cancelled.state() == files::ReadState::Cancelled &&
			      wire.client.pending() == 0);
		} else {
			CHECK(!cancelled.finished() && cancelled.inFlight() && wire.client.pending() == 1);
			wire.answer(packet, true, phase >= 3);
			CHECK(cancelled.finished() && cancelled.state() == files::ReadState::Cancelled &&
			      wire.client.pending() == 0);
		}
		CHECK(!wire.backend.recoveryRequired() && wire.backend.ready());
		CHECK(wire.client.submissionStatus() == cl::Status::Ok);
	}
}

void submissions()
{
	Device device;
	Collected collected;
	// A busy queue leaves the read due; the next poll submits it.
	Reader busy{device, Sink{&collected}};
	device.refuseNext = cl::Status::Busy;
	CHECK(busy.start(0) == cl::Status::Busy && busy.state() == files::ReadState::Running &&
	      busy.due());
	CHECK(busy.poll() == cl::Status::Ok && busy.inFlight());
	drive(device, busy);
	CHECK(busy.state() == files::ReadState::Complete);
	// Any other refusal ends it.
	Reader refused{device, Sink{&collected}};
	device.refuseNext = cl::Status::NotAdmitted;
	CHECK(refused.start(0) == cl::Status::NotAdmitted);
	CHECK(refused.finished() && refused.state() == files::ReadState::Failed &&
	      refused.clientStatus() == cl::Status::NotAdmitted);
}

void nullCompletions()
{
	Device device;
	device.replyBytes = 1024;
	unsigned completed = 0;
	CHECK(files::list(device, 0, [&](const files::ListResult& result) noexcept {
		CHECK(result.succeeded());
		++completed;
	}));
	const auto sequence = device.sequence;
	const auto reject = [&](cl::Submission submitted) {
		CHECK(!submitted && submitted.status == cl::Status::InvalidArgument);
		CHECK(device.sequence == sequence && device.pending.size() == 1 && completed == 0);
	};
	void (*list)(const files::ListResult&) noexcept = nullptr;
	void (*stat)(const files::StatResult&) noexcept = nullptr;
	void (*read)(const files::ReadResult&) noexcept = nullptr;
	void (*write)(const files::WriteResult&) noexcept = nullptr;
	void (*save)(const files::SaveResult&) noexcept = nullptr;
	std::array<std::byte, 32> scratch{};
	reject(files::list(device, 0, list));
	reject(files::stat(device, 0, stat));
	reject(files::read(device, 0, 0, read));
	reject(files::write(device, scratch, 0, 0, {}, true, write, 30000, files::maxReplyBytes));
	reject(files::save(device, 0, 0, save, 30000, files::maxReplyBytes));
	device.answer();
	CHECK(completed == 1 && device.pending.empty());
	// Named functions are function references here, not nullable pointer
	// variables; they must compile cleanly under -Werror and remain usable.
	CHECK(files::list(device, 0, namedCompletion<files::ListResult>));
	CHECK(files::stat(device, 0, namedCompletion<files::StatResult>));
	CHECK(files::read(device, 0, 0, namedCompletion<files::ReadResult>));
	CHECK(files::write(device, scratch, 0, 0, {}, true, namedCompletion<files::WriteResult>, 30000,
	                   files::maxReplyBytes));
	CHECK(
	    files::save(device, 0, 0, namedCompletion<files::SaveResult>, 30000, files::maxReplyBytes));
	while (!device.pending.empty())
		device.fail(cl::Status::Cancelled);
	CHECK(namedCompletions == 5);
	using NullableSink = bool (*)(cl::Input) noexcept;
	files::FileReader<Device, NullableSink> reader{device, nullptr};
	const auto beforeSink = device.sequence;
	CHECK(reader.start(0) == cl::Status::InvalidArgument);
	CHECK(reader.state() == files::ReadState::Idle && !reader.inFlight() &&
	      device.pending.empty() && device.sequence == beforeSink);
}
} // namespace

int main()
{
	listing();
	complete();
	endings();
	cancelling();
	passiveStop();
	submissions();
	nullCompletions();
	std::printf("Device files reader: %u checks, 0 failures\n", checks);
	return 0;
}
