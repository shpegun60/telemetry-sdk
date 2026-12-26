// A number into one of a list of names. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.room.Mode.write(self, 1); // here
}
