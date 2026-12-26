// The program of that library: its connections are held to the library's types. MIT.
#include <integration/qt/DeviceTypes.hpp>
#include <cstdio>
int kit();

int main()
{
	for (const auto& set : telemetry::integration::qt::deviceTypes())
		std::printf("%s %d\n", qUtf8Printable(set.name), int(set.descriptor.size()));
	return kit();
}
