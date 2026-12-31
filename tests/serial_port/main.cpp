// The thread a serial port has: a driver that is slow, one that never answers and
// one whose thread ends too early, inside a program that goes on, and inside one
// that ends meanwhile. What is asked each time: nobody waits, nothing is told
// after the transport's end, and the words say what is so. Then the lists of files
// that must not start a new connection. That is the part "threads"; the others are
// in files of their own. Without an argument every part runs. No port of the
// computer is opened. MIT.
#include "Checks.hpp"
#include <integration/serial/LineFramer.hpp>
#include <resource/protocol/Packets.hpp>
#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <array>
#include <cstdio>
#include <memory>
#include <vector>

namespace rc = resource::protocol::client;
namespace serial = telemetry::integration::serial;

namespace {
// No driver may hold the caller for longer; an idle computer needs a millisecond.
constexpr qint64 atOnceMs = 250;

// A transport and all it says. What it says after its end is counted apart.
struct Host {
	std::unique_ptr<qt::SerialTransport> transport = std::make_unique<qt::SerialTransport>();
	std::shared_ptr<bool> over = std::make_shared<bool>(false);
	std::shared_ptr<int> late = std::make_shared<int>(0);
	QStringList said;

	explicit Host(const fake::Driver& driver, int openLimit = qt::SerialLink::openLimitMs)
	{
		use(*transport, driver, openLimit);
		// The context is the application, so a signal after the transport's end shows.
		QObject::connect(transport.get(), &qt::SerialTransport::transportError, qApp,
		                 [this, over = over, late = late](const QString& text) {
			                 if (*over)
				                 ++*late;
			                 else
				                 said += text;
		                 });
	}

	void open(const QString& port, qint32 baud = 115200)
	{
		transport->setTarget(port, baud);
		transport->open(qt::Opening::encoded(5));
	}

	bool says(const QString& text, int milliseconds = 5000)
	{
		(void)await(
		    [&] {
			    return !said.isEmpty();
		    },
		    milliseconds);
		const bool right = said == QStringList{text};
		if (!right)
			std::printf("  said: \"%s\"\n", qPrintable(said.join(QStringLiteral("\" \""))));
		said.clear();
		return right;
	}

