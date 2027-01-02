// The serial transport under a real session: what it says when a port or a
// device does not work, that the window's thread never waits for a port, and a
// line that breaks and comes back. MIT.
#include "Checks.hpp"
#include "MeasuringDevice.hpp"
#include "bench/SerialBench.hpp"
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/SerialLink.hpp>
#include <integration/qt/SerialWords.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/type/WireTypes.hpp>
#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEvent>
#include <QtCore/QTimer>
#include <algorithm>
#include <array>
#include <memory>
#include <tuple>

namespace {
using namespace serial_bench;
using Session = qt::ConnectionSession;

// The longest this thread went without turning its event loop.
class Pulse {
public:
	Pulse()
	{
		QObject::connect(&timer_, &QTimer::timeout, [this] {
			beat();
		});
		timer_.start(5);
		since_.start();
	}

	qint64 longestGapMs()
	{
		beat();
		return longest_;
	}

private:
	void beat()
	{
		longest_ = std::max(longest_, since_.restart());
	}

	QTimer timer_;
	QElapsedTimer since_;
	qint64 longest_ = 0;
};

struct Reply {
	bool sent = false, came = false;
	telemetry::client::Status status{};
	QStringList files;
};

struct Attempt {
	bool ended = false;
	qint64 ms = 0;
	QString error;
};
} // namespace

