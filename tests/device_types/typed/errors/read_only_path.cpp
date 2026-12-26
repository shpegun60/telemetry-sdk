// The same by its path. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.write<"room/Temperature">(self, 21.5F); // here
}
