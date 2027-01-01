// A device of many Fields and nothing else, whose opening is counted: Fields of
// 32 bits in groups of 50, half of them with a unit, an identity, and a Modbus map
// or none. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_OPENED_HPP
#define TELEMETRY_TESTS_WIRE_COST_OPENED_HPP
#pragma once

#include "Devices.hpp"
#include <integration/modbus/Server.hpp>
#include <integration/telemetry/v3/IdentityFile.hpp>
#include <telemetry/Telemetry.hpp>

namespace wire_cost::opened {
namespace ts = telemetry;
inline constexpr std::size_t groupFields = 50;
inline constexpr Names<groupFields> names{"Value"};
inline constexpr Names<20> groupNames{"Group"};

template<std::size_t Fields>
inline std::array<float, Fields> values{};

template<std::size_t Fields, std::size_t Group, std::size_t... I>
constexpr auto rows(std::index_sequence<I...>) noexcept
{
	constexpr auto row = []<std::size_t At>(std::integral_constant<std::size_t, At>) {
		auto& value = values<Fields>[Group * groupFields + At];
		if constexpr (At % 2 == 0)
			return ts::field(names.text[At], std::cref(value)).unit("V");
		else
			return ts::field(names.text[At], std::cref(value));
	};
	return ts::group(groupNames.text[Group], row(std::integral_constant<std::size_t, I>{})...);
}

template<std::size_t Fields, std::size_t... Group>
constexpr auto groups(std::index_sequence<Group...>) noexcept
{
	return ts::group("Device", rows<Fields, Group>(std::make_index_sequence<groupFields>{})...);
}

// Every Field, for a Model that whoever asks for the device declares.
template<std::size_t Fields>
constexpr auto fields() noexcept
{
	return groups<Fields>(std::make_index_sequence<Fields / groupFields>{});
}

struct Named {
	resource::telemetry::v3::IdentityFile identity;

	Named()
	{
		(void)identity.set("WIRE-0001", "Wire cost", "Telemetry wire cost", "check");
	}

	resource::FileEntry file() noexcept
	{
		return resource::file(ts::protocol::identity::path, identity);
	}

	template<class Server>
	Server serve() noexcept
	{
		return Server{file()};
	}
};

template<const auto& model>
struct Mapped : Named {
	static constexpr auto map = ts::modbus::map<model>();
	ts::modbus::Server<map> modbus;

	template<class Server>
	Server serve() noexcept
	{
		return Server{modbus, file()};
	}
};

template<std::size_t Bytes, bool modbusMap>
inline constexpr tcp::DeviceServerOptions options{.rxBytes = Bytes,
                                                  .txBytes = Bytes,
                                                  .files = 1,
                                                  .pushFields = groupFields,
                                                  .pushBytes = Bytes,
                                                  .modbus = modbusMap};

template<const auto& model, std::size_t Bytes>
std::unique_ptr<Device> make(bool modbusMap)
{
	if (modbusMap)
		return std::make_unique<Serving<model, options<Bytes, true>, Mapped<model>>>();
	return std::make_unique<Serving<model, options<Bytes, false>, Named>>();
}

template<const auto& model>
std::unique_ptr<Device> make(Line line, bool modbusMap)
{
	return line == Line::Serial ? make<model, serialBytes>(modbusMap)
	                            : make<model, tcpBytes>(modbusMap);
}
} // namespace wire_cost::opened
#endif
