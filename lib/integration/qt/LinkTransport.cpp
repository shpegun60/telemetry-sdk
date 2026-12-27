/*
 * @file LinkTransport.cpp
 * @brief Bounded link I/O and sequential Descriptor Resource bootstrap.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * This is TcpTransport's former implementation with its socket replaced by a
 * Link and its FrameReader by a Framer. The order of every step is unchanged;
 * tests/link_transport holds the trace that proves it.
 */
#include <integration/qt/LinkTransport.hpp>
#include <integration/qt/DescriptorBootstrap.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/type/WireTypes.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/SubscribeWire.hpp>
#include <QtCore/QTimer>
#include <algorithm>
#include <array>
#include <limits>

namespace telemetry::integration::qt {
namespace {
// How long past its limit a request's exchange is kept before the transport
// gives the connection up: longer than the session's 100 ms backstop pass.
constexpr int requestGraceMs = 250;
namespace rc = resource::protocol::client;
namespace ew = telemetry::protocol::encoded;
using Op = resource::protocol::Op;
using Input = telemetry::client::Input;

Input input(const QByteArray& bytes)
{
	return {reinterpret_cast<const std::byte*>(bytes.constData()),
	        static_cast<std::size_t>(bytes.size())};
}

QByteArray copy(Input bytes)
{
	return {reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())};
}

// A push or a reply of the Encoded protocol, whatever its session.
bool encodedFrame(Input frame)
{
	return telemetry::protocol::encoded::subscribe::isPush(frame) || bool(ew::parse(frame));
}

// The link is dereferenced while the transport is built; a missing one is a
// programming error, reported before anything is connected.
telemetry::integration::qt::Link&
required(const std::unique_ptr<telemetry::integration::qt::Link>& link)
{
	Q_ASSERT(link);
	return *link;
}
} // namespace

struct LinkTransport::Impl {
	enum class Phase {
		Closed,
		Connecting,
		List,
		Stat,
		Read,
		Write,
		Encoded,
		// Discovery listed the files correctly but found no usable descriptor:
		// only Resource requests are sent, for the device's files.
		FilesOnly
	};
	LinkTransport& owner;
	std::unique_ptr<Link> link;
	std::unique_ptr<telemetry::integration::link::Framer> framer;
	QIODevice& device;
	Options options;
	QTimer timeout, discoveryTimeout;
	QByteArray incoming, tx;
	// When the bytes in incoming arrived: the link's stamp for a link that reads
	// on a thread of its own, the time they were read otherwise (PL-2 b).
	qint64 incomingArrival = 0;
	telemetry::integration::qt::DescriptorBootstrap discovery;
	qsizetype offset = 0;
	int writeChunk = std::numeric_limits<int>::max(), timeoutMs = 10000;
	// The deadline the medium gave the packet staged; not above zero leaves it to timeoutMs.
	int exchangeMs = -1;
	quint32 session = 0, requestId = 0;
	Phase phase = Phase::Closed;
	bool awaiting = false, staged = false, writing = false, notified = false;
	// A Resource request staged or outstanding after discovery. The framer reads
	// Resource replies only while it is set and returns to Encoded right after.
	bool resourceStaged = false, resourceExchange = false;
	std::uint8_t resourceOperation = 0;
	quint64 generation = 0;

	template<class Callback>
	void later(int milliseconds, Callback callback)
	{
		const auto epoch = generation;
		QTimer::singleShot(milliseconds, &owner,
		                   [this, epoch, callback = std::move(callback)]() mutable {
			                   if (epoch == generation)
				                   callback();
		                   });
	}

