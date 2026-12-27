// A tcp::Server fed whole frames, under a COBS endpoint. MIT.
#include "SerialPeer.hpp"

#include <cobs/Cobs.h>
#include <integration/encoded/Subscription.hpp>
#include <integration/serial/Profile.hpp>
#include <integration/tcp/EncodedProfile.hpp>
#include <integration/tcp/Server.hpp>
#include <integration/telemetry/v3/IdentityFile.hpp>
#include <resource/FileSystem.hpp>
#include <resource/protocol/Wire.hpp>
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>
#include <array>
#include <atomic>
#include <optional>
#include <vector>

namespace serial_bench {
namespace {
namespace tcp = telemetry::integration::tcp;
namespace serial = telemetry::integration::serial;
using Input = std::span<const std::byte>;
constexpr std::size_t maxPushed = 64;
using Pushes = telemetry::integration::encoded::BasicSubscriptionEndpoint<maxPushed>;
using Endpoint = cobs::Endpoint<wire::Pool<4, 1>, serial::FrameFormat>;

// A LIST from cursor 0 begins every host's discovery: on a line, the only sign
// of a new connection.
bool startsDiscovery(Input frame)
{
	if (frame.size() != resource::protocol::wire::listRequestSize ||
	    frame[0] != std::byte(resource::protocol::Op::List))
		return false;
	for (std::size_t i = 1; i < frame.size(); ++i)
		if (frame[i] != std::byte{0})
			return false;
	return true;
}
} // namespace

struct SerialPeer::Impl {
	QIODevice& line;
	const PeerOptions options;
	std::atomic_int replyAfterMs;
	std::atomic_bool stray{false};
	std::atomic<quint64> requests{0}, pushed{0};
	std::array<std::byte, serial::maxBodyBytes> rx{}, tx{}, pushFrame{};
	std::vector<std::byte> pushScratch;
	std::optional<telemetry::Workspace> pushWorkspace;
	std::unique_ptr<Pushes> push;
	resource::telemetry::v3::IdentityFile identity;
	std::unique_ptr<tcp::EncodedProfile> profile;
	// With subscribe.bin and without it: the table's size is its type.
	std::unique_ptr<resource::FileSystem<11>> pushFiles;
	std::unique_ptr<resource::FileSystem<10>> plainFiles;
	std::unique_ptr<tcp::Server> server;
	Endpoint endpoint;
	QElapsedTimer clock;
	QTimer turn, counter;
	qint64 replyAtMs = -1;
	int replies = 0;
	std::function<void()> tick;

	Impl(QIODevice& given, PeerOptions wanted)
	    : line(given), options(wanted), replyAfterMs(wanted.replyAfterMs)
	{
		(void)identity.set("SER-00000001", "Serial device", "Telemetry serial check", "check");
		const bool bound = bool(endpoint.bind(
		    [this](std::span<const std::uint8_t> bytes) noexcept {
			    QByteArray frame(reinterpret_cast<const char*>(bytes.data()),
			                     qsizetype(bytes.size()));
			    // Never a zero, which would end the frame there.
			    if (wentWrong() && options.fault == Fault::Damaged)
				    frame[frame.size() / 2] = frame[frame.size() / 2] == 1 ? 2 : 1;
			    return line.write(frame) == frame.size();
		    },
		    [this]() noexcept {
			    return line.bytesToWrite() > 0;
		    }));
		if (!bound)
			qFatal("The serial peer could not bind its endpoint");
		clock.start();
		accept();
		QObject::connect(&line, &QIODevice::readyRead, &turn, [this] {
			const auto bytes = line.readAll();
			endpoint.consume({reinterpret_cast<const std::uint8_t*>(bytes.constData()),
			                  std::size_t(bytes.size())});
			step();
		});
		turn.setTimerType(Qt::PreciseTimer);
		QObject::connect(&turn, &QTimer::timeout, &turn, [this] {
			step();
		});
		turn.start(1);
		QObject::connect(&counter, &QTimer::timeout, &counter, [this] {
			if (tick)
				tick();
		});
		counter.start(100);
	}

