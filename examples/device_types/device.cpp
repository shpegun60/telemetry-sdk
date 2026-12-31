/*
 * @file device.cpp
 * @brief A thermostat on this computer, in two firmwares: what a board would hold.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 *   firmware_1 5577                             serves it at that port; 0 takes a free one
 *   firmware_1 --descriptor descriptor.bin      writes its description, as `fetch` reads it
 *
 * In firmware 2 the limit is in kelvin, and the temperature has another name.
 */
#include <integration/qt/DeviceListener.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <integration/telemetry/v3/IdentityFile.hpp>
#include <telemetry/Telemetry.hpp>

#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QStringList>

#include <cstdio>
#include <functional>

namespace {
struct Pair {
	std::int32_t a, b;
};

struct Sum {
	std::int32_t value;
};

Sum add(const Pair& pair) noexcept
{
	return {pair.a + pair.b};
}

float temperature = 21.5F;
#if FIRMWARE == 1
float limit = 22.0F;
constexpr auto air = telemetry::field("Temperature", std::cref(temperature)).unit("degC");
constexpr auto most = telemetry::setting<5, 30>("Limit", limit).unit("degC");
#else
float limit = 295.0F;
constexpr auto air = telemetry::field("AirTemperature", std::cref(temperature)).unit("degC");
constexpr auto most = telemetry::setting<278, 303>("Limit", limit).unit("K");
#endif
constexpr telemetry::Model model{telemetry::group("room", air, most),
                                 telemetry::group("system", telemetry::service<&add>("Add"))};
using Server = telemetry::integration::tcp::DeviceServer<model, {.files = 1}>;
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	const auto arguments = app.arguments();
	if (arguments.size() == 3 && arguments[1] == QStringLiteral("--descriptor")) {
		QFile file(arguments[2]);
		const auto& bytes = Server::packedDescriptor;
		const auto size = static_cast<qint64>(bytes.size());
		return file.open(QIODevice::WriteOnly) &&
		               file.write(reinterpret_cast<const char*>(bytes.data()), size) == size
		           ? 0
		           : 1;
	}

	// This one is a program on a computer. A board takes its chip's own number and never a
	// constant: doc/user/GettingStarted.md, step 11.
	resource::telemetry::v3::IdentityFile identity;
	(void)identity.set("TH-0042", "Thermostat, kitchen", "TH1", FIRMWARE == 1 ? "1.0" : "2.0");
	Server server{resource::file(telemetry::protocol::identity::path, identity)};
	telemetry::integration::qt::DeviceListener listener{server};
	if (!listener.listen(arguments.value(1).toUShort())) {
		std::printf("%s\n", qUtf8Printable(listener.errorString()));
		return 1;
	}
	std::printf("listening %d\n", int(listener.port()));
	std::fflush(stdout);
	return QCoreApplication::exec();
}
