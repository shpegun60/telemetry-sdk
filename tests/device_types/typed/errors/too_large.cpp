// A number in the program that a u8 cannot hold. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.system.Level.write(self, 300); // here
}
