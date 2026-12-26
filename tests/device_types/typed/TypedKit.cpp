// The same with the typed device in it. MIT.
#include "Says.hpp"
#include <one/Device.hpp>

void kit()
{
	telemetry::integration::qt::ConnectionSession session;
	const one::Device device{session};
	device.room.Limit.read(&session, [](const auto&) {
	});
	say("kit");
}