	Impl(LinkTransport& parent, std::unique_ptr<Link> channel,
	     std::unique_ptr<telemetry::integration::link::Framer> frames, Options settings)
	    : owner(parent), link(std::move(channel)), framer(std::move(frames)),
	      device(required(link).device()), options(std::move(settings))
	{
		Q_ASSERT(link && framer);
		timeout.setSingleShot(true);
		// A coarse timer may fire up to 5 % early: before a long request's own limit.
		timeout.setTimerType(Qt::PreciseTimer);
		discoveryTimeout.setSingleShot(true);
		QObject::connect(link.get(), &Link::opened, &owner, [this] {
			// The link is open: the deadline set for opening is over, and the first
			// Resource request starts its own.
			timeout.stop();
			phase = Phase::List;
			scheduleBootstrap();
		});
		QObject::connect(&device, &QIODevice::readyRead, &owner, [this] {
			receive();
		});
		QObject::connect(&device, &QIODevice::bytesWritten, &owner, [this](qint64) {
			flush();
		});
		QObject::connect(link.get(), &Link::lost, &owner, [this](const QString& reason) {
			if (phase != Phase::Closed)
				lost(reason);
		});
		QObject::connect(&timeout, &QTimer::timeout, &owner, [this] {
			fail(options.medium + QStringLiteral(" exchange timed out"));
		});
		QObject::connect(&discoveryTimeout, &QTimer::timeout, &owner, [this] {
			fail(options.texts.discoveryTimeout);
		});
	}

	void close(bool invalidatePosted = true)
	{
		if (invalidatePosted)
			++generation;
		phase = Phase::Closed;
		timeout.stop();
		discoveryTimeout.stop();
		link->close();
		incoming.clear();
		tx.clear();
		framer->close();
		awaiting = staged = writing = false;
		resourceStaged = resourceExchange = false;
	}

	void fail(QString reason)
	{
		if (phase == Phase::Closed)
			return;
		// Keep complete replies already received on this connection ordered before
		// its error. Explicit close/reconnect still invalidates every old delivery.
		close(false);
		auto* target = &owner;
		later(0, [target, reason = std::move(reason)] {
			Q_EMIT target->transportError(reason);
		});
	}

	void lost(QString reason)
	{
		// EOF can arrive with the final complete reply still in the link's buffer.
		// Ingest it before queuing failure; the core still applies its deadline.
		if (phase == Phase::Encoded || phase == Phase::FilesOnly)
			receive();
		fail(std::move(reason));
	}

	void connectProfile(Opening opening)
	{
		close();
		framer->reset();
		if (opening.isDescriptorOnly())
			discovery.reset();
		else if (options.deviceListsProfiles)
			discovery.resetSerial(opening.session());
		else
			discovery.resetOptionalEncoded(opening.session());
		phase = Phase::Connecting;
		timeout.start(timeoutMs);
		discoveryTimeout.start(options.discoveryTimeoutMs);
		link->open();
	}

	// The medium's bytes for one packet, or empty when the framer refuses it.
	QByteArray encode(Input packet)
	{
		const auto bound = framer->maxEncodedBytes(packet.size());
		if (bound == 0 || packet.empty())
			return {};
		QByteArray bytes(static_cast<qsizetype>(bound), Qt::Uninitialized);
		const resource::Output out{reinterpret_cast<std::byte*>(bytes.data()), bound};
		const auto written = framer->encode(packet, out);
		if (written == 0 || written > bound)
			return {};
		bytes.truncate(static_cast<qsizetype>(written));
		return bytes;
	}

	void scheduleBootstrap(int milliseconds = 0)
	{
		later(milliseconds, [this] {
			bootstrap();
		});
	}

