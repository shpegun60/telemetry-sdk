// Looking for the serial ports while a driver does not answer: the list comes
// from the next look, a late answer does not replace a newer one, and neither
// the list's end nor the program's waits for the driver. MIT.
#include "Checks.hpp"
#include "MeasuringDevice.hpp"
#include "bench/SerialBench.hpp"
#include <integration/qt/SerialPorts.hpp>
#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QProcess>
#include <QtCore/QThread>
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <utility>

namespace {
using namespace serial_bench;

// The list as a program has it: whether it was heard of, and what is in it.
struct List {
	qt::SerialPorts ports;
	int heard = 0;

	List()
	{
		QObject::connect(&ports, &qt::SerialPorts::changed, &ports, [this] {
			++heard;
		});
	}
};

QStringList names(const List& list)
{
	QStringList names;
	for (const auto& port : list.ports.ports())
		names += port.name;
	return names;
}

// A form asks every 2 s and whenever its list opens; here more often.
bool askUntil(List& list, const std::function<bool()>& done, int milliseconds)
{
	QElapsedTimer clock;
	clock.start();
	while (!done() && clock.elapsed() < milliseconds) {
		list.ports.look();
		settle(50);
	}
	return done();
}
} // namespace

void checkLooking(Tally& check)
{
	const auto first = ownNamed("COM3", "/dev/ttyS0"), second = ownNamed("COM6", "/dev/ttyACM0");
	SerialBench bench(&measuringDevice);
	auto list = std::make_unique<List>();
	bench.plug({first, QStringLiteral("Communications Port"), false});

	// The first look sees one port and does not come back.
	bench.holdLooks(1);
	QElapsedTimer clock;
	clock.start();
	const bool early = askUntil(
	    *list,
	    [&] {
		    return list->heard > 0;
	    },
	    1000);
	check(!early && bench.listCount() == 1)
	    .says(QStringLiteral("a look the driver holds is waited for, not doubled (%1 looks in 1 s)")
	              .arg(bench.listCount()));
	bench.plug({second, QStringLiteral("STMicroelectronics STLink Virtual COM Port"), true});
	check(askUntil(
	          *list,
	          [&] {
		          return list->heard > 0;
	          },
	          15000) &&
	      names(*list) == QStringList{second, first} && bench.listCount() == 2)
	    .says(QStringLiteral("then the next look finds the ports: %1, after %2 ms and %3 looks")
	              .arg(names(*list).join(QStringLiteral(", ")))
	              .arg(clock.elapsed())
	              .arg(bench.listCount()));
	bench.letLooksGo();
	settle(300);
	check(names(*list) == QStringList{second, first})
	    .says(QStringLiteral("the first one's late answer does not replace the newer list: %1")
	              .arg(names(*list).join(QStringLiteral(", "))));
	bench.unplug(first);
	check(askUntil(
	          *list,
	          [&] {
		          return names(*list) == QStringList{second};
	          },
	          3000))
	    .says(QStringLiteral("and the ports are looked for as before: %1")
	              .arg(names(*list).join(QStringLiteral(", "))));

	// The list goes while the driver holds a look; its answer finds nobody.
	bench.holdLooks(1);
	const auto looks = bench.listCount();
	list->ports.look();
	(void)await(
	    [&] {
		    return bench.listCount() > looks;
	    },
	    3000);
	clock.restart();
	list.reset();
	check(clock.elapsed() < 1000)
	    .says(QStringLiteral("the list ends without waiting for the driver (%1 ms)")
	              .arg(clock.elapsed()));
	bench.letLooksGo();
	settle(300);

	// The same for the whole program, the driver answering just after its end,
	// and never. One that answers as drivers do is waited for. And one that answers
	// while the program goes, many times: what two threads do then is chance. The last
	// is stuck when std::exit() ends the program.
	for (const auto& [driver, times] :
	     {std::pair("answered", 1), {"silent", 1}, {"quick", 1}, {"then", 60}, {"exit", 1}}) {
		bool right = true;
		qint64 took = 0;
		QProcess program;
		for (int time = 0; time < times && right; ++time) {
			clock.restart();
			program.start(QCoreApplication::applicationFilePath(),
			              {QStringLiteral("--end-while-looking"), QString::fromLatin1(driver)});
			const bool ended = program.waitForFinished(8000);
			took = std::max(took, clock.elapsed());
			if (!ended) {
				program.kill();
				(void)program.waitForFinished(5000);
			}
			right =
			    ended && program.exitStatus() == QProcess::NormalExit && program.exitCode() == 0;
		}
		check(right).says(
		    QStringLiteral(
		        "the program ends while it looks for the ports, the driver %1 (%2 ms, exit %3)")
		        .arg(QString::fromLatin1(driver))
		        .arg(took)
		        .arg(program.exitCode()));
	}
}

int endWhileLooking(int& argc, char** argv, std::string_view driver)
{
	SerialBench bench(&measuringDevice);
	const bool quick = driver == "quick";
	if (quick)
		bench.setListMs(30);
	else
		bench.holdLooks(1);
	if (driver == "exit")
		postsNothingAtExit([&bench] {
			bench.letLooksGo();
		});
	bool looks = false;
	{
		QCoreApplication application(argc, argv);
		List list;
		list.ports.look();
		looks = quick || await(
		                     [&] {
			                     return bench.listCount() == 1;
		                     },
		                     3000);
		if (looks && driver == "exit")
			std::exit(0);
	}
	if (quick)
		return bench.listCount() == 1 ? 0 : 1;
	if (driver == "then")
		bench.letLooksGo();
	if (driver == "answered") {
		bench.letLooksGo();
		QThread::msleep(300);
	}
	return looks ? 0 : 1;
}
