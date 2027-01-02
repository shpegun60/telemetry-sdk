// Answers that a serial line loses: README.md. MIT.
#include "Bench.hpp"
#include "Endure.hpp"

#include <integration/qt/SerialTransport.hpp>
#include <QtCore/QCoreApplication>
#include <cstdio>

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	using namespace lost_answers;
	const std::pair<const char*, void (*)()> parts[]{{"field",
	                                                  [] {
		                                                  checkReading(readings()[0]);
	                                                  }},
	                                                 {"many",
	                                                  [] {
		                                                  checkReading(readings()[1]);
	                                                  }},
	                                                 {"batch",
	                                                  [] {
		                                                  checkReading(readings()[2]);
	                                                  }},
	                                                 {"list",
	                                                  [] {
		                                                  checkReading(fileReadings()[0]);
	                                                  }},
	                                                 {"size",
	                                                  [] {
		                                                  checkReading(fileReadings()[1]);
	                                                  }},
	                                                 {"piece",
	                                                  [] {
		                                                  checkReading(fileReadings()[2]);
	                                                  }},
	                                                 {"files", checkFiles},
	                                                 {"rates", checkRates},
	                                                 {"silence", checkSilence},
	                                                 {"slow", checkSlowGetters},
	                                                 {"changes", checkChanges},
	                                                 {"lease", checkLease},
	                                                 {"enduring", checkEnduring},
	                                                 {"retries", checkRetries}};
	const auto asked = app.arguments().mid(1);
	// A board, by hand: README.md.
	if (const auto at = asked.indexOf(QStringLiteral("--port")); at >= 0) {
		const auto value = [&asked](const char* name, const QString& other) {
			const auto place = asked.indexOf(QLatin1String(name));
			return place >= 0 ? asked.value(place + 1, other) : other;
		};
		const auto port = asked.value(at + 1);
		const auto baud = value("--baud", QStringLiteral("115200")).toInt();
		const auto minutes = value("--minutes", QStringLiteral("60")).toDouble();
		if (baud <= 0) {
			std::fprintf(stderr, "--baud: a number above 0\n");
			return 2;
		}
		const auto wrong =
		    endure(
		        [&] {
			        auto made = std::make_unique<telemetry::integration::qt::SerialTransport>();
			        made->setTarget(port, baud);
			        return made;
		        },
		        baud, minutes * 60, true)
		        .wrong();
		std::printf("%s\n", wrong.empty()
		                        ? "Good: no connection ended, and the device's own count agrees"
		                        : ("NOT as it should be: " + wrong).c_str());
		return wrong.empty() ? 0 : 1;
	}
	for (const auto& [name, part] : parts) {
		if (!asked.isEmpty() && !asked.contains(QLatin1String(name)))
			continue;
		const auto before = checks();
		QElapsedTimer since;
		since.start();
		part();
		std::printf("%s: %u checks in %.1f s\n", name, checks() - before,
		            double(since.elapsed()) / 1000);
		std::fflush(stdout);
	}
	std::printf("Lost answers: %u checks, %u failures\n", checks(), failures());
	return failures() == 0 ? 0 : 1;
}
