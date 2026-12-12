/*
 * @file Producer.cpp
 * @brief Modbus maps of one Model, printed run by run for run.py to compare.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * A group-tree Model with every kind of Field Modbus carries - numbers of each
 * width, an enum, a bool, a struct with a bool and a nested struct inside, an
 * array, read-only and writable - and four maps of it: automatic; with a scope,
 * pins, a scale, the word order and a unit; read-only; read-only values as
 * holding registers. Each map is computed at compile time; the program prints
 * its runs in table and address order with the Field's path, so run.py holds
 * the layout to the one doc/ModbusMap.md describes.
 */
#include <telemetry/Telemetry.hpp>
#include <telemetry/modbus/Map.hpp>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

namespace ts = telemetry;
namespace mb = telemetry::modbus;

namespace bench {
enum class State : std::uint16_t {
	Idle,
	Run,
	Fault
};

struct Inner {
	std::int16_t trim = 0;
	bool armed = false;
};

struct Config {
	float gain = 1.0f;
	std::uint16_t mode = 0;
	bool enabled = true;
	std::int32_t offset = 0;
	Inner inner{};
};

inline Config config{};
inline float voltage = 230.0f;
inline float current = 1.5f;
inline double energy = 0.0;
inline bool relay = false;
inline bool alarm = false;
inline std::array<std::int16_t, 4> taps{};
inline std::uint64_t counter = 0;
inline State state = State::Idle;
inline std::uint8_t level = 3;
inline std::int8_t tiny = -1;
} // namespace bench

namespace bench {
inline constexpr ts::Model model{
    ts::group("power",
              ts::group("metrology", ts::field("Voltage", std::cref(voltage)),
                        ts::field("Current", std::cref(current)),
                        ts::field("Energy", std::cref(energy))),
              ts::field("Relay", relay), ts::field("Alarm", std::cref(alarm))),
    ts::group("adc", ts::field("Config", config), ts::field("Taps", taps),
              ts::field("Counter", counter), ts::field("State", state), ts::field("Level", level),
              ts::field("Tiny", std::cref(tiny)))};

inline constexpr auto automatic = mb::map<model>();
inline constexpr auto shaped = mb::map<model>(
    mb::only("power", "adc/Config", "adc/Taps"), mb::except("power/metrology/Energy"),
    mb::pin("power/metrology/Voltage", 0x3000), mb::pin("adc/Taps", 0x0010),
    mb::scaled("power/metrology/Current", 0.01, mb::UInt16), mb::wordOrder(mb::LowWordFirst),
    mb::unit(7));
inline constexpr auto readOnly = mb::map<model>(mb::readOnly());
inline constexpr auto asHolding = mb::map<model>(mb::readOnlyAsHolding());
// The lock (MB-1b): Config and Energy keep their locked addresses; Taps grew
// from 2 to 4 registers, so it takes a new address and its old line stays a
// hole; a retired line keeps 0x0200-0x0202 free, so the automatic values come
// after it; Voltage's pin wins over its line, which stays a hole too.
inline constexpr mb::LockEntry lockLines[] = {
    {"power/metrology/Energy", mb::Input, 0x0000, 4},
    {"power/metrology/Voltage", mb::Input, 0x0010, 2},
    {"adc/Taps", mb::Holding, 0x0008, 2},
    {"adc/Config", mb::Holding, 0x0100, 8},
    {"adc/Gone", mb::Holding, 0x0200, 3, mb::retired},
};
inline constexpr auto locked =
    mb::map<model>(mb::lock(lockLines), mb::pin("power/metrology/Voltage", 0x3000));
inline constexpr auto unlocked = mb::map<model>(mb::noLock());
} // namespace bench

namespace {
std::string pathOf(telemetry::PackedId id)
{
	const auto view = bench::model.view();
	const auto group = id >> 16, entry = id & 0xffffu;
	std::string path = view.fields.catalogs()[entry < 0x10000 ? group : 0].entries[entry].name;
	using M = std::remove_cvref_t<decltype(bench::model)>;
	for (auto g = group; g != M::noParent; g = M::groupParents[g])
		path = std::string(view.fields.catalogs()[g].name) + "/" + path;
	return path;
}

const char* tableName(mb::Table table)
{
	switch (table) {
		case mb::Table::Coil:
			return "coil";
		case mb::Table::DiscreteInput:
			return "discrete";
		case mb::Table::Input:
			return "input";
		case mb::Table::Holding:
			return "holding";
	}
	return "?";
}

const char* originName(mb::Origin origin)
{
	return origin == mb::Origin::Pin ? "pin" : origin == mb::Origin::Lock ? "lock" : "auto";
}

template<class Map>
void print(const char* name, const Map& map)
{
	std::printf("map %s words=%u unit=%u largest=%u runs=%u\n", name, unsigned(map.words),
	            unsigned(map.unitId), unsigned(map.largestField), unsigned(map.count));
	for (const auto& run : map.runs())
		std::printf("  %s 0x%04x %u %s %s %s served=%u scale=%g\n", tableName(run.table),
		            unsigned(run.address), unsigned(run.count), pathOf(run.id).c_str(),
		            run.writable() ? "rw" : "r", originName(run.origin), unsigned(run.served),
		            run.scale);
}

template<class Map>
bool lookups(const Map& map)
{
	// Every address of every run finds its run; the first address past one
	// finds the next run of the table, or nothing.
	for (const auto& run : map.runs()) {
		for (std::uint32_t a = run.address; a < run.end(); ++a)
			if (map.find(run.table, a) != &run)
				return false;
		const auto* after = map.find(run.table, run.end());
		if (after != nullptr && after->address != run.end())
			return false;
	}
	return map.find(mb::Table::Holding, 0xffff) == nullptr ||
	       map.find(mb::Table::Holding, 0xffff)->end() == 0x10000;
}
} // namespace

int main()
{
	print("automatic", bench::automatic);
	print("shaped", bench::shaped);
	print("readOnly", bench::readOnly);
	print("asHolding", bench::asHolding);
	print("locked", bench::locked);
	print("unlocked", bench::unlocked);
	const bool found = lookups(bench::automatic) && lookups(bench::shaped) &&
	                   lookups(bench::readOnly) && lookups(bench::asHolding) &&
	                   lookups(bench::locked) && lookups(bench::unlocked);
	std::printf("lookups %s\n", found ? "ok" : "FAILED");
	return found ? 0 : 1;
}
