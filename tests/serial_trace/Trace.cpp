// What the Qt serial transport does over a PTY, as an ordered trace of its
// observable state, for a fixed set of peer behaviours: its signals, its
// answers, and the bytes it put on the wire for every request (the COBS frame,
// in hex). The trace is the golden that moving SerialTransport onto the link
// transport must reproduce. A line that depends on timing is not in it: the
// airtime deadline is shown as the budget the formula gives and whether the
// timeout fired inside a window around it, never as a measured time. MIT.
#include <integration/qt/SerialTransport.hpp>
#include <integration/serial/Profile.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <integration/tcp/ReadManyProfile.hpp>
#include <integration/tcp/Server.hpp>
#include <resource/BytesFile.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/ReadManyWire.hpp>
#include <cobs/Cobs.h>
#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QElapsedTimer>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <fcntl.h>
#include <pty.h>
#include <termios.h>
#include <unistd.h>

namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace ew = telemetry::protocol::encoded;
namespace many = telemetry::protocol::encoded::read_many;
namespace serial = telemetry::integration::serial;

namespace {
using Input = std::span<const std::byte>;
using Output = std::span<std::byte>;
using Link = cobs::Endpoint<wire::Pool<4, 1>, serial::FrameFormat>;

struct Device {
	std::uint32_t read() noexcept
	{
		return 42;
	}
} device;

constexpr telemetry::Model model{
    telemetry::group("test", telemetry::field<&Device::read>("Value", device))};
constexpr telemetry::descriptor::Descriptor descriptor{model};
constexpr auto packed = telemetry::descriptor::packDescriptor<descriptor>();
constexpr std::uint32_t valueId = telemetry::idOf<model, "test/Value">();

std::string hex(const QByteArray& bytes)
{
	return bytes.toHex().toStdString();
}

std::string quote(const QString& text)
{
	return "\"" + text.toStdString() + "\"";
}

bool await(const std::function<bool()>& done, int milliseconds = 30000)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return done();
}