	void accept()
	{
		server.reset();
		pushFiles.reset();
		plainFiles.reset();
		push.reset();
		const auto served = options.device();
		tick = served.tick;
		profile = std::make_unique<tcp::EncodedProfile>(served.descriptor, served.fingerprint);
		const auto system = profile->systemFiles();
		const auto id = resource::file(telemetry::protocol::identity::path, identity);
		const auto& own = served.files;
		const auto view = [&] {
			if (!options.pushes) {
				plainFiles = std::make_unique<resource::FileSystem<10>>(
				    resource::filesystem(system, id, own[0], own[1], own[2], own[3], own[4]));
				return plainFiles->view();
			}
			pushScratch.assign(served.workspace->storage().size() + 64, std::byte{0});
			pushWorkspace.emplace(std::span<std::byte>(pushScratch));
			push = std::make_unique<Pushes>(served.model, pushFrame, *pushWorkspace);
			pushFiles = std::make_unique<resource::FileSystem<11>>(resource::filesystem(
			    system, push->file(), id, own[0], own[1], own[2], own[3], own[4]));
			return pushFiles->view();
		}();
		server =
		    std::make_unique<tcp::Server>(served.model, *served.workspace, *profile, view, rx, tx);
	}

	bool wentWrong() const
	{
		return options.goodReplies >= 0 && replies >= options.goodReplies;
	}

	bool send(Input body)
	{
		auto message = endpoint.make_message(body.size());
		return message &&
		       message.append_bytes(
		           {reinterpret_cast<const std::uint8_t*>(body.data()), body.size()}) &&
		       endpoint.send(message) == wire::SendResult::Sent;
	}

	void step()
	{
		const auto now = std::uint32_t(clock.elapsed());
		endpoint.poll(now);
		if (endpoint.tx_active() || line.bytesToWrite() > 0)
			return;
		constexpr std::array nonsense{std::byte{0xde}, std::byte{0xad}, std::byte{0xbe}};
		if (const auto reply = server->reply(); !reply.empty()) {
			if (clock.elapsed() < replyAtMs) {
				// A device that is long about its answer still pushes.
				pushDue(now);
				return;
			}
			const bool lost = wentWrong() && options.fault == Fault::Missing;
			if (lost ||
			    send(wentWrong() && options.fault == Fault::Wrong ? Input(nonsense) : reply)) {
				server->releaseReply();
				++replies;
			}
			return;
		}
		if (stray.exchange(false) && send(nonsense))
			return;
		if (endpoint.has_packet()) {
			const auto packet = endpoint.pop_packet();
			const Input request{reinterpret_cast<const std::byte*>(packet.data().data()),
			                    packet.data().size()};
			if (startsDiscovery(request))
				accept();
			if (push)
				push->bind(server->session());
			++requests;
			(void)server->receiveFrame(request);
			replyAtMs = clock.elapsed() + replyAfterMs;
			return step();
		}
		pushDue(now);
	}

	void pushDue(std::uint32_t now)
	{
		if (!push)
			return;
		push->bind(server->session());
		if (const auto due = push->pump(now, true); !due.empty() && send(due))
			++pushed;
	}
};

SerialPeer::SerialPeer(QIODevice& line, PeerOptions options, QObject* parent)
    : QObject(parent), d(std::make_unique<Impl>(line, options))
{}

SerialPeer::~SerialPeer() = default;

quint64 SerialPeer::requests() const
{
	return d->requests;
}

quint64 SerialPeer::pushes() const
{
	return d->pushed;
}

void SerialPeer::setReplyAfter(int milliseconds)
{
	d->replyAfterMs = milliseconds;
}

void SerialPeer::sendStray()
{
	d->stray = true;
}
} // namespace serial_bench
