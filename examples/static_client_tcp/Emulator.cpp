/*
 * The pump served on this computer (127.0.0.1 only), and the source of the
 * generator's descriptor.
 *
 *   emulator --descriptor pump.bin     write the descriptor the generator reads, then exit
 *   emulator [port]                    serve one client, then exit (port 0: a free one)
 *
 * The device side is the one a firmware has - tcp::DeviceServer - behind
 * qt::DeviceListener, which is the part that is a socket. On a board an lwIP
 * callback or a task plays the listener's role (lib/integration/tcp/README.md).
 *
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
#include "Model.hpp"

#include <telemetry/Device.hpp>
#include <integration/qt/DeviceListener.hpp>

#include <QtCore/QCoreApplication>
#include <QtCore/QFile>

#include <cstdio>
#include <iterator>

namespace tcp = telemetry::integration::tcp;
namespace qt = telemetry::integration::qt;

using Server = tcp::DeviceServer<pump::model>;

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	const QStringList args = app.arguments();
	if (args.size() == 3 && args[1] == QLatin1String("--descriptor")) {
		QFile out(args[2]);
		if (!out.open(QIODevice::WriteOnly))
			return 2;
		const auto& bytes =
		    Server::packedDescriptor; // the packed descriptor the server itself serves
		out.write(reinterpret_cast<const char*>(std::data(bytes)),
		          static_cast<qint64>(std::size(bytes)));
		return 0;
	}
	static Server server;
	if (server.fault() != tcp::DeviceServerFault::None)
		return 3;
	qt::DeviceListener listener{server};
	QObject::connect(&listener, &qt::DeviceListener::clientDisconnected, &app, [&app] {
		app.quit();
	});
	if (!listener.listen(args.size() >= 2 ? static_cast<quint16>(args[1].toUInt()) : quint16{0}))
		return 1;
	std::printf("listening on 127.0.0.1:%u\n", static_cast<unsigned>(listener.port()));
	std::fflush(stdout);
	const int code = app.exec();
	std::printf("device: Prime ran for %u ms, setpoint %.1f bar\n",
	            static_cast<unsigned>(pump::unit.primedMs()),
	            static_cast<double>(pump::unit.settings().setpointBar));
	return code;
}