// Time passes with nothing awaited: what must not happen, does not.
void settle(int milliseconds)
{
	QElapsedTimer span;
	span.start();
	while (span.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
}

// A device that answers one whole frame at a time, as the firmware does.
class Responder {
public:
	virtual ~Responder() = default;
	// The reply's length in output, or 0 for no reply.
	virtual std::size_t dispatch(Input request, Output output) = 0;

protected:
	// A LIST from cursor 0 begins every host's discovery: a new connection.
	static bool startsDiscovery(Input frame) noexcept
	{
		if (frame.size() != resource::protocol::wire::listRequestSize ||
		    frame[0] != std::byte(resource::protocol::Op::List))
			return false;
		for (std::size_t i = 1; i < frame.size(); ++i)
			if (frame[i] != std::byte{0})
				return false;
		return true;
	}
};

// descriptor.bin, session.bin, read-many.bin, batch.bin: what TCP serves.
class FullDevice final : public Responder {
	using Served = tcp::DeviceServer<model, {.rxBytes = 2048, .txBytes = 2048}>;
	Served served_;

public:
	std::size_t dispatch(Input request, Output output) override
	{
		if (served_.receiveFrame(request).status != tcp::Status::Ready)
			return 0;
		const auto reply = served_.outgoing(0);
		const auto size = reply.size() <= output.size() ? reply.size() : 0;
		std::copy_n(reply.begin(), size, output.begin());
		served_.sent();
		return size;
	}
};

// A Server over a file table of its own and, optionally, a ReadMany profile.
template<std::size_t Files>
class TableDevice : public Responder {
protected:
	alignas(32) std::array<std::byte, model.maxScratch()> scratch_{};
	telemetry::Workspace workspace_{scratch_};
	std::array<std::byte, 2048> rx_{}, tx_{};

public:
	std::size_t serve(tcp::Server& server, Input request, Output output)
	{
		if (server.receiveFrame(request).status != tcp::Status::Ready)
			return 0;
		const auto reply = server.reply();
		const auto size = reply.size() <= output.size() ? reply.size() : 0;
		std::copy_n(reply.begin(), size, output.begin());
		server.releaseReply();
		return size;
	}
};

// descriptor.bin, session.bin, read-many.bin: ReadMany present, Batch absent.
class ReadManyDevice final : public TableDevice<3> {
	tcp::ReadManyProfile profile_{packed, descriptor.fingerprint()};
	tcp::Server server_{model.view(), workspace_, profile_, rx_, tx_};

public:
	std::size_t dispatch(Input request, Output output) override
	{
		if (startsDiscovery(request)) {
			server_.reset();
			profile_.reset();
		}
		return serve(server_, request, output);
	}
};

// The files a device lists, the Descriptor first; read-many.bin and batch.bin
// carry a capability naming `session`. No session.bin: the older epoch
// profile when read-many.bin is there, the Descriptor alone when it is not.
template<bool ReadMany, bool Batch>
class FilesDevice final : public TableDevice<3> {
	resource::BytesFile descriptorFile_{std::span<const std::byte>{packed}};
	std::array<std::byte, many::capabilityBytes> capability_{};
	resource::BytesFile capabilityFile_;
	static constexpr std::size_t count = 1 + (ReadMany ? 1 : 0) + (Batch ? 1 : 0);

	static std::array<std::byte, many::capabilityBytes> record()
	{
		std::array<std::byte, many::capabilityBytes> bytes{};
		(void)many::writeCapability(bytes, {7, descriptor.fingerprint()});
		return bytes;
	}

	resource::FileSystem<count> table_;
	tcp::Server server_;

	static resource::FileSystem<count> make(resource::BytesFile& descriptorFile,
	                                        resource::BytesFile& capabilityFile)
	{
		if constexpr (ReadMany && Batch)
			return resource::filesystem(resource::file("/telemetry/descriptor.bin", descriptorFile),
			                            resource::file("/telemetry/read-many.bin", capabilityFile),
			                            resource::file("/telemetry/batch.bin", capabilityFile));
		else if constexpr (ReadMany)
			return resource::filesystem(resource::file("/telemetry/descriptor.bin", descriptorFile),
			                            resource::file("/telemetry/read-many.bin", capabilityFile));
		else
			return resource::filesystem(
			    resource::file("/telemetry/descriptor.bin", descriptorFile));
	}

public:
	FilesDevice()
	    : capability_(record()), capabilityFile_(std::span<const std::byte>{capability_}),
	      table_(make(descriptorFile_, capabilityFile_)),
	      server_(model.view(), workspace_, table_.view(), rx_, tx_)
	{}

	std::size_t dispatch(Input request, Output output) override
	{
		if (startsDiscovery(request))
			server_.reset();
		return serve(server_, request, output);
	}
};

enum class Profile {
	Full,
	ReadMany,
	Epoch,
	DescriptorOnly,
	Broken
};

std::unique_ptr<Responder> responder(Profile profile)
{
	switch (profile) {
		case Profile::Full:
			return std::make_unique<FullDevice>();
		case Profile::ReadMany:
			return std::make_unique<ReadManyDevice>();
		case Profile::Epoch:
			return std::make_unique<FilesDevice<true, false>>();
		case Profile::DescriptorOnly:
			return std::make_unique<FilesDevice<false, false>>();
		case Profile::Broken:
			return std::make_unique<FilesDevice<true, true>>();
	}
	return {};
}

// What the peer does with a request frame. The decision sees the request's
// number (1 for the first after the connection's synchronising delimiter) and
// whether it is an Encoded one.
enum class Act {
	Reply,
	Drop,     // no answer
	Garbage,  // a valid frame whose body is neither Resource nor Encoded
	BadFrame, // the real reply with one byte changed on the wire
	Close     // close the line instead of answering
};
using Decide = std::function<Act(unsigned number, bool encoded)>;

class Peer {
	int master_ = -1;
	std::string name_;
	Link link_;
	std::unique_ptr<Responder> responder_;
	Decide decide_;
	QByteArray tx_, segment_;
	qsizetype offset_ = 0;
	bool corrupt_ = false;
	QElapsedTimer elapsed_;
	QTimer timer_;
	std::array<std::byte, 2048> reply_{};
	unsigned number_ = 0;

public:
	// Every segment of the wire bytes, split at the delimiter, in hex.
	std::vector<std::string> wire;

	Peer(Profile profile, Decide decide)
	    : responder_(responder(profile)), decide_(std::move(decide))
	{
		int slave = -1;
		char name[128]{};
		if (openpty(&master_, &slave, name, nullptr, nullptr) != 0)
			std::exit(2);
		termios options{};
		if (tcgetattr(slave, &options) != 0)
			std::exit(2);
		cfmakeraw(&options);
		if (tcsetattr(slave, TCSANOW, &options) != 0)
			std::exit(2);
		if (fcntl(master_, F_SETFL, O_NONBLOCK) != 0)
			std::exit(2);
		name_ = name;
		::close(slave);
		if (!link_.bind(
		        [this](std::span<const std::uint8_t> bytes) noexcept {
			        if (!tx_.isEmpty())
				        return false;
			        tx_ = {reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())};
			        if (corrupt_ && tx_.size() > 4) {
				        tx_[2] = tx_[2] == '\x77' ? '\x78' : '\x77';
				        corrupt_ = false;
			        }
			        offset_ = 0;
			        return true;
		        },
		        [this]() noexcept {
			        return !tx_.isEmpty();
		        }))
			std::exit(2);
		elapsed_.start();
		QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
			step();
		});
		timer_.start(1);
	}

	~Peer()
	{
		timer_.stop();
		if (master_ >= 0)
			::close(master_);
	}

	QString name() const
	{
		return QString::fromLocal8Bit(name_.c_str());
	}

	void closeLine()
	{
		timer_.stop();
		if (master_ >= 0)
			::close(master_);
		master_ = -1;
	}

