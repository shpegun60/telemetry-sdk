// The SDK inside a library that a program loads: a plugin with a serial port. Unloaded
// again, what the library leaves behind with Qt is called when the program ends, and
// then its code is gone. Not unloaded, it is left by Windows when the program's other
// threads have been ended wherever they were. MIT.
#include "FakePort.hpp"
#include <integration/qt/SerialLink.hpp>
#include <integration/qt/SerialPorts.hpp>
#include <integration/qt/SerialTransport.hpp>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <cstring>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

namespace qt = telemetry::integration::qt;

namespace {
// An event loop as programs have one: only that deletes what asked for it.
bool await(const std::function<bool()>& done, int milliseconds)
{
	QEventLoop loop;
	QElapsedTimer deadline;
	deadline.start();
	QTimer beat;
	QObject::connect(&beat, &QTimer::timeout, &loop, [&] {
		if (done() || deadline.elapsed() >= milliseconds)
			loop.quit();
	});
	beat.start(5);
	loop.exec();
	return done();
}
} // namespace

// "port" opens one and closes it, "list" looks for the ports. True when that went
// well; the threads have gone by then.
extern "C" Q_DECL_EXPORT bool useSerial(const char* what)
{
	bool heard = false;
	if (std::strcmp(what, "port") == 0) {
		qt::SerialTransport transport;
		qt::SerialSeam::link(transport).setPorts([] {
			return std::make_unique<fake::Port>(fake::Driver{});
		});
		transport.setTarget(QStringLiteral("LIBRARY"));
		transport.open(qt::Opening::encoded(5));
		heard = await(
		    [] {
			    return fake::Ports::all().opened > 0;
		    },
		    3000);
	} else {
		qt::SerialComputer::replace({[] {
			                             return QList<qt::SerialPorts::Port>{};
		                             },
		                             {}});
		qt::SerialPorts ports;
		QObject::connect(&ports, &qt::SerialPorts::changed, &ports, [&] {
			heard = true;
		});
		ports.look();
		(void)await(
		    [&] {
			    return heard;
		    },
		    3000);
	}
	(void)await(
	    [] {
		    return false;
	    },
	    200);
	return heard;
}

// Many ports being opened, or looks for them, that their drivers hold, and nobody wants
// any more: what two threads do in the moment the program goes is chance, less so with many.
extern "C" Q_DECL_EXPORT bool holdSerial(const char* what)
{
	constexpr int many = 64;
	auto& ports = fake::Ports::all();
	if (std::strcmp(what, "port") == 0) {
		std::vector<std::unique_ptr<qt::SerialTransport>> transports;
		for (int at = 0; at < many; ++at) {
			auto& transport = *transports.emplace_back(std::make_unique<qt::SerialTransport>());
			qt::SerialSeam::link(transport).setPorts([] {
				return std::make_unique<fake::Port>(fake::Driver{.stuck = true});
			});
			transport.setTarget(QStringLiteral("HELD%1").arg(at));
			transport.open(qt::Opening::encoded(5));
		}
		// The threads of all ports have one lock, and one of these has it at any moment.
		for (int at = 0; at < 4; ++at)
			std::thread([] {
				for (;;)
					(void)qt::SerialLink::waitUntilClosed(0);
			}).detach();
		return await(
		    [&] {
			    return ports.made == many;
		    },
		    5000);
	}
	qt::SerialComputer::replace({[] {
		                             auto& held = fake::Ports::all();
		                             ++held.made;
		                             const QMutexLocker locker(&held.mutex);
		                             while (!held.released)
			                             (void)held.go.wait(&held.mutex);
		                             return QList<qt::SerialPorts::Port>{};
	                             },
	                             {}});
	std::vector<std::unique_ptr<qt::SerialPorts>> lists;
	for (int at = 0; at < many; ++at)
		lists.emplace_back(std::make_unique<qt::SerialPorts>())->look();
	return await(
	    [&] {
		    return ports.made == many;
	    },
	    5000);
}

extern "C" Q_DECL_EXPORT void letSerialGo()
{
	fake::Ports::all().letGo();
}