	void end()
	{
		*over = true;
		transport.reset();
	}
};

const QString silent =
    QStringLiteral("No answer on %1. Is the device running, and at 115,200 baud?");
const QString slow =
    QStringLiteral("%1 is not opening: its driver does not answer. Unplug the device and plug "
                   "it in again; a Bluetooth one must be on and near.");
const QString taken =
    QStringLiteral("%1 is in use by another program. Close it there, then connect again.");
const QString gone =
    QStringLiteral("%1 is gone. Was the cable pulled out, or the device switched off?");
const QString ended = QStringLiteral("%1 stopped working: nothing reads it any more");

void slowDriver()
{
	const auto name = QStringLiteral("SLOW");
	Host host({.openMs = 1500});
	// A time for exchanges is none for the port.
	host.transport->setTimeout(300);
	QElapsedTimer clock;
	clock.start();
	host.open(name);
	const auto asked = clock.elapsed();
	check(asked < atOnceMs, QStringLiteral("open() returns at once (%1 ms)").arg(asked));
	check(!host.transport->ready() && !host.transport->locallyQuiescent(),
	      QStringLiteral("and it is opening"));
	qint64 longest = 0;
	QElapsedTimer turn;
	turn.start();
	(void)await([&] {
		longest = std::max(longest, turn.restart());
		return !host.said.isEmpty();
	});
	check(host.says(silent.arg(name)) && clock.elapsed() >= 1500,
	      QStringLiteral("a port that takes 1.5 s opens, whatever setTimeout() says"));
	check(longest < atOnceMs,
	      QStringLiteral("the program went on meanwhile (longest pause %1 ms)").arg(longest));
	check(host.transport->locallyQuiescent(), QStringLiteral("a connection given up is closed"));
}

// Opened again while a request of the first opening waits for its answer. The next port
// takes longer to open than that answer had, and is judged by itself alone.
void openedAgain()
{
	auto& written = fake::Ports::all().written;
	for (const bool talks : {false, true}) {
		Host host({.talks = talks});
		host.transport->setTimeout(300);
		const auto before = written.load();
		host.open(QStringLiteral("FIRST"));
		// The link's own delimiter, then the request; its answer is waited for from the
		// moment this thread hears that it went.
		(void)await([&] {
			return written > before + 1;
		});
		settle(50);
		use(*host.transport, {.openMs = 900});
		const auto next = QStringLiteral("LATER");
		QElapsedTimer clock;
		clock.start();
		host.open(next);
		const bool right = host.says(silent.arg(next));
		const auto took = clock.elapsed();
		check(right && took >= 900,
		      QStringLiteral("opened again after a %1 one, a slow port has its own time (%2 ms)")
		          .arg(talks ? QStringLiteral("talking") : QStringLiteral("silent"))
		          .arg(took));
	}
	// The first has failed, and says so with the next turn of the loop: too late.
	Host host({});
	host.transport->setTimeout(200);
	host.open(QString());
	const auto next = QStringLiteral("NAMED");
	host.open(next);
	check(host.says(silent.arg(next)),
	      QStringLiteral("a failure not said yet is not said of the next opening"));
}

void hungDriver()
{
	auto& ports = fake::Ports::all();
	const auto name = QStringLiteral("HUNG"), other = QStringLiteral("OTHER");
	auto host = std::make_unique<Host>(fake::Driver{.stuck = true}, 300);
	QElapsedTimer clock;
	clock.start();
	host->open(name);
	bool right = host->says(slow.arg(name));
	auto took = clock.elapsed();
	check(right && took >= 280 && took < 2000,
	      QStringLiteral("a driver that does not answer is given up (%1 ms)").arg(took));
	check(host->transport->locallyQuiescent(), QStringLiteral("and the transport is free"));
	use(*host->transport, {});
	host->transport->setTimeout(200);
	host->open(other);
	check(host->says(silent.arg(other)),
	      QStringLiteral("another port opens on the same transport"));
	// Opening again, and gone with the driver still in it.
	use(*host->transport, {.stuck = true}, 300);
	const auto before = ports.made.load();
	host->open(QStringLiteral("HUNG2"));
	(void)await([&] {
		return ports.made > before;
	});
	clock.restart();
	host->end();
	took = clock.restart();
	check(took < atOnceMs,
	      QStringLiteral("a transport goes while its driver hangs (%1 ms)").arg(took));
	right = !qt::SerialLink::waitUntilClosed(100);
	took = clock.elapsed();
	check(right && took < 100 + atOnceMs,
	      QStringLiteral("waiting for such a port ends in its time (%1 ms)").arg(took));
	ports.letGo();
	check(qt::SerialLink::waitUntilClosed(5000) && ports.alive == 0,
	      QStringLiteral("the driver lets go: every port is closed"));
	(void)await(
	    [] {
		    return false;
	    },
	    50);
	check(*host->late == 0, QStringLiteral("and nobody is told"));
}

// Its thread ends while the link still counts on it.
void endedThread()
{
	for (const int after : {0, 1, 40}) {
		const auto name = QStringLiteral("ENDS%1").arg(after);
		Host host({.talks = true, .endsThreadAfterMs = after});
		host.open(name);
		check(host.says(ended.arg(name)),
		      QStringLiteral("a thread that ends after %1 ms is said, once").arg(after));
		check(qt::SerialLink::waitUntilClosed(2000), QStringLiteral("its port is let go"));
		use(*host.transport, {});
		host.transport->setTimeout(200);
		host.open(name);
		check(host.says(silent.arg(name)), QStringLiteral("and it opens again"));
	}
	// Used without a turn of the loop, so the end is not heard of yet.
	Host host({.endsThreadAfterMs = 0});
	host.open(QStringLiteral("UNHEARD"));
	QThread::msleep(100);
	host.transport->close();
	host.open(QStringLiteral("UNHEARD"));
	QThread::msleep(100);
	host.end();
	check(*host.late == 0 && host.said.isEmpty(),
	      QStringLiteral("one that ended unheard is closed all the same"));
}

void lostPort()
{
	const auto name = QStringLiteral("GONE");
	Host host({.talks = true, .gone = 3});
	host.open(name);
	check(host.says(gone.arg(name)),
	      QStringLiteral("a device pulled out is said once, however often the driver does"));
	host.open(QString());
	check(host.says(QStringLiteral("No serial port is named.")), QStringLiteral("no port at all"));
	// Opened, talked and lost while the program is busy; what it hears then is of the
	// port that it has closed since.
	host.open(name);
	QThread::msleep(100);
	const auto next = QStringLiteral("NEXT");
	use(*host.transport, {});
	host.transport->setTimeout(200);
	host.open(next);
	check(host.says(silent.arg(next)),
	      QStringLiteral("late news of a port are not taken for the next one's"));
}

void onePortTwice()
{
	const auto name = QStringLiteral("SAME");
	Host first({.closeMs = 300}), second({});
	first.transport->setTimeout(200);
	second.transport->setTimeout(200);
	first.open(name);
	check(await([] {
		      return fake::Ports::all().open.contains(QStringLiteral("SAME"));
	      }),
	      QStringLiteral("a port opens"));
	QElapsedTimer clock;
	clock.start();
	second.open(name);
	const bool refused = second.says(taken.arg(name));
	const auto took = clock.elapsed();
	check(refused && took < 2000,
	      QStringLiteral("a port in use is refused at once (%1 ms)").arg(took));
	clock.restart();
	first.transport->close();
	const auto closed = clock.restart();
	check(closed < atOnceMs && closed < 300,
	      QStringLiteral("a driver that takes 0.3 s to close is not waited for so long (%1 ms)")
	          .arg(closed));
	second.open(name);
	check(clock.elapsed() < atOnceMs,
	      QStringLiteral("the port asked for while it closes: nobody waits"));
	check(second.says(silent.arg(name)), QStringLiteral("and it opens once it is let go"));
}

// Bytes go to the port in the owner's next turn: what is closed before never leaves.
void oneTurn()
{
	auto& written = fake::Ports::all().written;
	qt::SerialLink link;
	link.setPorts([] {
		return std::make_unique<fake::Port>(fake::Driver{});
	});
	link.setTarget(QStringLiteral("TURN"), 115200);
	for (const bool closed : {false, true}) {
		bool opened = false;
		const auto before = written.load();
		const auto told = QObject::connect(&link, &qt::Link::opened, qApp, [&] {
			opened = true;
		});
		link.open();
		(void)await([&] {
			return opened;
		});
		const bool delimiter = written == before + 1;
		const bool taken = link.device().write("request", 7) == 7;
		QThread::msleep(50);
		const bool waits = written == before + 1 && link.device().bytesToWrite() == 7;
		if (closed)
			link.close();
		(void)await(
		    [&] {
			    return link.device().bytesToWrite() == 0 && !closed;
		    },
		    100);
		QObject::disconnect(told);
		check(opened && delimiter && taken && waits && written == before + (closed ? 1 : 8),
		      closed
		          ? QStringLiteral("a request closed in the same turn never leaves")
		          : QStringLiteral("a request leaves with the next turn, a delimiter before it"));
	}
}

// The transport goes at every moment of an opening, and of a port that talks.
void goneAtAnyMoment()
{
	int late = 0;
	qint64 longest = 0;
	const auto before = fake::Ports::all().opened.load();
	for (int round = 0; round < 400; ++round) {
		Host host({.openMs = round % 3,
		           .talks = true,
		           .endsThreadAfterMs = round % 5 == 0 ? round % 7 : -1});
		host.open(QStringLiteral("ANY%1").arg(round % 4));
		QElapsedTimer clock;
		clock.start();
		(void)await(
		    [&] {
			    return clock.nsecsElapsed() > qint64(round % 40) * 150'000;
		    },
		    20);
		if (round % 2 == 0)
			host.transport->close();
		clock.restart();
		host.end();
		longest = std::max(longest, clock.elapsed());
		QCoreApplication::processEvents();
		late += *host.late;
	}
	check(qt::SerialLink::waitUntilClosed(5000),
	      QStringLiteral("400 transports gone at any moment let their ports go"));
	(void)await(
	    [] {
		    return false;
	    },
	    50);
	check(late == 0, QStringLiteral("no signal after a transport's end"));
	check(longest < atOnceMs, QStringLiteral("none was waited for (at most %1 ms)").arg(longest));
	check(fake::Ports::all().opened - before > 100,
	      QStringLiteral("and most were open (%1)").arg(fake::Ports::all().opened - before));
}

using Bytes = std::vector<std::byte>;

Bytes encode(telemetry::integration::link::Framer& framer, const Bytes& packet)
{
	Bytes out(framer.maxEncodedBytes(packet.size()));
	out.resize(framer.encode(packet, out));
	return out;
}

Bytes decode(telemetry::integration::link::Framer& framer, const Bytes& bytes)
{
	telemetry::integration::link::Input rest(bytes);
	while (!rest.empty()) {
		const auto fed = framer.feed(rest);
		rest = rest.subspan(fed.consumed);
		if (fed.status != telemetry::integration::link::Status::Ready)
			continue;
		const auto frame = framer.frame();
		const Bytes copy(frame.begin(), frame.end());
		framer.release();
		return copy;
	}
	return {};
}

Bytes list(std::uint64_t cursor)
{
	Bytes request(resource::protocol::wire::listRequestSize);
	(void)rc::makeList(request, cursor);
	return request;
}

std::string path(int number)
{
	return "/files/number-" + std::to_string(100 + number) + ".bin";
}

// The page of so many files that a device answers with, as many as fit in a frame.
Bytes page(int from, int files)
{
	Bytes reply(resource::protocol::wire::chunkReplyHeaderSize);
	int next = from;
	for (; next < files; ++next) {
		const auto name = path(next);
		if (reply.size() + 2 + name.size() > serial::maxBodyBytes)
			break;
		reply.push_back(std::byte(name.size()));
		reply.push_back(std::byte(0));
		for (const auto letter : name)
			reply.push_back(std::byte(letter));
	}
	const auto count = reply.size() - resource::protocol::wire::chunkReplyHeaderSize;
	reply[1] = std::byte(next & 0xff);
	reply[2] = std::byte(next >> 8);
	reply[9] = std::byte(next == files);
	reply[10] = std::byte(count & 0xff);
	reply[11] = std::byte(count >> 8);
	return reply;
}

// The files are listed twice on one connection, page by page.
void listsAgain(int files)
{
	serial::CobsFramer device;
	serial::LineFramer line;
	bool whole = true, fits = true;
	unsigned starts = 0, pages = 0;
	for (int time = 0; time < 2; ++time) {
		std::uint64_t cursor = 0;
		int seen = 0;
		for (bool more = true; more && ++pages < 100;) {
			const auto asked = decode(device, encode(line, list(cursor)));
			starts += asked == list(0);
			const auto from = asked.size() > 2 ? std::to_integer<int>(asked[1]) +
			                                         256 * std::to_integer<int>(asked[2])
			                                   : 0;
			const auto answer = decode(line, encode(device, page(from, files)));
			const auto parsed = rc::parseList(answer);
			fits = fits && answer.size() <= line.maxFrameBytes();
			if (!parsed) {
				whole = false;
				break;
			}
			for (const auto name : parsed.response.paths)
				whole = whole && name == path(seen++);
			cursor = parsed.response.next;
			more = !parsed.response.eof;
			whole = whole && cursor == std::uint64_t(seen);
		}
		whole = whole && seen == files;
	}
	check(whole, QStringLiteral("%1 files listed twice are the same, each once (%2 pages)")
	                 .arg(files)
	                 .arg(pages));
	check(starts == 1, QStringLiteral("  the device hears one list from the start"));
	check(fits, QStringLiteral("  no page is longer than a frame"));
}
} // namespace

