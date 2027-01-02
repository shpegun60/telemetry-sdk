// One host after another on a serial line whose device pushes values: the real
// SerialTransport over a PTY, COBS frames, a DeviceServer that nearly fills the
// line with pushes. A serial line has no connection, so what the device was
// sending to the host before is still on it when the next one opens the port;
// that must not break its opening. And a host that lists the files again keeps
// its session. Every failure is printed. Linux only. MIT.
#include <integration/qt/SerialPort.hpp>
#include <integration/qt/SerialTransport.hpp>
#include <integration/serial/Profile.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/ReadManyWire.hpp>
#include <wire/ListWire.hpp>
#include <cobs/Cobs.h>
#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtSerialPort/QSerialPort>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <fcntl.h>
#include <pty.h>
#include <termios.h>
#include <unistd.h>

namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace ew = telemetry::protocol::encoded;
namespace lists = telemetry::protocol::encoded::lists;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace rc = resource::protocol::client;
namespace serial = telemetry::integration::serial;

namespace {
unsigned checks = 0, failures = 0;
std::string scene;

void check(bool ok, const char* what)
{
	++checks;
	if (!ok) {
		++failures;
		std::printf("Next host, %s: FAILED: %s\n", scene.c_str(), what);
		std::fflush(stdout);
	}
}

bool await(const std::function<bool()>& done, int milliseconds = 8000)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return done();
}

void settle(int milliseconds)
{
	(void)await(
	    [] {
		    return false;
	    },
	    milliseconds);
}

std::array<std::uint64_t, 5> values{1, 2, 3, 4, 5};
constexpr telemetry::Model model{
    telemetry::group("test", telemetry::field("A", values[0]), telemetry::field("B", values[1]),
                     telemetry::field("C", values[2]), telemetry::field("D", values[3]),
                     telemetry::field("E", values[4]))};
constexpr std::array<std::uint32_t, 5> ids{
    telemetry::idOf<model, "test/A">(), telemetry::idOf<model, "test/B">(),
    telemetry::idOf<model, "test/C">(), telemetry::idOf<model, "test/D">(),
    telemetry::idOf<model, "test/E">()};
constexpr resource::FileIndex subscribeFile = 4;

// The device: its loop as the firmware runs it, 17 bytes each millisecond.
class Device {
	using Link = cobs::Endpoint<wire::Pool<4, 1>, serial::FrameFormat>;
	using Served = tcp::DeviceServer<model, {.pushFields = 8}>;

	int master_ = -1;
	std::string name_;
	Link link_;
	Served served_;
	std::optional<Link::Packet> request_;
	QByteArray tx_;
	qsizetype offset_ = 0;
	QElapsedTimer clock_;
	QTimer timer_;
	bool old_;

public:
	// old: a device of SDK 1.0, whose session ends at a list from the start.
	explicit Device(bool old = false) : old_(old)
	{
		int slave = -1;
		char name[128]{};
		termios options{};
		if (openpty(&master_, &slave, name, nullptr, nullptr) != 0 ||
		    tcgetattr(slave, &options) != 0)
			std::exit(2);
		cfmakeraw(&options);
		if (tcsetattr(slave, TCSANOW, &options) != 0 || fcntl(master_, F_SETFL, O_NONBLOCK) != 0)
			std::exit(2);
		name_ = name;
		::close(slave);
		if (!link_.bind(
		        [this](std::span<const std::uint8_t> bytes) noexcept {
			        if (!tx_.isEmpty())
				        return false;
			        tx_ = {reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())};
			        offset_ = 0;
			        return true;
		        },
		        [this]() noexcept {
			        return !tx_.isEmpty();
		        }))
			std::exit(2);
		clock_.start();
		QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
			step();
		});
		timer_.start(1);
	}

	~Device()
	{
		timer_.stop();
		::close(master_);
	}

	QString port() const
	{
		return QString::fromLocal8Bit(name_.c_str());
	}

	std::uint32_t session() const
	{
		return served_.session();
	}

