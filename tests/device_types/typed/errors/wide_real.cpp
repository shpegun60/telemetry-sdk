// A double that is known only when the program runs, into a float. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	double value = 21.5;
	device.room.Limit.write(self, value); // here
}