	void bootstrap()
	{
		if (phase != Phase::List && phase != Phase::Stat && phase != Phase::Read &&
		    phase != Phase::Write)
			return;
		// Bytes the link still holds, such as a serial line's opening delimiter,
		// go out before the request does.
		if (awaiting || !tx.isEmpty() || device.bytesToWrite() != 0) {
			scheduleBootstrap(1);
			return;
		}
		if (!incoming.isEmpty() || device.bytesAvailable() != 0) {
			if (!options.sharedLine) {
				fail(options.texts.unsolicitedResource);
				return;
			}
			// What the host before left on the line; a whole frame that is not
			// its Encoded traffic still fails.
			receive();
			if (phase == Phase::Closed)
				return;
		}
		std::array<std::byte, 32> bytes{};
		const auto op = discovery.operation();
		const auto built = discovery.request(bytes);
		const auto request = built.status == rc::BuildStatus::Ok
		                         ? encode(Input{bytes}.first(built.written))
		                         : QByteArray{};
		if (request.isEmpty()) {
			fail(options.texts.cannotBuildResource);
			return;
		}
		if (!framer->expect(telemetry::integration::link::Expect::ResourceReply, op)) {
			fail(options.texts.resourceNotAtBoundary);
			return;
		}
		tx = request;
		offset = 0;
		awaiting = true;
		notified = false;
		const auto deadline =
		    owner.discoveryExchangeTimeoutMs(static_cast<std::size_t>(request.size()));
		timeout.start(deadline > 0 ? deadline : timeoutMs);
		flush();
	}

	void flush()
	{
		if (writing || tx.isEmpty() || phase == Phase::Closed || staged)
			return;
		writing = true;
		unsigned budget = 64;
		if (link->writesWholeFrames()) {
			// The frame goes in one write; whatever the port takes short of all of it
			// would leave half a frame on the line.
			const auto count = tx.size() - offset;
			if (count != 0 && device.write(tx.constData() + offset, count) != count) {
				writing = false;
				fail(phase == Phase::Encoded || phase == Phase::FilesOnly
				         ? options.texts.frameWriteRefused
				         : options.texts.resourceWriteRefused);
				return;
			}
			offset = tx.size();
		}
		while (offset < tx.size() && budget-- != 0) {
			const auto count = std::min<qsizetype>(tx.size() - offset, writeChunk);
			const auto accepted = device.write(tx.constData() + offset, count);
			if (accepted < 0) {
				writing = false;
				fail(device.errorString());
				return;
			}
			if (accepted == 0)
				break;
			offset += accepted;
		}
		const bool complete = offset == tx.size();
		const bool notify =
		    complete && !notified && (phase == Phase::Encoded || phase == Phase::FilesOnly);
		if (complete)
			notified = true;
		if (complete && device.bytesToWrite() == 0)
			tx.clear();
		writing = false;
		if (!complete)
			later(1, [this] {
				flush();
			});
		if (notify) {
			auto* target = &owner;
			const auto sentSession = session, sentId = requestId;
			later(0, [target, sentSession, sentId] {
				Q_EMIT target->packetAccepted(sentSession, sentId);
			});
		}
	}

	void enterFilesOnly()
	{
		awaiting = false;
		timeout.stop();
		discoveryTimeout.stop();
		framer->release();
		if (!framer->expect(telemetry::integration::link::Expect::EncodedReply, Op::Read)) {
			fail(QStringLiteral("Discovery did not end at a frame boundary"));
			return;
		}
		phase = Phase::FilesOnly;
		auto* target = &owner;
		later(0, [this, target] {
			if (phase == Phase::FilesOnly)
				Q_EMIT target->filesOnlyReached();
		});
	}

	bool resourceReply(Input bytes)
	{
		if (!discovery.accept(bytes))
			return false;
		phase = discovery.complete()                 ? Phase::Encoded
		        : discovery.operation() == Op::List  ? Phase::List
		        : discovery.operation() == Op::Stat  ? Phase::Stat
		        : discovery.operation() == Op::Write ? Phase::Write
		                                             : Phase::Read;
		return true;
	}

