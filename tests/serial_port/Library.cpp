// The SDK inside a library that a program loads, uses and unloads: a plugin with a
// serial port. What the library leaves behind with Qt is called when the program
// ends, and then its code is gone. MIT.
#include "FakePort.hpp"
#include <integration/qt/SerialLink.hpp>
#include <integration/qt/SerialPorts.hpp>
#include <integration/qt/SerialTransport.hpp>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <cstring>
#include <functional>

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
