/*
 * @file Stream.cpp
 * @brief Device-pushed values, slice 2: pushes and replies on one connection, the host's Subscriber.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * The device is the TCP Server with subscribe.bin in its file table and a
 * SubscriptionEndpoint pumped between replies, as an application's loop does
 * it; the host is a request side plus a Subscriber. Whole frames travel each
 * way, framing being the transport's job. Checked: the session bound by the
 * first request; the subscription written through the Server's Resource path;
 * pushes interleaved with FieldRead replies, every push routed by isPush()
 * and every reply still matched to its request; a push held back while a
 * reply waits; a renewal from due(); a push of another session, a replayed
 * one and a missed one; stop(); and the connection's end ending the pushes.
 * submitDue() hands the writes to a client's queue (here one that runs them
 * through the device's Resource path at once): accepted, refused by the
 * client, and refused by the device.
 * It prints "Push stream: N checks, 0 failures".
 */

// API-2 (12): every owner-only entry point runs the hook a project may define.
static unsigned ownerChecks = 0;
#define TELEMETRY_ASSERT_OWNER() (++ownerChecks)

#include <integration/encoded/Subscriber.hpp>
#include <integration/encoded/Subscription.hpp>
#include <client/ClientResult.hpp>
#include <integration/tcp/Server.hpp>
#include <telemetry/Telemetry.hpp>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>

namespace ts = telemetry;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace wire = telemetry::protocol::encoded;
namespace en = telemetry::integration::encoded;
namespace tcp = telemetry::integration::tcp;

namespace bench {
inline float voltage = 230.0f;
inline std::uint32_t count = 0;
inline constexpr ts::Model model{
    ts::group("bench", ts::field("Voltage", voltage), ts::field("Count", count))};
} // namespace bench

static int checks = 0;
static int failures = 0;

static void check(bool condition, const char* what)
{
	++checks;
	if (!condition) {
		++failures;
		std::printf("FAIL %s\n", what);
	}
}

using Frame = std::vector<std::byte>;

// The device: the Server and the push endpoint, driven as an application's loop.
struct Device {
	std::array<std::byte, 256> scratch{};
	ts::Workspace workspace{scratch};
	std::array<std::byte, sw::defaultPushBytes> pushBuffer{};
	std::array<std::byte, 64> pushScratch{};
	ts::Workspace pushWorkspace{pushScratch};
	en::SubscriptionEndpoint endpoint{
	    bench::model.view(),
	    pushBuffer,
	    pushWorkspace,
	    {10, 500, 60000, sw::defaultMaxItems, sw::modeEvery | sw::modeChanged}};
	decltype(::resource::filesystem(endpoint.file())) files =
	    ::resource::filesystem(endpoint.file());
	std::array<std::byte, 512> rx{};
	std::array<std::byte, 1024> tx{};
	tcp::Server server{bench::model.view(), workspace, files.view(), rx, tx};
	bool replyWaiting = false; // the transport has not yet taken the last reply

	// One loop turn: the requests in, each reply out (until the transport
	// holds one), then a push only when no reply waits.
	void step(std::uint32_t now, std::deque<Frame>& in, std::deque<Frame>& out,
	          bool transportFree = true)
	{
		while (!in.empty() && !replyWaiting) {
			const auto& request = in.front();
			const auto result = server.receive(request);
			in.pop_front();
			if (result.status == tcp::Status::Ready) {
				const auto reply = server.reply();
				out.emplace_back(reply.begin(), reply.end());
				replyWaiting = !transportFree;
				if (transportFree)
					server.releaseReply();
			}
		}
		if (replyWaiting && transportFree) {
			server.releaseReply();
			replyWaiting = false;
		}
		if (server.closed()) {
			endpoint.end();
			return;
		}
		endpoint.bind(server.session());
		const auto push = endpoint.pump(now, !replyWaiting && transportFree);
		if (!push.empty())
			out.emplace_back(push.begin(), push.end());
	}
};

// A client queue as DeviceClient's submitResource() presents it: here every
// request runs through the device's files at once and calls back.
struct QueueClient {
	Device& device;
	bool refuse = false;
	int submitted = 0;