	void receive()
	{
		using telemetry::integration::link::Status;
		if (phase == Phase::Closed || phase == Phase::Connecting)
			return;
		unsigned budget = 32;
		while (budget-- != 0 && (device.bytesAvailable() != 0 || !incoming.isEmpty())) {
			if (incoming.isEmpty()) {
				incoming = device.read(4096);
				const auto stamped = link->lastArrivalNs();
				incomingArrival = stamped > 0 ? stamped : steadyNowNs();
			}
			if (incoming.isEmpty())
				break;
			const auto fed = framer->feed(input(incoming));
			incoming.remove(0, static_cast<qsizetype>(fed.consumed));
			if (fed.status == Status::NeedMore)
				continue;
			if (fed.status != Status::Ready) {
				fail(options.texts.malformedFrame.isEmpty()
				         ? QStringLiteral("Malformed or oversized ") + options.medium +
				               QStringLiteral(" frame")
				         : options.texts.malformedFrame);
				return;
			}
			if (options.sharedLine && phase != Phase::Encoded && encodedFrame(framer->frame())) {
				// This connection has asked for nothing Encoded yet: the frame
				// was meant for the host before.
				framer->release();
				continue;
			}
			if (phase == Phase::Encoded &&
			    telemetry::protocol::encoded::subscribe::isPush(framer->frame())) {
				// A push answers no request: it leaves the one awaited, and its
				// deadline, as they are.
				const auto bytes = copy(framer->frame());
				framer->release();
				auto* target = &owner;
				const auto arrival = incomingArrival;
				later(0, [target, bytes, arrival] {
					Q_EMIT target->pushReceived(bytes, arrival);
				});
				continue;
			}
			if ((phase == Phase::Encoded || phase == Phase::FilesOnly) && resourceExchange) {
				// A Resource reply has no identity; it answers the one outstanding
				// request. What follows it is framed as Encoded: a push, or a
				// reply with its own identity, passes; anything else fails there.
				if (!awaiting) {
					fail(QStringLiteral("Unsolicited Resource reply"));
					return;
				}
				const auto bytes = copy(framer->frame());
				framer->release();
				resourceExchange = awaiting = false;
				timeout.stop();
				if (!framer->expect(telemetry::integration::link::Expect::EncodedReply, Op::Read)) {
					fail(QStringLiteral("Resource reply did not end at a frame boundary"));
					return;
				}
				auto* target = &owner;
				const auto sentSession = session, sentId = requestId;
				const auto arrival = incomingArrival;
				later(0, [target, bytes, sentSession, sentId, arrival] {
					Q_EMIT target->packetReceived(bytes, sentSession, sentId, arrival);
				});
				continue;
			}
			if (phase == Phase::FilesOnly) {
				fail(options.texts.unsolicitedFrame);
				return;
			}
			if (phase == Phase::Encoded) {
				const auto parsed = ew::parse(framer->frame());
				if (!parsed || !parsed.header.reply) {
					fail(options.texts.invalidEncodedReply);
					return;
				}
				const auto bytes = copy(framer->frame());
				const auto header = parsed.header;
				framer->release();
				if (awaiting && header.session == session && header.requestId == requestId) {
					awaiting = false;
					timeout.stop();
				}
				auto* target = &owner;
				// Stamped as the frame completes, not a turn later when it is
				// handed on: the reading's time is its arrival (PL-2 b).
				const auto arrival = incomingArrival;
				later(0, [target, bytes, header, arrival] {
					Q_EMIT target->packetReceived(bytes, header.session, header.requestId, arrival);
				});
			} else {
				// A Resource packet has no identity. Never reinterpret a buffered tail
				// as the reply to a next request that has not yet been sent. On a
				// shared line the tail is the next frame, read as one of its own.
				if (options.sharedLine && !awaiting) {
					fail(options.texts.unsolicitedResource);
					return;
				}
				if (!awaiting || (!options.sharedLine &&
				                  (!incoming.isEmpty() || device.bytesAvailable() != 0))) {
					fail(options.texts.invalidDiscoveryReply);
					return;
				}
				if (!resourceReply(framer->frame())) {
					// A device whose list was read correctly stays open for its
					// files; only a broken protocol closes it.
					const auto refusal = discovery.refusal();
					if (discovery.listed() && refusal != DescriptorBootstrap::Refusal::None &&
					    refusal != DescriptorBootstrap::Refusal::Protocol)
						enterFilesOnly();
					else
						fail(options.texts.invalidDiscoveryReply);
					return;
				}
				awaiting = false;
				timeout.stop();
				framer->release();
				if (const auto total = discovery.descriptorTotal(); total != 0) {
					auto* target = &owner;
					const auto received = discovery.descriptorReceived();
					later(0, [target, received, total] {
						Q_EMIT target->discoveryProgressed(received, total);
					});
				}
				if (phase == Phase::Encoded) {
					discoveryTimeout.stop();
					if (!framer->expect(telemetry::integration::link::Expect::EncodedReply,
					                    Op::Read)) {
						fail(QStringLiteral("Descriptor did not end at a frame boundary"));
						return;
					}
					auto* target = &owner;
					const auto bytes = discovery.descriptor();
					later(0, [this, target, bytes] {
						if (phase == Phase::Encoded)
							Q_EMIT target->descriptorReceived(bytes);
					});
				} else {
					scheduleBootstrap();
				}
				break;
			}
		}
		if (device.bytesAvailable() != 0 || !incoming.isEmpty())
			later(0, [this] {
				receive();
			});
	}
};

