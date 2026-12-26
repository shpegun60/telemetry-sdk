// A name the device does not have. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.room.Temprature.read(self, nothing); // here
}
