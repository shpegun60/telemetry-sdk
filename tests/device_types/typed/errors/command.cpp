// A Command that is read. MIT.
#include "head.hpp"

void wrong(const thermostat::Device& device, const QObject* self)
{
	device.system.Restart.read(self, nothing); // here
}