LinkTransport::LinkTransport(std::unique_ptr<Link> link,
                             std::unique_ptr<telemetry::integration::link::Framer> framer,
                             Options options, QObject* parent)
    : telemetry::integration::qt::SessionTransport(parent),
      impl_(std::make_unique<Impl>(*this, std::move(link), std::move(framer), std::move(options)))
{}

LinkTransport::~LinkTransport()
{
	impl_->close();
}

Link& LinkTransport::link() noexcept
{
	return *impl_->link;
}

void LinkTransport::setOptions(Options options)
{
	impl_->options = std::move(options);
}

void LinkTransport::discover(Opening opening)
{
	if (!opening.isDescriptorOnly() && !opening.session()) {
		reportLater(impl_->options.texts.zeroSession);
		return;
	}
	impl_->connectProfile(opening);
}

bool LinkTransport::epochSession() const noexcept
{
	return ready() && impl_->discovery.epochSession();
}

void LinkTransport::reportLater(QString reason)
{
	impl_->close();
	auto* target = this;
	impl_->later(0, [target, reason = std::move(reason)] {
		Q_EMIT target->transportError(reason);
	});
}

int LinkTransport::discoveryExchangeTimeoutMs(std::size_t) const noexcept
{
	return -1;
}

int LinkTransport::packetTimeoutMs(const telemetry::client::Packet&) const noexcept
{
	return -1;
}

QByteArray LinkTransport::readManyCapability() const
{
	return ready() ? impl_->discovery.capability() : QByteArray{};
}

QByteArray LinkTransport::batchCapability() const
{
	return ready() ? impl_->discovery.batchCapability() : QByteArray{};
}

void LinkTransport::close()
{
	impl_->close();
}

bool LinkTransport::ready() const noexcept
{
	return impl_->phase == Impl::Phase::Encoded;
}

bool LinkTransport::filesOnly() const noexcept
{
	return impl_->phase == Impl::Phase::FilesOnly;
}

bool LinkTransport::restrictToFiles() noexcept
{
	if (impl_->phase == Impl::Phase::FilesOnly)
		return true;
	// Only a settled Encoded stream: nothing staged or outstanding.
	if (impl_->phase != Impl::Phase::Encoded || impl_->awaiting || impl_->staged)
		return false;
	impl_->phase = Impl::Phase::FilesOnly;
	return true;
}

DescriptorBootstrap::Refusal LinkTransport::discoveryRefusal() const noexcept
{
	return impl_->discovery.refusal();
}

QStringList LinkTransport::discoveredPaths() const
{
	return impl_->discovery.paths();
}

quint64 LinkTransport::refusedDescriptorSize() const noexcept
{
	return impl_->discovery.descriptorSize();
}

bool LinkTransport::canStage() const noexcept
{
	return (ready() || filesOnly()) && !impl_->awaiting && !impl_->staged && impl_->tx.isEmpty() &&
	       impl_->device.bytesToWrite() == 0;
}