private:
	void step()
	{
		std::array<std::uint8_t, 1024> bytes{};
		for (;;) {
			// With no host on the line this fails, and the device goes on.
			const auto count = ::read(master_, bytes.data(), bytes.size());
			if (count <= 0)
				break;
			link_.consume(std::span{bytes}.first(std::size_t(count)));
		}
		const auto now = std::uint32_t(clock_.elapsed());
		link_.poll(now);
		if (!tx_.isEmpty()) {
			const auto count = ::write(master_, tx_.constData() + offset_,
			                           std::size_t(std::min(qsizetype(17), tx_.size() - offset_)));
			// A real line does not wait for a reader either.
			offset_ += count > 0 ? count : 17;
			if (offset_ >= tx_.size())
				tx_.clear();
			return;
		}
		if (link_.tx_active())
			return;
		if (!request_ && link_.has_packet())
			request_.emplace(link_.pop_packet());
		if (request_) {
			const auto raw = request_->data();
			const std::span frame{reinterpret_cast<const std::byte*>(raw.data()), raw.size()};
			if (old_ && lists(frame))
				served_.accept();
			if (served_.receiveFrame(frame).status != tcp::Status::Blocked)
				request_.reset();
		}
		const auto out = served_.outgoing(now);
		if (out.empty())
			return;
		auto message = link_.make_message(out.size());
		if (!message ||
		    !message.append_bytes({reinterpret_cast<const std::uint8_t*>(out.data()), out.size()}))
			std::exit(2);
		if (link_.send(message) != wire::SendResult::Sent)
			std::exit(2);
		served_.sent();
	}

	static bool lists(std::span<const std::byte> frame)
	{
		std::array<std::byte, resource::protocol::wire::listRequestSize> list{};
		(void)rc::makeList(list, 0);
		return std::ranges::equal(frame, list);
	}
};

// A host: the transport alone, and what it heard.
struct Host {
	qt::SerialTransport transport;
	std::vector<QString> errors;
	QByteArray reply;
	unsigned replies = 0, pushes = 0, foreign = 0;
	std::uint32_t session = 0;

	Host()
	{
		QObject::connect(&transport, &qt::SerialTransport::transportError, &transport,
		                 [this](const QString& text) {
			                 errors.push_back(text);
		                 });
		QObject::connect(&transport, &qt::SerialTransport::packetReceived, &transport,
		                 [this](const QByteArray& bytes) {
			                 reply = bytes;
			                 ++replies;
		                 });
		QObject::connect(&transport, &qt::SerialTransport::pushReceived, &transport,
		                 [this](const QByteArray& bytes) {
			                 const auto parsed = sw::parsePush(view(bytes));
			                 ++(parsed && parsed.push.session == session ? pushes : foreign);
		                 });
	}

	static std::span<const std::byte> view(const QByteArray& bytes)
	{
		return {reinterpret_cast<const std::byte*>(bytes.constData()), std::size_t(bytes.size())};
	}

	bool open(const Device& device, qt::Opening opening)
	{
		session = opening.isDescriptorOnly() ? 0 : opening.session();
		transport.setTarget(device.port(), 115200);
		transport.open(opening);
		(void)await([this] {
			return transport.ready() || transport.filesOnly() || !errors.empty();
		});
		if (!errors.empty())
			std::printf("Next host, %s: %s\n", scene.c_str(), errors.back().toUtf8().constData());
		return transport.ready() && errors.empty();
	}

	bool send(const telemetry::client::Packet& packet)
	{
		return await([this] {
			       return transport.canStage() || !errors.empty();
		       }) &&
		       transport.stage(packet) && transport.sendStaged();
	}

	bool ask(const telemetry::client::Packet& packet)
	{
		const auto before = replies;
		const bool answered = send(packet) && await([&] {
			                      return replies != before || !errors.empty();
		                      }) &&
		                      errors.empty();
		if (!errors.empty())
			std::printf("Next host, %s: %s\n", scene.c_str(), errors.back().toUtf8().constData());
		return answered;
	}

	telemetry::client::Packet file(std::span<const std::byte> bytes)
	{
		telemetry::client::Packet packet{.bytes = bytes, .session = session};
		packet.reply = telemetry::client::ReplyFrame::Resource;
		packet.resourceOperation = std::uint8_t(bytes[0]);
		return packet;
	}

	bool list()
	{
		std::array<std::byte, resource::protocol::wire::listRequestSize> bytes{};
		(void)rc::makeList(bytes, 0);
		if (!ask(file(bytes)))
			return false;
		const auto parsed = rc::parseList(view(reply));
		return parsed && parsed.response.status == resource::Status::Ok;
	}

	bool watch()
	{
		std::array<std::byte,
		           resource::protocol::wire::writeRequestHeaderSize + lists::listBytes(ids.size())>
		    bytes{};
		std::array<std::byte, lists::listBytes(ids.size())> wanted{};
		std::array<lists::Item, ids.size()> items{};
		for (std::size_t i = 0; i < items.size(); ++i)
			items[i] = {ids[i], 0, 8};
		lists::writePiece(
		    wanted,
		    {.mode = lists::Mode::Every, .items = ids.size(), .periodMs = 10, .leaseMs = 60000},
		    items, 0);
		(void)rc::makeWrite(bytes, subscribeFile, 0, wanted, true);
		if (!ask(file(bytes)))
			return false;
		const auto parsed = rc::parseWrite(view(reply), wanted.size());
		return parsed && parsed.response.status == resource::Status::Ok;
	}

	std::array<std::byte, ew::headerBytes> request{};

