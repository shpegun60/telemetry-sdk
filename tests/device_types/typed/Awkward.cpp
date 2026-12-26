// A device whose groups and values have the names of what the generated class is
// made of: a group in a group of the same name, Device, QObject, a call. MIT.
#include <awkward/Device.hpp>
#include <cstdio>

int main()
{
	telemetry::integration::qt::ConnectionSession session;
	const awkward::Device_2 device{session};
	device.room.room.x.write(&session, 1.0F);
	device.room.room.room.y.write(&session, 2);
	device.room.In_room.write(&session, 3.0F);
	device.Device.read.write(&session, 4.0F);
	device.QObject.emit_.write(&session, 5.0F);
	device.QObject.call.call(&session);
	device.write<"room/room/room/y">(&session, 6);
	std::printf("compiled\n");
	return 0;
}
