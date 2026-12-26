// A path it does not have. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.read<"room/Temprature">(self, nothing); // here
}
