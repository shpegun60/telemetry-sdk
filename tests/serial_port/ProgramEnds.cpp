// Programs that end while their serial port is opening, open, stuck or without its
// thread, each started as a process of its own: it has to end well, and soon. MIT.
#include "Checks.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QProcess>
#include <algorithm>
#include <cstdio>

namespace {
struct Ending {
	const char* name;
	const char* what;
	fake::Driver driver;
	// How long the program runs before it ends, and stays in main() after the application.
	int runMs, stayMs;
	// Nobody destroys the transport before the application goes.
	bool kept = false;
	// The driver answers just after the application's end.
	bool answers = false;
	// It is still opening the port at the application's end.
	bool leaves = false;
	// How often it is tried: what two threads do in the same moment is chance.
	int times = 1;
};

const Ending endings[]{
    {.name = "opening",
     .what = "a port that takes 0.2 s is opening",
     .driver = {.openMs = 200},
     .runMs = 20,
     .stayMs = 0,
     .leaves = true},
    {.name = "opening-stays",
     .what = "the same, and it is long in ending",
     .driver = {.openMs = 200, .talks = true},
     .runMs = 20,
     .stayMs = 400,
     .leaves = true},
    {"open", "a port is open and talks", {.talks = true}, 100, 0},
    {"open-kept", "the same, and nobody closes it", {.talks = true}, 100, 0, true},
    {"closing", "a port takes 0.2 s to close", {.closeMs = 200, .talks = true}, 100, 0},
    {"hung", "the driver never answers", {.stuck = true}, 50, 0, false, false, true},
    {"hung-kept", "the same, and nobody closes it", {.stuck = true}, 50, 0, true, false, true},
    {"hung-answers",
     "the driver answers just after the end",
     {.stuck = true, .talks = true},
     50,
     200,
     false,
     true,
     true},
    {"hung-answers-kept",
     "the same, and nobody closes it",
     {.stuck = true, .talks = true},
     50,
     200,
     true,
     true,
     true},
    {"hung-answers-then",
     "the driver answers while the program goes",
     {.stuck = true, .talks = true},
     5,
     0,
     false,
     true,
     true,
     60},
    {"ended", "the port's thread has ended", {.talks = true, .endsThreadAfterMs = 0}, 0, 0},
    {"ended-kept",
     "the same, and nobody closes it",
     {.talks = true, .endsThreadAfterMs = 0},
     0,
     0,
     true},
    {"ends", "the port's thread ends just then", {.talks = true, .endsThreadAfterMs = 50}, 50, 0},
};
// A driver that opens a port is not waited for; one that closes it is, half a
// second at most. The rest is for a computer under load.
constexpr qint64 soonMs = 400;
} // namespace

int endingProgram(int& argc, char** argv)
{
	const Ending* ending = nullptr;
	for (const auto& candidate : endings)
		if (qstrcmp(candidate.name, argv[2]) == 0)
			ending = &candidate;
	if (!ending)
		return 2;
	auto& ports = fake::Ports::all();
	static std::unique_ptr<qt::SerialTransport> kept;
	bool over = false;
	int late = 0;
	QElapsedTimer clock;
	{
		QCoreApplication app(argc, argv);
		auto transport = std::make_unique<qt::SerialTransport>();
		use(*transport, ending->driver);
		QObject::connect(transport.get(), &qt::SerialTransport::transportError, &app, [&] {
			late += over;
		});
		transport->setTarget(QStringLiteral("END"), 115200);
		transport->open(qt::Opening::encoded(5));
		(void)await([&] {
			return ports.made > 0;
		});
		if (ending->runMs != 0)
			(void)await(
			    [] {
				    return false;
			    },
			    ending->runMs);
		else
			QThread::msleep(50);
		over = true;
		if (ending->kept)
			kept = std::move(transport);
		clock.start();
	}
	const auto took = clock.elapsed();
	const auto left = ports.alive.load();
	if (ending->answers)
		ports.letGo();
	QThread::msleep(static_cast<unsigned long>(ending->stayMs));
	std::printf("ended in %lld ms, ports left %d, after %d, late %d\n",
	            static_cast<long long>(took), left, ports.alive.load(), late);
	std::fflush(stdout);
	if (late != 0 || took > soonMs)
		return 3;
	// An open port is closed by then, and one that was opening once its driver is through.
	return (left == 0) == !ending->leaves && (ending->stayMs == 0 || ports.alive == 0) ? 0 : 4;
}

void programsThatEnd(const QString& self)
{
	for (const auto& ending : endings) {
		const auto what = QString::fromLatin1(ending.what);
		QString wrong, said;
		int badly = 0;
		qint64 longest = 0;
		for (int time = 0; time < ending.times; ++time) {
			QProcess program;
			program.setProcessChannelMode(QProcess::MergedChannels);
			QElapsedTimer clock;
			clock.start();
			program.start(self, {QStringLiteral("--ends"), QString::fromLatin1(ending.name)});
			const bool over = program.waitForFinished(8000);
			longest = std::max(longest, clock.elapsed());
			if (!over) {
				program.kill();
				(void)program.waitForFinished(5000);
			}
			said = QString::fromUtf8(program.readAll()).trimmed();
			if (over && program.exitStatus() == QProcess::NormalExit && program.exitCode() == 0)
				continue;
			++badly;
			wrong = QStringLiteral("%1 (exit %2)").arg(said).arg(program.exitCode());
		}
		check(
		    badly == 0,
		    QStringLiteral("a program ends while %1: %2 (%3 ms at most%4)")
		        .arg(what, badly == 0 ? said.section(QLatin1Char('\n'), -1) : wrong)
		        .arg(longest)
		        .arg(ending.times == 1
		                 ? QString()
		                 : QStringLiteral(", %1 of %2 times badly").arg(badly).arg(ending.times)));
	}
}
