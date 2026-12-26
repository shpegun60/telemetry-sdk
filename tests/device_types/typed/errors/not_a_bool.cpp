// A number into a bool. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.room.Heating.write(self, 1); // here
}
