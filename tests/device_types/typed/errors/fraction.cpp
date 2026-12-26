// A number with a fraction into a whole one. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.system.Period.write(self, 21.5); // here
}