	telemetry::client::Packet readA(std::uint32_t id)
	{
		ew::Header header;
		header.session = session;
		header.requestId = id;
		header.endpoint = ids[0];
		header.expectedResponseBytes = 8;
		(void)ew::writeHeader(request, header);
		return {.bytes = request, .session = session, .requestId = id};
	}

	bool read(std::uint32_t id)
	{
		if (!ask(readA(id)))
			return false;
		const auto parsed = ew::parse(view(reply));
		return parsed && parsed.header.session == session && parsed.header.requestId == id &&
		       parsed.payload.size() == 8;
	}
};

// A host with its pushes running, then gone without a word.
void leave(const Device& device, std::uint32_t session, bool asking)
{
	Host host;
	check(host.open(device, qt::Opening::encoded(session)), "the first host opens");
	check(host.read(1) && host.watch(), "it reads and subscribes");
	check(await([&] {
		      return host.pushes > 5;
	      }),
	      "its pushes run");
	if (asking)
		check(host.send(host.readA(2)), "a read is on its way");
	host.transport.close();
}

void encoded(bool old)
{
	scene = old ? "a device of 1.0" : "a session after a session";
	Device device(old);
	// Many times: the port opens at another place of a push each time.
	for (std::uint32_t round = 1; round <= 12; ++round) {
		leave(device, 100 + round, round % 2 == 0);
		settle(int(round % 5));
		Host next;
		const bool opened = next.open(device, qt::Opening::encoded(200 + round));
		check(opened, "the next host opens");
		if (!opened)
			continue;
		const auto capability =
		    ew::read_many::parseCapability(Host::view(next.transport.readManyCapability()));
		check(capability && capability.value.session == 200 + round, "with its own session");
		check(next.read(1), "it reads, its ids from 1");
		check(next.watch(), "it subscribes");
		check(await([&] {
			      return next.pushes > 3;
		      }),
		      "and gets its pushes");
		check(next.foreign == 0, "and none of the host's before");
	}
}

void descriptorOnly()
{
	scene = "files alone after a session";
	Device device;
	for (std::uint32_t round = 1; round <= 6; ++round) {
		leave(device, 300 + round, round % 2 == 0);
		settle(int(round % 5));
		Host next;
		const bool opened = next.open(device, qt::Opening::descriptorOnly());
		check(opened, "the next host opens");
		if (!opened)
			continue;
		check(next.list() && next.list(), "it lists the files");
		// The host before never said goodbye, so its lease still runs: after a
		// quiet second its pushes come back, and they are nobody's here.
		if (round == 1) {
			settle(1500);
			check(next.foreign != 0 && next.errors.empty(), "the old pushes do no harm");
			check(next.list(), "it lists them again among the pushes");
		}
	}
}

// old: a device of SDK 1.0, which takes a list from the start for the next host.
void refresh(bool old)
{
	scene = old ? "the files listed again on a device of 1.0" : "the files listed again";
	Device device(old);
	Host host;
	check(host.open(device, qt::Opening::encoded(7)), "a host opens");
	check(host.read(1) && host.watch(), "it reads and subscribes");
	std::uint32_t id = 1;
	for (int round = 0; round < 20 && host.errors.empty(); ++round) {
		const auto before = host.pushes;
		check(await([&] {
			      return host.pushes >= before + 3;
		      }),
		      "its pushes run");
		settle(round % 7);
		check(host.list(), "it lists the files");
		check(device.session() == 7 && host.read(++id), "the session reads on");
	}
	check(host.errors.empty() && host.foreign == 0, "one connection from first to last");
}

// The computer's own port, and what its driver says when the device is pulled out.
// Some drivers on Windows call that an access refused.
void pulledOut()
{
	for (const auto error : {QSerialPort::ResourceError, QSerialPort::PermissionError,
	                         QSerialPort::DeviceNotFoundError, QSerialPort::TimeoutError}) {
		scene = "a driver's error " + std::to_string(int(error));
		Device device;
		const auto port = qt::SerialComputer::own().make();
		std::vector<qt::SerialFault> told;
		QObject::connect(port.get(), &qt::SerialPort::failed, port.get(),
		                 [&](const qt::SerialProblem& problem) {
			                 told.push_back(problem.fault);
		                 });
		check(port->open(device.port(), 115200).fault == qt::SerialFault::None, "the port opens");
		for (int time = 0; time < 2; ++time)
			Q_EMIT static_cast<QSerialPort&>(port->device()).errorOccurred(error);
		const std::vector<qt::SerialFault> gone{qt::SerialFault::Gone};
		check(told == (error == QSerialPort::TimeoutError ? std::vector<qt::SerialFault>{} : gone),
		      "a device that is gone is said, once, and nothing else is");
	}
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	refresh(false);
	refresh(true);
	pulledOut();
	encoded(false);
	encoded(true);
	descriptorOnly();
	std::printf("Next host: %u checks, %u failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