private:
	void record(const std::uint8_t* bytes, std::size_t count)
	{
		for (std::size_t i = 0; i < count; ++i) {
			if (bytes[i] == 0) {
				wire.push_back(segment_.isEmpty() ? std::string("(delimiter)")
				                                  : hex(segment_) + "00");
				segment_.clear();
			} else
				segment_.append(char(bytes[i]));
		}
	}

	void step()
	{
		if (master_ < 0)
			return;
		std::array<std::uint8_t, 1024> bytes{};
		for (;;) {
			const auto count = ::read(master_, bytes.data(), bytes.size());
			if (count <= 0)
				break;
			record(bytes.data(), std::size_t(count));
			link_.consume(std::span{bytes}.first(std::size_t(count)));
		}
		link_.poll(std::uint32_t(elapsed_.elapsed()));
		if (!tx_.isEmpty()) {
			// Deliberate fragmentation crosses the kernel, QSerialPort and COBS.
			const auto count = ::write(master_, tx_.constData() + offset_,
			                           std::size_t(std::min(qsizetype(17), tx_.size() - offset_)));
			if (count > 0)
				offset_ += count;
			if (offset_ == tx_.size()) {
				tx_.clear();
				offset_ = 0;
			}
			return;
		}
		if (link_.tx_active() || !link_.has_packet())
			return;
		auto packet = link_.pop_packet();
		const auto raw = packet.data();
		const Input request{reinterpret_cast<const std::byte*>(raw.data()), raw.size()};
		const bool encoded = !request.empty() && request[0] == std::byte{0x54};
		const auto act = decide_(++number_, encoded);
		if (act == Act::Close) {
			closeLine();
			return;
		}
		if (act == Act::Drop)
			return;
		auto size = responder_->dispatch(request, reply_);
		if (act == Act::Garbage) {
			reply_[0] = std::byte{0xa5};
			reply_[1] = std::byte{0x5a};
			reply_[2] = std::byte{0xa5};
			size = 3;
		}
		if (size == 0)
			return;
		auto message = link_.make_message(size);
		if (!message ||
		    !message.append_bytes({reinterpret_cast<const std::uint8_t*>(reply_.data()), size}))
			std::exit(2);
		corrupt_ = act == Act::BadFrame;
		if (link_.send(message) != wire::SendResult::Sent)
			std::exit(2);
	}
};

