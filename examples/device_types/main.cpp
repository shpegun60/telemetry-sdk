/*
 * @file main.cpp
 * @brief Heating at work, or why this device is not the one the program was built for.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 *   thermostat 127.0.0.1 5577
 */
#include "Heating.hpp"

#include <integration/qt/DescriptionChanges.hpp>
#include <integration/qt/DeviceTypes.hpp>

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>

#include <cstdio>

namespace qt = telemetry::integration::qt;

namespace {
void say(const QString& words)
{
	std::printf("%s\n", qUtf8Printable(words));
}

// refused:begin
// The device is not the one this program was built for: what is otherwise in it.
void sayWhatChanged(const ConnectionSession& session)
{
	const auto device = session.refusedDevice();
	if (!device || device->otherDevice)
		return;
	for (const auto& types : qt::deviceTypes())
		if (types.name == session.types())
			for (const auto& line :
			     qt::descriptionChanges(types.descriptor, device->descriptor).lines())
				say("  " + line);
}

// refused:end
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	const auto arguments = app.arguments();
	if (arguments.size() != 3) {
		say("thermostat <address> <port>");
		return 2;
	}

	ConnectionSession session;
	int step = 0;
	Heating* heating = nullptr;
	// One thing after another: each answer starts the next.
	const auto next = [&](const QString& said) {
		say(said);
		switch (step++) {
			case 0:
				return heating->look();
			case 1:
				return heating->warmer();
			case 2:
				return heating->add(3, 4);
			default:
				return QCoreApplication::exit(0);
		}
	};
	Heating made{session, next};
	heating = &made;
	QObject::connect(&session, &ConnectionSession::stateChanged, &app, [&] {
		if (session.ready() && step == 0) {
			next(QStringLiteral("connected"));
		} else if (!session.connecting() && !session.lastError().isEmpty()) {
			say(session.lastError());
			sayWhatChanged(session);
			QCoreApplication::exit(1);
		}
	});
	session.connectTcpReference(arguments[1], arguments[2].toUShort());
	return QCoreApplication::exec();
}