QString LinkTransport::refusal(const telemetry::client::Packet& packet) const
{
	return packetTimeoutMs(packet) == 0
	           ? impl_->options.medium + QStringLiteral(" cannot carry this packet")
	           : QString{};
}

bool LinkTransport::stage(telemetry::client::Packet packet)
{
	if (!canStage() || !packet)
		return false;
	const bool resource = packet.reply == telemetry::client::ReplyFrame::Resource;
	// List, Stat, Read, Write and Save are framed after discovery, and a
	// files-only device takes nothing else.
	if ((resource && (packet.resourceOperation < 1 || packet.resourceOperation > 5)) ||
	    (!resource && filesOnly()))
		return false;
	const auto deadline = packetTimeoutMs(packet);
	if (deadline == 0)
		return false;
	auto bytes = impl_->encode(packet.bytes);
	if (bytes.isEmpty())
		return false;
	// The framer is switched only once the packet is really sent: a staged
	// packet may still be discarded, and then nothing about the stream changed.
	// The request's own time limit, when one is behind the packet, is how long
	// the exchange waits, and a little more: the request ends at its limit with
	// its own Timeout, which the session's passes, 100 ms apart, find before the
	// transport gives the connection up. The medium's rule or the exchange
	// timeout bounds the exchanges that carry no request.
	impl_->exchangeMs =
	    packet.timeoutMs != 0
	        ? static_cast<int>(std::min<std::uint32_t>(
	              packet.timeoutMs,
	              static_cast<std::uint32_t>(std::numeric_limits<int>::max() - requestGraceMs))) +
	              requestGraceMs
	        : deadline;
	impl_->resourceStaged = resource;
	impl_->resourceOperation = packet.resourceOperation;
	impl_->tx = std::move(bytes);
	impl_->session = packet.session;
	impl_->requestId = packet.requestId;
	impl_->offset = 0;
	impl_->staged = true;
	impl_->notified = false;
	return true;
}

bool LinkTransport::sendStaged()
{
	if (!impl_->staged || !(ready() || filesOnly()))
		return false;
	if (impl_->resourceStaged &&
	    !impl_->framer->expect(telemetry::integration::link::Expect::ResourceReply,
	                           static_cast<resource::protocol::Op>(impl_->resourceOperation))) {
		// Encoded traffic leaves the framer alone, exactly as before. A Resource
		// request switches it at a frame boundary; anything else is a broken stream.
		impl_->fail(QStringLiteral("Resource request is not at a frame boundary"));
		return false;
	}
	impl_->staged = false;
	impl_->awaiting = true;
	impl_->resourceExchange = impl_->resourceStaged;
	impl_->resourceStaged = false;
	impl_->timeout.start(impl_->exchangeMs > 0 ? impl_->exchangeMs : impl_->timeoutMs);
	impl_->flush();
	return ready() || filesOnly();
}

void LinkTransport::discardStaged()
{
	if (impl_->staged) {
		impl_->staged = false;
		impl_->tx.clear();
		impl_->resourceStaged = false;
	}
}

bool LinkTransport::locallyQuiescent() const noexcept
{
	return impl_->phase == Impl::Phase::Closed && impl_->link->quiescent() && impl_->tx.isEmpty() &&
	       impl_->incoming.isEmpty();
}

QString LinkTransport::peerAddress() const
{
	return impl_->link->peer();
}

void LinkTransport::setWriteChunkBytes(int bytes) noexcept
{
	impl_->writeChunk = bytes > 0 ? bytes : std::numeric_limits<int>::max();
}

bool LinkTransport::supportsResourceReplies() const noexcept
{
	return true;
}

void LinkTransport::setTimeout(int milliseconds) noexcept
{
	impl_->timeoutMs = milliseconds == 0 ? 10000 : std::clamp(milliseconds, 1, 60000);
}
} // namespace telemetry::integration::qt