// One run of a scenario: a transport, its peer, and the lines they produce.
class Run {
public:
	Run(const char* name, Profile profile, Decide decide = {}) : name_(name)
	{
		peer_ = std::make_unique<Peer>(
		    profile, decide ? std::move(decide) : [](unsigned, bool) {
			    return Act::Reply;
		    });
		QObject::connect(&transport, &qt::SerialTransport::descriptorReceived, &transport,
		                 [this](QByteArray bytes) {
			                 event("descriptorReceived bytes=" + std::to_string(bytes.size()) +
			                       " sha1=" +
			                       QCryptographicHash::hash(bytes, QCryptographicHash::Sha1)
			                           .toHex()
			                           .toStdString());
		                 });
		QObject::connect(&transport, &qt::SerialTransport::packetAccepted, &transport,
		                 [this](quint32 session, quint32 id) {
			                 ++accepted;
			                 event("packetAccepted session=" + std::to_string(session) +
			                       " id=" + std::to_string(id));
		                 });
		QObject::connect(&transport, &qt::SerialTransport::packetReceived, &transport,
		                 [this](QByteArray bytes, quint32 session, quint32 id, qint64 arrival) {
			                 ++received;
			                 event("packetReceived session=" + std::to_string(session) +
			                       " id=" + std::to_string(id) + " arrival=" +
			                       (arrival > 0 ? "set" : "unset") + " bytes=" + hex(bytes));
		                 });
		QObject::connect(&transport, &qt::SerialTransport::pushReceived, &transport,
		                 [this](QByteArray bytes, qint64) {
			                 event("pushReceived bytes=" + hex(bytes));
		                 });
		QObject::connect(&transport, &qt::SerialTransport::transportError, &transport,
		                 [this](QString text) {
			                 ++errors;
			                 if (waiting.isValid())
				                 failedAfterMs = waiting.elapsed();
			                 event("transportError " + quote(plain(text)));
		                 });
	}

	~Run()
	{
		transport.close();
	}

	qt::SerialTransport transport;

	Peer& peer() const
	{
		return *peer_;
	}

	unsigned accepted = 0, received = 0, errors = 0;
	QElapsedTimer waiting;
	qint64 failedAfterMs = -1;

	// The PTY's own name differs between runs.
	QString plain(QString text) const
	{
		return text.replace(peer_->name(), QStringLiteral("<pty>"));
	}

	void line(const std::string& text) const
	{
		std::printf("%s %s\n", name_, text.c_str());
		std::fflush(stdout);
	}

	// What happened since the last flush: the transport's signals in the order
	// they arrived, then what the peer saw on the wire. The two are separate
	// streams, each in its own order, so a race between them cannot show.
	void event(const std::string& text)
	{
		events_.push_back(text);
	}

	void flush()
	{
		for (const auto& text : events_)
			line("event " + text);
		events_.clear();
		for (const auto& text : peer_->wire)
			line("wire " + text);
		peer_->wire.clear();
	}

	void state(const char* label)
	{
		line(
		    std::string("state ") + label + " ready=" + (transport.ready() ? "1" : "0") +
		    " canStage=" + (transport.canStage() ? "1" : "0") +
		    " quiescent=" + (transport.locallyQuiescent() ? "1" : "0") +
		    " epoch=" + (transport.epochSession() ? "1" : "0") + " readMany=" +
		    (transport.readManyCapability().isEmpty() ? "-" : hex(transport.readManyCapability())) +
		    " batch=" +
		    (transport.batchCapability().isEmpty() ? "-" : hex(transport.batchCapability())) +
		    " target=" + quote(plain(transport.target())) +
		    " peer=" + plain(transport.peerAddress()).toStdString());
	}

