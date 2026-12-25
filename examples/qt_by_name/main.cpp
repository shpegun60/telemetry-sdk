/*
 * @file main.cpp
 * @brief Heating at work: against a thermostat in this process, or a device at an address.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 *   qt_by_name                    a thermostat of its own, on this computer
 *   qt_by_name 192.168.1.10 5577  a device that has room/Limit, system/Add and system/Restart
 */
#include "Heating.hpp"

#include <integration/qt/DeviceListener.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <telemetry/Telemetry.hpp>

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>

#include <cstdio>

namespace {
// The thermostat: what a firmware would hold.
float limit = 21.0F;

struct Pair {
	std::int32_t a, b;
};

struct Sum {
	std::int32_t value;
};

void restart() noexcept
{}

Sum add(const Pair& pair) noexcept
{
	return {pair.a + pair.b};
}

constexpr telemetry::Model model{
    telemetry::group("room", telemetry::setting<5, 30>("Limit", limit).unit("degC")),
    telemetry::group("system", telemetry::command<&restart>("Restart"),
                     telemetry::service<&add>("Add"))};
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	const auto arguments = app.arguments();

	telemetry::integration::tcp::DeviceServer<model> server;
	telemetry::integration::qt::DeviceListener listener{server};
	QString host = QStringLiteral("127.0.0.1");
	quint16 port = 0;
	if (arguments.size() == 3) {
		host = arguments[1];
		port = arguments[2].toUShort();
	} else if (listener.listen()) {
		port = listener.port();
	}

	ConnectionSession session;
	int step = 0;
	Heating* heating = nullptr;
	// One thing after another: each answer starts the next.
	const auto next = [&](const QString& said) {
		std::printf("%s\n", qUtf8Printable(said));
		switch (step++) {
			case 0:
				return heating->warmer();
			case 1:
				return heating->add(3, 4);
			case 2:
				return heating->restart();
			default:
				return QCoreApplication::exit(0);
		}
	};
	Heating made{session, next};
	heating = &made;
	QObject::connect(&session, &ConnectionSession::stateChanged, &app, [&] {
		if (session.ready() && step == 0) {
			next(QStringLiteral("connected"));
		} else if (!session.ready() && !session.connecting()) {
			std::printf("%s\n", qUtf8Printable(session.lastError()));
			QCoreApplication::exit(1);
		}
	});
	session.connectTcpReference(host, port);
	return QCoreApplication::exec();
}