	template<class F>
	telemetry::client::Submission submitResource(telemetry::client::Input request,
	                                             std::uint32_t replyBytes, F&& callback,
	                                             std::uint32_t) noexcept
	{
		if (refuse)
			return {telemetry::client::Status::QueueFull, {}};
		++submitted;
		std::array<std::byte, 64> reply{};
		const auto processed = ::resource::protocol::process(device.files.view(), request, reply);
		telemetry::client::ResultView result;
		result.operation = telemetry::client::Operation::Resource;
		result.payload = std::span<const std::byte>{reply}.first(
		    processed.written < replyBytes ? processed.written : replyBytes);
		callback(result);
		return {telemetry::client::Status::Ok, {}};
	}
};

static Frame fieldRead(std::uint32_t session, std::uint32_t requestId, std::uint32_t endpoint)
{
	Frame frame(wire::headerBytes);
	wire::Header header;
	header.operation = wire::Operation::FieldRead;
	header.session = session;
	header.requestId = requestId;
	header.endpoint = endpoint;
	header.expectedResponseBytes = 4;
	(void)wire::write(frame, header);
	return frame;
}

int main()
{
	constexpr auto voltage = ts::idOf<bench::model, "bench/Voltage">();
	constexpr auto count = ts::idOf<bench::model, "bench/Count">();
	constexpr std::uint32_t session = 0x51;
	Device device;
	std::deque<Frame> toDevice, toHost;
	en::Subscriber subscriber;
	std::uint32_t requestId = 0;
	int pushes = 0, replies = 0;
	std::uint32_t missed = 0;
	float lastVoltage = 0;

	// Route what the device sent: pushes to the Subscriber, the rest is a reply.
	const auto drain = [&](std::uint32_t expectedRequest = 0) {
		bool replied = false;
		while (!toHost.empty()) {
			const auto frame = toHost.front();
			toHost.pop_front();
			if (en::Subscriber::isPush(frame)) {
				const auto event = subscriber.onPush(frame);
				if (event.status == en::PushStatus::Ok) {
					++pushes;
					missed += event.missed;
					for (const auto item : event.items)
						if (item.id == voltage)
							std::memcpy(&lastVoltage, item.payload.data(), 4);
				}
				continue;
			}
			if (frame[0] == std::byte{0x54}) {
				const auto parsed = wire::parse(frame);
				replied = replied || (parsed && parsed.header.reply &&
				                      parsed.header.requestId == expectedRequest);
				++replies;
			} else {
				const auto written = ::resource::protocol::client::parseWrite(
				    frame, sw::subscriptionHeaderBytes + 8);
				if (!written || written.response.status != ::resource::Status::Ok)
					subscriber.refused();
				++replies;
			}
		}
		return replied;
	};

	// The first request binds the session; the subscription goes through the Resource path.
	toDevice.push_back(fieldRead(session, ++requestId, voltage));
	device.step(0, toDevice, toHost);
	check(drain(requestId) && device.server.session() == session,
	      "the first request binds the session");
	const sw::Subscription wanted{.mode = sw::Mode::Every, .periodMs = 100, .leaseMs = 1000};
	const std::array<std::uint32_t, 2> ids{voltage, count};
	check(subscriber.start(wanted, ids, session, 0), "the host starts a subscription");
	auto packet = subscriber.due(0);
	check(!packet.empty(), "its first write is due at once");
	toDevice.emplace_back(packet.begin(), packet.end());
	subscriber.sent(0);
	device.step(0, toDevice, toHost);
	drain();
	check(device.endpoint.active() && subscriber.running(), "the device took the subscription");
	check(pushes == 1 && lastVoltage == 230.0f, "the first push arrived with the Fields");

	// Requests and pushes on one connection: every reply still matches its request.
	bool allMatched = true;
	for (std::uint32_t now = 10; now <= 900; now += 10) {
		if (now % 30 == 0) {
			toDevice.push_back(fieldRead(session, ++requestId, count));
			device.step(now, toDevice, toHost);
			allMatched = drain(requestId) && allMatched;
		} else {
			device.step(now, toDevice, toHost);
			drain();
		}
		packet = subscriber.due(now);
		if (!packet.empty()) {
			toDevice.emplace_back(packet.begin(), packet.end());
			subscriber.sent(now);
		}
	}
	check(allMatched, "every FieldRead reply matched its request among the pushes");
	check(pushes == 10 && missed == 0, "a push every period, none missed");
	check(device.endpoint.active(), "the renewals from due() kept the lease past its first second");

	// A reply the transport has not taken holds the push back; it goes right after.
	toDevice.push_back(fieldRead(session, ++requestId, voltage));
	device.step(1000, toDevice, toHost, false);
	const int before = pushes;
	drain(requestId);
	device.step(1010, toDevice, toHost, true);
	drain();
	check(pushes == before + 1 && missed == 0,
	      "a push held back by a waiting reply goes out behind it, and none is missed");

	// A file going to the host: each piece keeps the transmitter busy for 170 ms of 180,
	// and the loop asks every millisecond, as lib/integration/tcp/README.md shows it.
	const int beside = pushes;
	for (std::uint32_t now = 1200; now < 3000; ++now) {
		if (now % 300 == 0) {
			packet = subscriber.due(now);
			if (!packet.empty()) {
				toDevice.emplace_back(packet.begin(), packet.end());
				subscriber.sent(now);
			}
		}
		device.step(now, toDevice, toHost, (now - 1200) % 180 >= 170);
		drain();
	}
	check(pushes - beside >= 9 && pushes - beside <= 11,
	      "between two pieces of a file one push goes out, however often the loop asks");

	// Frames the Subscriber must not take.
	std::array<std::byte, sw::defaultPushBytes> foreign{};
	std::array<std::byte, 64> body{};
	body[0] = std::byte{0}; // a heartbeat body: no items
	const auto header = sw::writePushHeader(foreign, session + 1, 99, 2);
	std::memcpy(foreign.data() + wire::headerBytes, body.data(), 2);
	check(header && subscriber.onPush(std::span{foreign}.first(header.written)).status ==
	                    en::PushStatus::NotOurs,
	      "another session's push is not ours");
	const auto replay = sw::writePushHeader(foreign, session, 2, 2);
	check(replay && subscriber.onPush(std::span{foreign}.first(replay.written)).status ==
	                    en::PushStatus::Stale,
	      "a replayed push is stale");
	check(subscriber.onPush(std::span{foreign}.first(10)).status == en::PushStatus::Malformed,
	      "a cut frame is malformed");

	// stop(): the write of mode Off ends the pushes.
	subscriber.stop();
	packet = subscriber.due(1200);
	toDevice.emplace_back(packet.begin(), packet.end());
	subscriber.sent(1200);
	device.step(1200, toDevice, toHost);
	drain();
	const int stopped = pushes;
	for (std::uint32_t now = 1300; now <= 1600; now += 100)
		device.step(now, toDevice, toHost);
	drain();
	check(!device.endpoint.active() && !subscriber.running() && pushes == stopped,
	      "stop() ends the pushes");

	// The connection's end ends the subscription with it.
	check(subscriber.start(wanted, ids, session, 0), "subscribed again");
	packet = subscriber.due(2000);
	toDevice.emplace_back(packet.begin(), packet.end());
	subscriber.sent(2000);
	device.step(2000, toDevice, toHost);
	drain();
	check(device.endpoint.active(), "running again");
	device.server.close();
	device.step(2100, toDevice, toHost);
	check(!device.endpoint.active() && toHost.empty(),
	      "the closed connection takes the subscription with it");

	// submitDue(): the writes through a client's own queue.
	Device second;
	toDevice.push_back(fieldRead(session, 1, voltage));
	second.step(0, toDevice, toHost);
	toHost.clear();
	QueueClient queue{second};
	en::Subscriber through;
	check(through.start(wanted, ids, session, 0) && en::submitDue(through, queue, 0) &&
	          queue.submitted == 1 && second.endpoint.active() && through.running(),
	      "submitDue() hands the first write to the queue and the device takes it");
	check(!en::submitDue(through, queue, 100) && queue.submitted == 1,
	      "nothing due before half the lease");
	queue.refuse = true;
	check(!en::submitDue(through, queue, 600) && !through.due(600).empty(),
	      "a queue that refuses leaves the renewal due");
	queue.refuse = false;
	check(en::submitDue(through, queue, 610) && queue.submitted == 2 && through.running(),
	      "the renewal goes later");
	sw::Subscription tooFast = wanted;
	tooFast.periodMs = 1;
	check(through.start(tooFast, ids, session, 0) && en::submitDue(through, queue, 700) &&
	          !through.running(),
	      "a write the device refuses ends the subscription on the host");

	check(ownerChecks > 0, "receive() and pump() run TELEMETRY_ASSERT_OWNER(), the project's hook");
	std::printf("Push stream: %d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