	// Connect with the Encoded profile under `session`, and wait for the
	// transport to say ready, files-only or fail.
	void connect(quint32 session, qint32 baud = 115200)
	{
		const auto before = errors;
		line("connect session=" + std::to_string(session) + " baud=" + std::to_string(baud));
		transport.setTarget(peer_->name(), baud);
		transport.open(qt::Opening::encoded(session));
		await([&] {
			return transport.ready() || transport.filesOnly() || errors != before;
		});
		settle(50);
		flush();
		state("after connect");
	}

	// One Field read under `session`, asking for `expected` bytes of reply.
	// Stops when the reply arrived or the transport failed.
	void exchange(quint32 session, quint32 id, std::uint32_t expected = 4)
	{
		std::array<std::byte, ew::headerBytes> request{};
		ew::Header header;
		header.session = session;
		header.requestId = id;
		header.endpoint = valueId;
		header.expectedResponseBytes = expected;
		if (ew::writeHeader(request, header) != ew::Status::Ok)
			std::exit(2);
		line("canStage=" + std::string(transport.canStage() ? "1" : "0"));
		const bool staged = transport.stage({request, session, id});
		line("stage=" + std::string(staged ? "1" : "0") +
		     " canStage=" + (transport.canStage() ? "1" : "0"));
		if (!staged)
			return;
		const auto before = received, failures = errors;
		waiting.start();
		failedAfterMs = -1;
		const bool sent = transport.sendStaged();
		line("sendStaged=" + std::string(sent ? "1" : "0"));
		if (!sent) {
			await([&] {
				return errors != failures;
			});
			settle(50);
			flush();
			return;
		}
		await([&] {
			return received != before || errors != failures;
		});
		settle(50);
		flush();
		state("after exchange");
	}

	// The airtime deadline: the budget the formula gives for what was staged,
	// and whether the timeout fired inside a window around it. A time measured
	// is never printed; Qt's coarse timers may fire a few percent early.
	void deadline(std::size_t request, std::size_t response, std::uint32_t baud)
	{
		const auto budget = qt::SerialTransport::exchangeTimeoutMs(request, response, baud, 5000);
		const bool inside =
		    failedAfterMs >= qint64(budget * 0.9) && failedAfterMs <= qint64(budget) + 1500;
		line("deadline budget=" + std::to_string(budget) +
		     "ms firedInsideWindow=" + (inside ? "1" : "0"));
	}

private:
	const char* name_;
	std::unique_ptr<Peer> peer_;
	std::vector<std::string> events_;
};

// ---------------------------------------------------------------- scenarios

void statics()
{
	Run run("statics", Profile::Full);
	run.line("limits maxBody=" + std::to_string(qt::SerialTransport::maxBodyBytes()) +
	         " minBaud=" + std::to_string(qt::SerialTransport::minBaudRate()) +
	         " maxBaud=" + std::to_string(qt::SerialTransport::maxBaudRate()));

	struct Case {
		std::size_t request, response;
		std::uint32_t baud, margin;
	};

	for (const auto& c : std::array{
	         Case{0, 0, 115200, 0}, Case{20, 2048, 115200, 5000}, Case{20, 2048, 1200, 5000},
	         Case{32, 36, 9600, 5000}, Case{32, 2032, 9600, 5000}, Case{2048, 2048, 115200, 100},
	         Case{2048, 2048, 4000000, 0}, Case{2049, 0, 115200, 0}, Case{0, 2049, 115200, 0},
	         Case{1, 1, 1199, 0}, Case{1, 1, 4000001, 0}, Case{2048, 2048, 1200, 0}})
		run.line("exchangeTimeoutMs request=" + std::to_string(c.request) +
		         " response=" + std::to_string(c.response) + " baud=" + std::to_string(c.baud) +
		         " margin=" + std::to_string(c.margin) + " -> " +
		         std::to_string(qt::SerialTransport::exchangeTimeoutMs(c.request, c.response,
		                                                               c.baud, c.margin)));
	run.state("fresh");
	run.line("stage before ready=" + std::string(run.transport.stage({}) ? "1" : "0"));
	run.line("sendStaged before ready=" + std::string(run.transport.sendStaged() ? "1" : "0"));
	run.transport.setTarget(QStringLiteral("  COM6  "), 9600);
	run.state("target set");
	run.transport.setTarget(QStringLiteral("   "));
	run.state("target blank");
	run.line("end");
}