Tally tally;

bool Tally::Outcome::says(const QString& what) const
{
	++(right_ ? tally_.passed : tally_.failed);
	std::printf("%s %s\n", right_ ? "ok  " : "FAIL", what.toUtf8().constData());
	std::fflush(stdout);
	return right_;
}

void check(bool right, const QString& what)
{
	(void)tally(right).says(what);
}

bool await(const std::function<bool()>& done, int milliseconds)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds)
		QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 5);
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

QString ownNamed(const char* onWindows, const char* elsewhere)
{
	return QString::fromLatin1(qt::onWindows ? onWindows : elsewhere);
}

int main(int argc, char** argv)
{
	// Before there is an application: these processes are about the end of one.
	if (argc == 3 && std::string_view(argv[1]) == "--ends")
		return endingProgram(argc, argv);
	if (argc == 3 && std::string_view(argv[1]) == "--unload")
		return unloadingProgram(argc, argv);
	if (argc == 3 && std::string_view(argv[1]) == "--with-library")
		return programWithLibrary(argc, argv);
	if (argc == 3 && std::string_view(argv[1]) == "--end-while-looking")
		return endWhileLooking(argc, argv, argv[2]);
	QCoreApplication app(argc, argv);
	const auto part = [&](const char* name, const std::function<void()>& run) {
		const auto wanted = app.arguments().mid(1);
		if (!wanted.isEmpty() && !wanted.contains(QString::fromLatin1(name)))
			return;
		std::printf("--- %s\n", name);
		run();
	};
	part("threads", [] {
		slowDriver();
		openedAgain();
		endedThread();
		lostPort();
		onePortTwice();
		oneTurn();
		goneAtAnyMoment();
		for (const int files : {1, 2, 60, 77, 78, 79, 200})
			listsAgain(files);
		programsThatEnd(QCoreApplication::applicationFilePath());
		programsThatUnload(QCoreApplication::applicationFilePath());
		programsWithLibrary(QCoreApplication::applicationFilePath());
		hungDriver();
	});
	part("names", [] {
		checkNames(tally);
	});
	part("looking", [] {
		checkLooking(tally);
	});
	part("link", [] {
		checkFramer(tally);
		checkLink(tally);
	});
#ifdef Q_OS_LINUX
	part("pty", [] {
		checkPseudoTerminal(tally);
	});
#endif
	std::printf("Serial port: %u checks, %u failures\n", tally.passed + tally.failed, tally.failed);
	return tally.failed == 0 && tally.passed > 1 ? 0 : 1;
}