void checkLink(Tally& check)
{
	const auto name = ownNamed("COM6", "/dev/ttyACM0"), other = ownNamed("COM7", "/dev/ttyACM1");
	const qt::SerialPorts::Port board{
	    name, QStringLiteral("STMicroelectronics STLink Virtual COM Port"), true};
	SerialBench bench(&measuringDevice);
	Session session;
	// Why it did not even start, or nothing.
	const auto open = [&](const QString& port) {
		auto transport = std::make_unique<qt::SerialTransport>();
		transport->setTarget(port, 115200);
		return session.connectTransport(std::move(transport)) ? QString() : session.lastError();
	};
	const auto attempt = [&](const QString& port, int limitMs = 30000) {
		QElapsedTimer clock;
		clock.start();
		Attempt result;
		result.error = open(port);
		result.ended = result.error.isEmpty() && await(
		                                             [&] {
			                                             return !session.connecting();
		                                             },
		                                             limitMs);
		result.ms = clock.elapsed();
		if (result.error.isEmpty())
			result.error = session.lastError();
		std::printf("  %5lld ms  %s\n", static_cast<long long>(result.ms),
		            session.ready() ? "connected" : qPrintable(result.error));
		return result;
	};
	// With a request on its way, the session would owe that device a recovery.
	const auto leave = [&] {
		settle(50);
		(void)await(
		    [&] {
			    return !session.busy();
		    },
		    10000);
		session.disconnect();
	};
	const auto says = [&](const Attempt& result, const QString& start) {
		return check(result.ended && !session.ready() && result.error.startsWith(start))
		    .says(QStringLiteral("says \"%1\", said \"%2\"").arg(start, result.error));
	};

	// Ports that do not open.
	says(attempt(name), QStringLiteral("There is no port %1").arg(name));
	bench.plug(board, {.taken = true});
	says(attempt(name), QStringLiteral("%1 is in use by another program").arg(name));
	bench.plug(board, {.forbidden = true});
	says(attempt(name), QStringLiteral("You may not open %1").arg(name));
	// Ports that open, with nothing useful behind them.
	bench.plug(board, {.farEnd = FarEnd::Silent});
	auto result = attempt(name);
	says(result, QStringLiteral("No answer on %1").arg(name));
	check(result.ms < 7000)
	    .says(QStringLiteral("a silent device is given up in %1 ms").arg(result.ms));
	bench.plug(board, {.farEnd = FarEnd::Talker});
	says(attempt(name), QStringLiteral("Not a Telemetry device on %1").arg(name));
	// Damaged from the first reply on, it could be anything; after replies that
	// were right it is a Telemetry device, whatever comes then.
	for (const auto fault : {Fault::Damaged, Fault::Wrong}) {
		bench.plug(board, {.peer = {.goodReplies = 0, .fault = fault}});
		says(attempt(name), QStringLiteral("Not a Telemetry device on %1").arg(name));
	}
	for (const auto& [fault, how, words] :
	     {std::tuple{Fault::Missing, "missing", "The device on %1 stopped answering"},
	      std::tuple{Fault::Damaged, "damaged", "The device on %1 stopped answering"},
	      std::tuple{Fault::Wrong, "whole, and no reply",
	                 "The device on %1 gave an answer that cannot be read"}}) {
		bench.plug(board, {.peer = {.goodReplies = 3, .fault = fault}});
		says(attempt(name), QString::fromLatin1(words).arg(name));
		check(bench.requests(name) == 4)
		    .says(QStringLiteral("  after three replies, the fourth %1")
		              .arg(QString::fromLatin1(how)));
	}
	bench.plug(board, {.baud = 9600});
	says(attempt(name), QStringLiteral("No answer on %1").arg(name));
	session.disconnect();

	// The largest descriptor there can be, at ten bits a byte, has time to come.
	for (const int baud : {1200, 9600, 115200, 4000000}) {
		const auto lineMs = qint64(telemetry::Limits::maxDescriptorBytes) * 10000 / baud;
		const auto allowed = qt::SerialSeam::discoveryMs(baud);
		check(allowed > lineMs)
		    .says(QStringLiteral("at %1 baud the largest descriptor takes %2 s and has %3 s")
		              .arg(baud)
		              .arg(lineMs / 1000)
		              .arg(allowed / 1000));
	}

	// A device, and the same port again at once: the connection before it lets go first.
	bench.plug(board);
	check(attempt(name).ended && session.ready()).says(QStringLiteral("connects at 115,200 baud"));
	check(session.deviceName() == QStringLiteral("Serial device") || await([&] {
		      return !session.deviceName().isEmpty();
	      }))
	    .says(QStringLiteral("the device's identity is read"));
	check(attempt(name).ended && session.ready())
	    .says(QStringLiteral("connects again without a pause"));

	// A driver that takes two seconds, then one that does not come back in time.
	session.disconnect();
	bench.plug(board, {.openMs = 2000});
	{
		Pulse pulse;
		const auto slow = attempt(name);
		const auto gap = pulse.longestGapMs();
		check(session.ready() && slow.ms >= 2000)
		    .says(QStringLiteral("a port that takes 2 s to open connects"));
		check(gap < 500).says(
		    QStringLiteral(
		        "the window's thread kept turning while the port opened (longest gap %1 ms)")
		        .arg(gap));
	}
	session.disconnect();
	{
		// Cancelled while it opens, and tried again at once.
		Pulse pulse;
		check(open(name).isEmpty() && session.connecting())
		    .says(QStringLiteral("a slow open starts"));
		settle(300);
		session.disconnect();
		check(!session.connecting() && session.lastError().isEmpty())
		    .says(QStringLiteral("Cancel ends it at once"));
		const auto again = attempt(name);
		check(session.ready())
		    .says(QStringLiteral("the second try waits for the first to let the port go: %1")
		              .arg(again.error));
		const auto gap = pulse.longestGapMs();
		check(gap < 500).says(
		    QStringLiteral(
		        "neither Cancel nor the second try held the window's thread (longest gap %1 ms)")
		        .arg(gap));
	}
	leave();
	bench.plug(board, {.openMs = 11000});
	bench.plug({other, QStringLiteral("Second board"), true});
	says(attempt(name), QStringLiteral("%1 is not opening").arg(name));
	check(attempt(other).ended && session.ready())
	    .says(QStringLiteral("another port opens while that one hangs"));
	leave();
	check(qt::SerialLink::waitUntilClosed(12000))
	    .says(QStringLiteral("every port is let go in the end"));
	check(bench.openCount() == 0).says(QStringLiteral("no port is left open"));

	// Connected, and then a frame that is no message.
	bench.plug(board);
	check(attempt(name).ended && session.ready())
	    .says(QStringLiteral("connects before the stray frame"));
	settle(300);
	bench.sendStray(name);
	check(await(
	          [&] {
		          return !session.ready();
	          },
	          3000) &&
	      session.lastError().startsWith(
	          QStringLiteral("The device on %1 gave an answer that cannot be read").arg(name)))
	    .says(
	        QStringLiteral("a frame that is no message is said: \"%1\"").arg(session.lastError()));
	session.disconnect();

	// Pulled out while connected, and put back.
	bench.plug(board, {.peer = {.pushes = true}});
	check(attempt(name).ended && session.ready())
	    .says(QStringLiteral("connects before the cable is pulled"));
	bench.unplug(name);
	check(await(
	          [&] {
		          return !session.ready();
	          },
	          3000) &&
	      session.lastError().startsWith(QStringLiteral("%1 is gone").arg(name)))
	    .says(QStringLiteral("a pulled cable is said: \"%1\"").arg(session.lastError()));
	bench.plug(board, {.peer = {.pushes = true}});
	check(attempt(name).ended && session.ready())
	    .says(QStringLiteral("connects when the cable is back"));

	// Dropped while the device pushes values: it goes on for a while, and what
	// it still sends is not taken for the new connection's first answer.
	for (int again = 0; again < 5; ++again) {
		unsigned values = 0;
		QString problem;
		(void)await(
		    [&] {
			    return session.pushSupported();
		    },
		    5000); // its capability is read after connecting
		check(session.watch(
		          {QStringLiteral("measure/Voltage"), QStringLiteral("measure/Counter")},
		          Session::WatchOptions::every(20),
		          [&](const auto&, qint64) {
			          ++values;
		          },
		          &problem) &&
		      await(
		          [&] {
			          return values >= 3;
		          },
		          5000))
		    .says(QStringLiteral("the device pushes values %1%2")
		              .arg(problem, session.watchProblem()));
		leave();
		check(attempt(name).ended && session.ready())
		    .says(QStringLiteral("connects again while it still pushes"));
	}

	// The device takes a list of files from the start for a new connection, and
	// the Files panel asks for just that on every refresh.
	const std::array<std::byte, 9> list{std::byte(1)}; // LIST from the start
	const auto ask = [&](int limitMs) {
		const auto reply = std::make_shared<Reply>();
		const auto asked = session.submitResource(
		    list, 2048,
		    [reply](const telemetry::client::ResultView& result) noexcept {
			    reply->status = result.status;
			    if (const auto files = resource::protocol::client::parseList(result.payload))
				    for (const auto path : files.response.paths)
					    reply->files += QString::fromUtf8(path.data(), qsizetype(path.size()));
			    reply->came = true;
		    },
		    limitMs);
		reply->sent = asked.status == telemetry::client::Status::Ok;
		if (reply->sent)
			(void)await(
			    [&] {
				    return reply->came;
			    },
			    limitMs + 3000);
		return *reply;
	};
	const auto files = ask(5000);
	std::printf("  files: %s\n", qPrintable(files.files.join(QStringLiteral(", "))));
	check(files.status == telemetry::client::Status::Ok && files.files.size() == 11 &&
	      files.files == session.discoveredPaths())
	    .says(QStringLiteral("the files are listed again, the same %1 (%2)")
	              .arg(session.discoveredPaths().size())
	              .arg(files.files.size()));
	unsigned after = 0;
	QString refused;
	check(session.watch(
	          {QStringLiteral("measure/Voltage")}, Session::WatchOptions::every(20),
	          [&](const auto&, qint64) {
		          ++after;
	          },
	          &refused) &&
	      await(
	          [&] {
		          return after >= 3;
	          },
	          5000) &&
	      session.ready())
	    .says(QStringLiteral("and the connection goes on: values are pushed after it %1%2")
	              .arg(refused, session.watchProblem()));
	leave();
	check(attempt(name).ended && session.ready())
	    .says(QStringLiteral("connects before the device falls silent"));

	// An answer shortly before its request's limit is one: nothing is given up early.
	(void)await(
	    [&] {
		    return session.pushSupported() && !session.busy();
	    },
	    5000);
	for (const auto& [limitMs, afterMs] : {std::pair(400, 270), std::pair(1000, 870)}) {
		bench.setReplyAfter(name, afterMs);
		const auto late = ask(limitMs);
		check(late.status == telemetry::client::Status::Ok && session.ready())
		    .says(QStringLiteral("an answer after %1 ms of %2 is taken (%3) %4")
		              .arg(afterMs)
		              .arg(limitMs)
		              .arg(int(late.status))
		              .arg(session.lastError()));
		if (session.ready())
			continue;
		bench.setReplyAfter(name, 0);
		(void)attempt(name);
	}
	// The late answers were asked after, and that device is as long about the answers to
	// this. Two more requests: the first waits behind them and may be asked after itself,
	// the second is answered at once, and then nothing is left that could still come.
	bench.setReplyAfter(name, 0);
	check(ask(5000).status == telemetry::client::Status::Ok &&
	      ask(5000).status == telemetry::client::Status::Ok)
	    .says(QStringLiteral("and answers at once again"));
	// A device that falls silent, as one stopped in a debugger does: the request
	// that meets it ends at its limit, the connection with it, and the reason says
	// of which port.
	bench.setReplyAfter(name, 60000);
	QElapsedTimer silence;
	silence.start();
	const auto silent = ask(1000);
	check(silent.sent && silent.came && silent.status == telemetry::client::Status::Timeout &&
	      silence.elapsed() >= 990 &&
	      await(
	          [&] {
		          return !session.ready();
	          },
	          3000) &&
	      session.lastError() ==
	          QStringLiteral("The device on %1 stopped answering. Connect again when it runs.")
	              .arg(name))
	    .says(QStringLiteral("a device that falls silent is said, the read timed out (%1): \"%2\"")
	              .arg(int(silent.status))
	              .arg(session.lastError()));
	check(session.recoveryRequired())
	    .says(QStringLiteral("the request that was not answered waits to be settled"));
	bench.unplug(name);
	bench.plug(board, {.peer = {.pushes = true}});
	check(attempt(name).ended && session.ready() && ask(5000).files.size() == 11)
	    .says(QStringLiteral("connects again when the device runs"));
	// It still pushes and answers nothing: it runs, so it is not said to have stopped.
	unsigned still = 0;
	(void)await(
	    [&] {
		    return session.pushSupported() && !session.busy();
	    },
	    5000);
	bench.setReplyAfter(name, 0);
	(void)session.watch({QStringLiteral("measure/Voltage")}, Session::WatchOptions::every(20),
	                    [&](const auto&, qint64) {
		                    ++still;
	                    });
	(void)await([&] {
		return still >= 3;
	});
	bench.setReplyAfter(name, 60000);
	const auto before = still;
	check(ask(1000).status == telemetry::client::Status::Timeout && still > before && await([&] {
		      return !session.ready();
	      }) &&
	      session.lastError() ==
	          QStringLiteral("The device on %1 stopped answering: exchange timed out").arg(name))
	    .says(QStringLiteral("one that pushes and does not answer is said: \"%1\"")
	              .arg(session.lastError()));
	session.disconnect();

	// A device whose description cannot be read is used for its files alone, and
	// falls silent in the same words.
	bench.unplug(name);
	bench.plug(board, {.peer = {.device = &filesOnlyDevice}});
	(void)attempt(name);
	(void)await(
	    [&] {
		    return session.filesOnly() && !session.deviceName().isEmpty() && !session.busy();
	    },
	    5000);
	bench.setReplyAfter(name, 60000);
	const auto filesAlone = session.filesOnly();
	const auto nothing = ask(1000);
	check(filesAlone && nothing.status == telemetry::client::Status::Timeout && await([&] {
		      return !session.filesOnly();
	      }) &&
	      session.lastError() ==
	          QStringLiteral("The device on %1 stopped answering. Connect again when it runs.")
	              .arg(name))
	    .says(QStringLiteral("one with files alone falls silent (%1): \"%2\"")
	              .arg(int(nothing.status))
	              .arg(session.lastError()));
	session.disconnect();

	// A request that the program gives up ends the connection too, but there the
	// device has not stopped answering.
	bench.unplug(name);
	bench.plug(board, {.peer = {.pushes = true}});
	(void)attempt(name);
	(void)await(
	    [&] {
		    return session.pushSupported() && !session.busy();
	    },
	    5000);
	bench.setReplyAfter(name, 60000);
	const auto given = session.submitResource(
	    list, 2048,
	    [](const telemetry::client::ResultView&) noexcept {
	    },
	    5000);
	settle(200);
	check(session.workbench() && session.workbench()->cancel(given.handle) &&
	      await(
	          [&] {
		          return !session.ready();
	          },
	          3000) &&
	      session.lastError() ==
	          QStringLiteral("Session is no longer current; reconnect explicitly"))
	    .says(QStringLiteral("a request given up is not put down to the device: \"%1\"")
	              .arg(session.lastError()));
	session.disconnect();

	// The cable comes off with a request on its way, and then another board is on the same
	// port. Tried again by itself the connection waits for the first one; a person who
	// connects goes on with the second.
	session.giveUpRecovery(); // the request given up above
	for (const bool person : {false, true}) {
		bench.unplug(name);
		bench.plug(board, {.board = QStringLiteral("USB 1")});
		(void)attempt(name);
		(void)await(
		    [&] {
			    return session.ready() && !session.deviceName().isEmpty() && !session.busy();
		    },
		    5000);
		bench.setReplyAfter(name, 60000);
		int ended = 0;
		const auto asked = session.submitResource(
		    list, 2048,
		    [&ended](const telemetry::client::ResultView&) noexcept {
			    ++ended;
		    },
		    5000);
		settle(50);
		bench.unplug(name);
		(void)await([&] {
			return !session.ready();
		});
		const bool owes =
		    asked.status == telemetry::client::Status::Ok && session.recoveryRequired();
		bench.plug(board, {.board = QStringLiteral("USB 2")});
		if (person)
			session.giveUpRecovery();
		(void)attempt(name);
		check(owes && ended == 1 && session.ready() == person &&
		      session.recoveryRequired() != person &&
		      (person || session.lastError().contains(QStringLiteral("giveUpRecovery()"))))
		    .says(QStringLiteral("another board on the same port %1: \"%2\"")
		              .arg(person ? QStringLiteral("once the first is given up")
		                          : QStringLiteral("while the first is waited for"),
		                   session.lastError()));
		session.disconnect();
		session.giveUpRecovery();
	}

	// Whoever opens the port next, in the statement after, has it: a program of its
	// own on it, a boot loader. The driver is not at work any more.
	bench.unplug(name);
	bench.plug(board);
	std::array<int, 3> held{};
	for (int again = 0; again < 10; ++again) {
		(void)open(name);
		(void)await([&] {
			return !session.connecting();
		});
		session.disconnect();
		held[0] += bench.openCount();
		(void)qt::SerialLink::waitUntilClosed(1000);
		for (const bool closed : {true, false}) {
			auto alone = std::make_unique<qt::SerialTransport>();
			alone->setTarget(name, 115200);
			alone->open(qt::Opening::encoded(9));
			(void)await([&] {
				return alone->ready();
			});
			if (closed)
				alone->close();
			else
				alone.reset();
			held[closed ? 1 : 2] += bench.openCount();
			(void)qt::SerialLink::waitUntilClosed(1000);
		}
	}
	check(held == std::array{0, 0, 0})
	    .says(QStringLiteral("the port is free after disconnect(), close() and the transport's end "
	                         "(still held %1, %2, %3 times of 10)")
	              .arg(held[0])
	              .arg(held[1])
	              .arg(held[2]));

	// Opened again on another port while a device that has listed its files owes an
	// answer: neither that answer's time nor what is known of the device goes along.
	{
		bench.unplug(name);
		bench.unplug(other);
		bench.plug(board, {.peer = {.goodReplies = 3, .fault = Fault::Missing}});
		bench.plug({other, QStringLiteral("Second board"), true},
		           {.farEnd = FarEnd::Silent, .openMs = 900});
		qt::SerialTransport again;
		QStringList errors;
		QObject::connect(&again, &qt::SerialTransport::transportError, &again,
		                 [&](const QString& text) {
			                 errors += text;
		                 });
		again.setTimeout(400);
		again.setTarget(name, 115200);
		again.open(qt::Opening::encoded(9));
		const bool waits = await([&] {
			return bench.requests(name) == 4;
		});
		settle(50);
		again.setTarget(other, 115200);
		QElapsedTimer clock;
		clock.start();
		again.open(qt::Opening::encoded(9));
		(void)await([&] {
			return !errors.isEmpty();
		});
		const auto took = clock.elapsed();
		check(waits && errors == QStringList{qt::SerialWords::noAnswer(other, 115200)} &&
		      took >= 900)
		    .says(QStringLiteral("opened again on another port after %1 ms: \"%2\"")
		              .arg(took)
		              .arg(errors.join(QLatin1Char('|'))));
	}
	bench.unplug(name);
	bench.plug(board);

	// Used for its files alone, and then it sends something that nobody asked for.
	qt::SerialTransport filesOnly;
	QStringList said;
	QObject::connect(&filesOnly, &qt::SerialTransport::transportError, &filesOnly,
	                 [&](const QString& text) {
		                 said += text;
	                 });
	filesOnly.setTarget(name, 115200);
	filesOnly.open(qt::Opening::encoded(9));
	const bool alone = await([&] {
		                   return filesOnly.ready();
	                   }) &&
	                   filesOnly.restrictToFiles();
	bench.sendStray(name);
	(void)await([&] {
		return !said.isEmpty();
	});
	check(alone && said == QStringList{qt::SerialWords::wrongAnswer(name)})
	    .says(QStringLiteral("files alone, and a stray frame: \"%1\"")
	              .arg(said.join(QLatin1Char('|'))));
}
