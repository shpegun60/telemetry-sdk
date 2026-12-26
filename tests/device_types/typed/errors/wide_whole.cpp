// An int that is known only then, into an i16. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	int value = 5;
	device.system.Trim.write(self, value); // here
}
