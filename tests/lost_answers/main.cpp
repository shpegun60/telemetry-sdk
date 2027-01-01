// Answers that a serial line loses: README.md. MIT.
#include "Bench.hpp"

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
	                                                 {"lease", checkLease}};
	const auto asked = app.arguments().mid(1);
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