// Nothing opens: the reason, in the transport's own words.
void openFailures()
{
	Run run("open-failures", Profile::Full);
	const auto fail = [&](const char* label, const std::function<void()>& act) {
		const auto before = run.errors;
		run.line(label);
		act();
		await([&] {
			return run.errors != before;
		});
		settle(50);
		run.flush();
		run.state("after");
	};
	fail("absent port", [&] {
		run.transport.setTarget(QStringLiteral("/dev/telemetry-trace-absent"), 115200);
		run.transport.open(qt::Opening::encoded(5));
	});
	fail("blank port", [&] {
		run.transport.setTarget(QStringLiteral("  "), 115200);
		run.transport.open(qt::Opening::encoded(5));
	});
	fail("baud below the minimum", [&] {
		run.transport.setTarget(run.peer().name(), 1199);
		run.transport.open(qt::Opening::encoded(5));
	});
	fail("baud above the maximum", [&] {
		run.transport.setTarget(run.peer().name(), 4000001);
		run.transport.open(qt::Opening::encoded(5));
	});
	fail("zero session", [&] {
		run.transport.setTarget(run.peer().name(), 115200);
		run.transport.open(qt::Opening::encoded(0));
	});
	fail("open without a target", [&] {
		run.transport.setTarget(QString{});
		run.transport.open(qt::Opening::encoded(5));
	});
	run.line("end");
}

// The profile TCP serves: Encoded admitted under the requested session, both
// capabilities named; two exchanges; refusals of what cannot be staged; a
// close, and the same transport opened again through its target.
void healthy()
{
	Run run("healthy", Profile::Full);
	run.state("fresh");
	run.connect(5);
	run.exchange(5, 1);
	run.exchange(5, 2);
	// What stage() refuses.
	{
		std::array<std::byte, ew::headerBytes> request{};
		ew::Header header;
		header.session = 5;
		header.requestId = 3;
		header.endpoint = valueId;
		header.expectedResponseBytes = 4;
		header.reply = true;
		(void)ew::writeHeader(request, header);
		run.line("stage a reply=" + std::string(run.transport.stage({request, 5, 3}) ? "1" : "0"));
		header.reply = false;
		header.expectedResponseBytes = 2048;
		(void)ew::writeHeader(request, header);
		run.line("stage a response too large=" +
		         std::string(run.transport.stage({request, 5, 3}) ? "1" : "0"));
		run.line("stage a short frame=" +
		         std::string(run.transport.stage({Input{request}.first(8), 5, 3}) ? "1" : "0"));
		header.expectedResponseBytes = 4;
		(void)ew::writeHeader(request, header);
		run.line("stage then discard=" +
		         std::string(run.transport.stage({request, 5, 3}) ? "1" : "0"));
		run.transport.discardStaged();
		run.line("sendStaged after discard=" + std::string(run.transport.sendStaged() ? "1" : "0"));
	}
	run.transport.close();
	run.flush();
	run.state("after close");
	settle(100);
	run.flush();
	run.transport.setTarget(run.peer().name(), 115200);
	run.line("open session=6");
	const auto before = run.errors;
	run.transport.open(qt::Opening::encoded(6));
	await([&] {
		return run.transport.ready() || run.errors != before;
	});
	settle(50);
	run.flush();
	run.state("after open");
	run.exchange(6, 1);
	run.transport.close();
	run.flush();
	run.state("end");
	run.line("end");
}

void readManyRequired()
{
	Run run("full-readmany-required", Profile::Full);
	run.connect(5);
	run.exchange(5, 1);
	run.transport.close();
	run.line("end");
}

