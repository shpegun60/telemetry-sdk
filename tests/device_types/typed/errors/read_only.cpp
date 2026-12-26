// A write to a value the device only lets be read. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.room.Temperature.write(self, 21.5F); // here
}
