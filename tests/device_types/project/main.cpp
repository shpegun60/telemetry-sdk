// Says which sets of types this program has. MIT.
#include "Heating.hpp"
#include <integration/qt/DeviceTypes.hpp>
#include <cstdio>

int main()
{
	std::printf("sets");
	for (const auto& set : telemetry::integration::qt::deviceTypes())
		std::printf(" %s %d", qUtf8Printable(set.name), int(set.descriptor.size()));
	std::printf("\n");
	return 0;
}