void readManyOnly()
{
	Run run("readmany-without-batch", Profile::ReadMany);
	run.connect(5);
	run.exchange(5, 1);
	run.transport.close();
	run.line("end");
}

void descriptorOnly()
{
	Run run("descriptor-only", Profile::DescriptorOnly);
	run.connect(5);
	run.exchange(5, 1);
	run.transport.close();
	run.line("end");
}

// Requiring ReadMany is the caller's policy: the device connects, and the
// caller, finding no capability after ready, closes with its own words.
void descriptorOnlyRefused()
{
	Run run("descriptor-only-readmany-required", Profile::DescriptorOnly);
	run.connect(5);
	if (run.transport.ready() && run.transport.readManyCapability().isEmpty()) {
		run.line("caller: ReadMany required, the device lists none; closing");
		run.transport.close();
		run.state("after caller close");
	}
	run.line("end");
}

// The older epoch profile: no session.bin, read-many.bin names the session.
void epoch()
{
	Run run("epoch", Profile::Epoch);
	run.connect(5);
	run.exchange(7, 1);
	run.transport.close();
	run.state("after close");
	run.line("end");
}

void epochWithoutRequirement()
{
	Run run("epoch-optional", Profile::Epoch);
	run.connect(5);
	run.exchange(7, 1);
	run.line("end");
}

void brokenProfile()
{
	Run run("broken-profile", Profile::Broken);
	run.connect(5);
	run.line("end");
}

// The peer answers the first two requests, then nothing: discovery waits for
// the airtime deadline of the request it is in.
void silentMidDiscovery()
{
	Run run("silent-mid-discovery", Profile::Full, [](unsigned number, bool) {
		return number <= 2 ? Act::Reply : Act::Drop;
	});
	run.waiting.start();
	run.connect(5);
	run.deadline(20, serial::maxBodyBytes, 115200);
	run.line("end");
}

void silentExchange()
{
	Run run("silent-exchange", Profile::Full, [](unsigned, bool encoded) {
		return encoded ? Act::Drop : Act::Reply;
	});
	run.connect(5);
	run.exchange(5, 1);
	run.deadline(ew::headerBytes, ew::headerBytes + 4, 115200);
	run.state("after timeout");
	run.line("end");
}

// A large reply asked for at a low rate: the deadline is airtime, not a constant.
void silentExchangeSlowLine()
{
	Run run("silent-exchange-9600", Profile::Full, [](unsigned, bool encoded) {
		return encoded ? Act::Drop : Act::Reply;
	});
	run.connect(5, 9600);
	run.exchange(5, 1, 2000);
	run.deadline(ew::headerBytes, ew::headerBytes + 2000, 9600);
	run.line("end");
}

void explicitTimeout()
{
	Run run("explicit-timeout", Profile::Full, [](unsigned, bool encoded) {
		return encoded ? Act::Drop : Act::Reply;
	});
	run.transport.setTimeout(300);
	run.connect(5);
	run.exchange(5, 1, 2000);
	const bool inside = run.failedAfterMs >= 270 && run.failedAfterMs <= 300 + 1500;
	run.line(std::string("deadline budget=300ms firedInsideWindow=") + (inside ? "1" : "0"));
	run.line("end");
}

// A timeout set and then taken back: zero is the automatic airtime budget again,
// as it is before any is set.
void automaticTimeoutRestored()
{
	Run run("automatic-restored", Profile::Full, [](unsigned, bool encoded) {
		return encoded ? Act::Drop : Act::Reply;
	});
	run.transport.setTimeout(300);
	run.transport.setTimeout(0);
	run.connect(5);
	run.exchange(5, 1);
	run.deadline(ew::headerBytes, ew::headerBytes + 4, 115200);
	run.line("end");
}

void malformedDiscovery()
{
	Run run("malformed-discovery", Profile::Full, [](unsigned number, bool) {
		return number == 2 ? Act::Garbage : Act::Reply;
	});
	run.connect(5);
	run.line("end");
}

