// A callback that takes no answer. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	const auto takesText = [](const QString&) {
	};
	device.room.Limit.read(self, takesText); // here
}
