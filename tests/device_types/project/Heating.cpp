// A class of a program that works by name, with one name the device does not have. The
// comments at the ends of lines say which places the build has to name. MIT.
#include "Heating.hpp"

void warmer(telemetry::integration::qt::ConnectionSession& session, QObject* window)
{
	const auto limit = session.endpoint("room/Limit"); // changed: room/Limit
	limit.read<float>(window, [limit, window](const auto& now) {
		if (now)
			limit.write(window, now.value() + 0.5F);
	});
	const auto misspelt = session.endpoint(QStringLiteral("room/Temprature")); // lacks
	misspelt.read<float>(window, [](const auto&) {
	});
}
