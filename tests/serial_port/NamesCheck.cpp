// The spelling of a port, the order of the list, and the words of a failure. MIT.
#include "Checks.hpp"
#include "MeasuringDevice.hpp"
#include "bench/SerialBench.hpp"
#include <integration/qt/SerialPorts.hpp>
#include <integration/qt/SerialWords.hpp>

void checkNames(Tally& check)
{
	using qt::SerialFault;
	using qt::SerialWords;
	const auto first = ownNamed("com6", "ttyACM0"), name = ownNamed("COM6", "/dev/ttyACM0");

	// One port, however it is spelt.
	const auto windows = [](const char* typed) {
		return qt::serialPortName(QString::fromLatin1(typed), true);
	};
	const auto elsewhere = [](const char* typed) {
		return qt::serialPortName(QString::fromLatin1(typed), false);
	};
	check(windows("com6") == QStringLiteral("COM6") &&
	      windows(" COM6 ") == QStringLiteral("COM6") &&
	      windows("\\\\.\\com12") == QStringLiteral("COM12") && windows("").isEmpty())
	    .says(QStringLiteral("com6, COM6 and the device path are one port on Windows"));
	check(elsewhere("ttyACM0") == QStringLiteral("/dev/ttyACM0") &&
	      elsewhere(" /dev/ttyACM0") == QStringLiteral("/dev/ttyACM0") &&
	      elsewhere("/dev/serial/by-id/usb-ST_Link-if02") ==
	          QStringLiteral("/dev/serial/by-id/usb-ST_Link-if02") &&
	      elsewhere("ttyacm0") != elsewhere("ttyACM0") && elsewhere("  ").isEmpty())
	    .says(QStringLiteral("a path keeps its case on Linux, a bare name gets /dev/"));
	check(qt::SerialPorts::portName(first) == name)
	    .says(QStringLiteral("portName() goes by the rule of this system"));

	// Every failure names the port at its start, where a header's chip shows it.
	for (const auto fault :
	     {SerialFault::Absent, SerialFault::Taken, SerialFault::NotPermitted, SerialFault::BadRate,
	      SerialFault::Slow, SerialFault::Failed, SerialFault::Gone, SerialFault::Stopped}) {
		const auto words = SerialWords::failure({fault, QStringLiteral("detail")}, name, 115200);
		std::printf("  %s\n", qPrintable(words));
		check(words.left(40).contains(name))
		    .says(QStringLiteral("a failure names its port first: %1").arg(words));
	}
	for (const auto& words :
	     {SerialWords::noAnswer(name, 115200), SerialWords::notTelemetry(name, 115200),
	      SerialWords::fellSilent(name), SerialWords::wrongAnswer(name),
	      SerialWords::stoppedAnswering(name) + QStringLiteral(" exchange timed out")}) {
		std::printf("  %s\n", qPrintable(words));
		check(words.left(45).contains(name))
		    .says(QStringLiteral("a silence names its port first: %1").arg(words));
	}
	check(SerialWords::failure({SerialFault::NotPermitted, {}}, name, 115200)
	          .contains(QStringLiteral("dialout")) &&
	      SerialWords::failure({SerialFault::NotPermitted, QStringLiteral("uucp")}, name, 115200)
	          .contains(QStringLiteral("-aG uucp")))
	    .says(QStringLiteral(
	        "no permission names the group that has it, dialout when it is not known"));

	// The list: the likely device first, COM10 after COM9.
	serial_bench::SerialBench bench(&measuringDevice);
	for (const auto& [port, usb] :
	     {std::pair("COM10", false), {"COM9", false}, {"COM12", true}, {"COM1", false}})
		bench.plug({QString::fromLatin1(port), {}, usb});
	qt::SerialPorts ports;
	ports.look();
	QStringList order;
	(void)await([&] {
		return !ports.ports().isEmpty();
	});
	for (const auto& port : ports.ports())
		order += port.name;
	check(order == QStringList{QStringLiteral("COM12"), QStringLiteral("COM1"),
	                           QStringLiteral("COM9"), QStringLiteral("COM10")})
	    .says(QStringLiteral("USB ports first, then in the order of their numbers"));

	// What is told, and what is not.
	int told = 0;
	QObject::connect(&ports, &qt::SerialPorts::changed, &ports, [&] {
		++told;
	});
	const auto again = [&] {
		const auto looks = bench.listCount();
		ports.look();
		(void)await([&] {
			return bench.listCount() > looks;
		});
		settle(100);
		return told;
	};
	check(again() == 0).says(QStringLiteral("the same ports are not told again"));
	for (const auto& port : order)
		bench.unplug(port);
	check(again() == 1 && ports.ports().isEmpty() && again() == 1)
	    .says(QStringLiteral("the last one pulled out is told, once"));
	qt::SerialPorts none;
	bool heard = false;
	QObject::connect(&none, &qt::SerialPorts::changed, &none, [&] {
		heard = true;
	});
	none.look();
	check(await([&] {
		return heard;
	})).says(QStringLiteral("the first look is told of, with no port too"));
}