void malformedEncoded()
{
	Run run("malformed-encoded", Profile::Full, [](unsigned, bool encoded) {
		return encoded ? Act::Garbage : Act::Reply;
	});
	run.connect(5);
	run.exchange(5, 1);
	run.line("end");
}

// A reply whose frame is damaged on the wire is dropped by the link, so the
// exchange ends at its deadline.
void damagedFrame()
{
	Run run("damaged-frame", Profile::Full, [](unsigned, bool encoded) {
		return encoded ? Act::BadFrame : Act::Reply;
	});
	run.transport.setTimeout(400);
	run.connect(5);
	run.exchange(5, 1);
	run.line("end");
}

void closesMidDiscovery()
{
	Run run("closes-mid-discovery", Profile::Full, [](unsigned number, bool) {
		return number == 2 ? Act::Close : Act::Reply;
	});
	run.connect(5);
	run.state("settled");
	run.line("end");
}

void closesInsteadOfAnswering()
{
	Run run("closes-instead-of-answering", Profile::Full, [](unsigned, bool encoded) {
		return encoded ? Act::Close : Act::Reply;
	});
	run.transport.setTimeout(3000);
	run.connect(5);
	run.exchange(5, 1);
	run.state("settled");
	run.line("end");
}

// Closed by the device with nothing on its way. That the reply is in before is
// waited for: a reply and a hangup some microseconds apart race each other to a
// port that is read on a thread of its own.
void closesAfterReply()
{
	Run run("closes-after-reply", Profile::Full);
	run.transport.setTimeout(3000);
	run.connect(5);
	run.exchange(5, 1);
	run.peer().closeLine();
	await([&] {
		return run.errors != 0;
	});
	settle(50);
	run.flush();
	run.state("settled");
	run.line("end");
}

void shortWrite()
{
	{
		Run run("short-write-in-discovery", Profile::Full);
		run.transport.setWriteChunkBytes(8);
		run.connect(5);
		run.line("end");
	}
	{
		Run run("short-write-in-exchange", Profile::Full);
		run.connect(5);
		run.transport.setWriteChunkBytes(8);
		run.exchange(5, 1);
		run.state("settled");
		run.line("end");
	}
}

// A request in flight when the transport is closed: nothing arrives after.
void closeWhileAwaiting()
{
	Run run("close-while-awaiting", Profile::Full, [](unsigned, bool encoded) {
		return encoded ? Act::Drop : Act::Reply;
	});
	run.connect(5);
	std::array<std::byte, ew::headerBytes> request{};
	ew::Header header;
	header.session = 5;
	header.requestId = 1;
	header.endpoint = valueId;
	header.expectedResponseBytes = 4;
	(void)ew::writeHeader(request, header);
	run.line("stage=" + std::string(run.transport.stage({request, 5, 1}) ? "1" : "0"));
	run.line("sendStaged=" + std::string(run.transport.sendStaged() ? "1" : "0"));
	run.transport.close();
	run.state("closed");
	settle(400);
	run.flush();
	run.line("end");
}

// Connect again while open: the first connection's posted events are dropped.
void reconnectWhileOpen()
{
	Run run("reconnect-while-open", Profile::Full);
	run.connect(5);
	run.exchange(5, 1);
	run.connect(8);
	run.exchange(8, 1);
	run.line("end");
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	statics();
	openFailures();
	healthy();
	readManyRequired();
	readManyOnly();
	descriptorOnly();
	descriptorOnlyRefused();
	epoch();
	epochWithoutRequirement();
	brokenProfile();
	silentMidDiscovery();
	silentExchange();
	silentExchangeSlowLine();
	explicitTimeout();
	automaticTimeoutRestored();
	malformedDiscovery();
	malformedEncoded();
	damagedFrame();
	closesMidDiscovery();
	closesInsteadOfAnswering();
	closesAfterReply();
	shortWrite();
	closeWhileAwaiting();
	reconnectWhileOpen();
	std::printf("trace complete\n");
	return 0;
}
