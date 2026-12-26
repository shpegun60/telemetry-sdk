// A callback that takes no answer. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.room.Limit.read(self, [](const QString&) {
	}); // here
}
