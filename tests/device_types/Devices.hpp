// A thermostat in several firmwares, a pump, and a port that counts what a
// program asks of the one behind it: requests of values apart from the files a
// connection is opened with. MIT.
#ifndef TELEMETRY_TESTS_DEVICE_TYPES_DEVICES_HPP
#define TELEMETRY_TESTS_DEVICE_TYPES_DEVICES_HPP
#pragma once
#include <integration/qt/DeviceListener.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <integration/telemetry/v3/IdentityFile.hpp>
#include <telemetry/Telemetry.hpp>
#include <QByteArray>
#include <QHash>
#include <QStringList>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <span>
#include <string_view>

namespace house {
enum class Mode : std::uint8_t {
	Off,
	Heating,
	Cooling
};

struct Settings {
	float target;
	Mode mode;
};

struct Pair {
	std::int32_t a, b;
};

struct Sum {
	std::int32_t value;
};

inline float temperature = 21.5F, limit = 22, wave = 0.5F;
inline std::int32_t wholeLimit = 22;
inline std::uint32_t period = 500;
inline std::int16_t trim = 3;
inline std::uint8_t level = 1;
inline bool heating = true;
inline Mode mode = Mode::Heating;
inline Settings settings{20, Mode::Heating};
inline std::array<float, 4> table{1, 2, 3, 4};
// How often a value was read or changed, whoever's way it was.
inline unsigned reads = 0, writes = 0, calls = 0;

inline float readTemperature() noexcept
{
	++reads;
	return temperature;
}

inline float readLimit() noexcept
{
	++reads;
	return limit;
}

inline telemetry::WriteResult writeLimit(float next) noexcept
{
	++writes;
	if (!(next >= 5 && next <= 303))
		return telemetry::WriteResult::InvalidValue;
	limit = next;
	return telemetry::WriteResult::Applied;
}

inline Settings readSettings() noexcept
{
	++reads;
	return settings;
}

inline telemetry::WriteResult writeSettings(const Settings& next) noexcept
{
	++writes;
	settings = next;
	return telemetry::WriteResult::Applied;
}

inline telemetry::CommandResult restart() noexcept
{
	++calls;
	return telemetry::CommandResult::Executed;
}

inline Sum add(const Pair& pair) noexcept
{
	++calls;
	return {pair.a + pair.b};
}
} // namespace house

template<>
struct telemetry::reflection::TypeReflection<house::Settings> {
	static constexpr auto limits = telemetry::memberLimits(telemetry::unit("target", "\u00b0C"),
	                                                       telemetry::range("target", 5, 30));
};

// The parts that every firmware of the thermostat has.
#define HOUSE_LIMIT telemetry::field<&house::readLimit, &house::writeLimit>("Limit")
#define HOUSE_REST                                                                                 \
	telemetry::field<&house::readSettings, &house::writeSettings>("Settings"),                     \
	    telemetry::field("Mode", house::mode), telemetry::field("Heating", house::heating),        \
	    telemetry::field("Table", house::table)
#define HOUSE_SIGNALS                                                                              \
	telemetry::group("signals", telemetry::field("Wave", std::cref(house::wave)).unit("V"))
#define HOUSE_SYSTEM                                                                               \
	telemetry::field("Period", house::period).unit("ms"), telemetry::field("Trim", house::trim),   \
	    telemetry::field("Level", house::level), telemetry::command<&house::restart>("Restart"),   \
	    telemetry::service<&house::add>("Add")
#define HOUSE_TEMPERATURE(name) telemetry::field<&house::readTemperature>(name).unit("\u00b0C")

namespace house {
// The firmware the types are made from.
inline constexpr telemetry::Model right{telemetry::group("room", HOUSE_TEMPERATURE("Temperature"),
                                                         HOUSE_LIMIT.unit("\u00b0C").range(5, 30),
                                                         HOUSE_REST),
                                        HOUSE_SIGNALS, telemetry::group("system", HOUSE_SYSTEM)};
// One Field more.
inline constexpr telemetry::Model grown{
    telemetry::group("room", HOUSE_TEMPERATURE("Temperature"),
                     HOUSE_LIMIT.unit("\u00b0C").range(5, 30), HOUSE_REST),
    HOUSE_SIGNALS,
    telemetry::group("system", telemetry::field("Humidity", std::cref(wave)), HOUSE_SYSTEM)};
// The same names and types; the limit is in kelvin.
inline constexpr telemetry::Model kelvin{telemetry::group("room", HOUSE_TEMPERATURE("Temperature"),
                                                          HOUSE_LIMIT.unit("K").range(278, 303),
                                                          HOUSE_REST),
                                         HOUSE_SIGNALS, telemetry::group("system", HOUSE_SYSTEM)};
// One Field has another name.
inline constexpr telemetry::Model renamed{
    telemetry::group("room", HOUSE_TEMPERATURE("AirTemperature"),
                     HOUSE_LIMIT.unit("\u00b0C").range(5, 30), HOUSE_REST),
    HOUSE_SIGNALS, telemetry::group("system", HOUSE_SYSTEM)};
// The limit is a whole number.
inline constexpr telemetry::Model whole{
    telemetry::group("room", HOUSE_TEMPERATURE("Temperature"),
                     telemetry::field("Limit", wholeLimit).unit("\u00b0C").range(5, 30),
                     HOUSE_REST),
    HOUSE_SIGNALS, telemetry::group("system", HOUSE_SYSTEM)};
// The first group has another name, and so has every path in it.
inline constexpr telemetry::Model moved{
    telemetry::group("kitchen", HOUSE_TEMPERATURE("Temperature"),
                     HOUSE_LIMIT.unit("\u00b0C").range(5, 30), HOUSE_REST),
    HOUSE_SIGNALS, telemetry::group("system", HOUSE_SYSTEM)};
// Another product.
inline constexpr telemetry::Model pump{
    telemetry::group("pump", telemetry::field("Pressure", std::cref(temperature)).unit("bar"),
                     telemetry::field("Speed", std::cref(wave)).unit("rpm"),
                     telemetry::command<&restart>("Start")),
    telemetry::group("system", telemetry::field("Uptime", std::cref(period)).unit("s"))};
} // namespace house

template<const auto& model>
QByteArray describe()
{
	const std::span<const std::byte> bytes{
	    telemetry::integration::tcp::DeviceServer<model>::packedDescriptor};
	return {reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())};
}

// Who the device says it is.
struct Self {
	std::string_view name = "Thermostat, kitchen", model = "TH1", firmware = "1.4";
};

// The device of a model behind a port of this computer's, counting.
template<const auto& model>
class House {
public:
	resource::telemetry::v3::IdentityFile identity;
	telemetry::integration::tcp::DeviceServer<model, {.files = 1, .pushFields = 8}> server{
	    resource::file(telemetry::protocol::identity::path, identity)};
	// What arrived, by what it is: "LIST", "STAT /telemetry/descriptor.bin", "TEQ1".
	QHash<QString, unsigned> asked;
	unsigned connections = 0, values = 0;
	// Goes away as soon as its identity is asked for, or does not answer for it.
	bool goesAtIdentity = false, silentAtIdentity = false;
	// Does what it is asked and keeps every answer to itself.
	bool holds = false;
	telemetry::integration::qt::DeviceListener listener{*this};

	explicit House(Self self = {}, quint16 port = 0)
	{
		if (!self.name.empty() || !self.model.empty() || !self.firmware.empty())
			(void)identity.set("TH-0042", self.name, self.model, self.firmware);
		if (!listener.listen(port))
			std::abort();
	}

	void accept()
	{
		++connections;
		gone_ = silent_ = false;
		server.accept();
	}

	telemetry::integration::tcp::FeedResult receive(std::span<const std::byte> bytes)
	{
		static constexpr const char* operations[] = {"?", "LIST", "STAT", "READ", "WRITE", "SAVE"};
		if (bytes.size() > 4 && std::memcmp(bytes.data(), "TEQ1", 4) == 0) {
			++values;
			++asked[QStringLiteral("TEQ1")];
		} else if (!bytes.empty()) {
			const auto operation = std::to_integer<unsigned>(bytes[0]);
			auto what = QString::fromLatin1(operation < 6 ? operations[operation] : "?");
			std::uint32_t index = 0;
			if (operation > 1 && bytes.size() >= 5) {
				std::memcpy(&index, bytes.data() + 1, 4);
				what += QLatin1Char(' ') + path(index);
			}
			++asked[what];
			// The Fields' values are a file too, and so is a subscription.
			if (what.contains(QStringLiteral("values.bin")) ||
			    what == QStringLiteral("WRITE /telemetry/subscribe.bin"))
				++values;
			if (operation > 1 && path(index) == QStringLiteral("/telemetry/identity.bin")) {
				gone_ = goesAtIdentity;
				silent_ = silentAtIdentity;
			}
		}
		return server.receive(bytes);
	}

	std::span<const std::byte> outgoing(std::uint32_t nowMs, bool writable)
	{
		return gone_ || silent_ || holds ? std::span<const std::byte>{}
		                                 : server.outgoing(nowMs, writable);
	}

	void sent()
	{
		server.sent();
	}

	void close()
	{
		server.close();
	}

	bool closed() const
	{
		return gone_ || server.closed();
	}

	QString path(std::uint32_t index) const
	{
		const auto name = server.files().path(index);
		return name.empty() ? QStringLiteral("?")
		                    : QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
	}

private:
	bool gone_ = false, silent_ = false;
};
#endif
