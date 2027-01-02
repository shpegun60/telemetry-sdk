/*
 * MyDevice.hpp - the device of the image `measure`: values by the hundred, each of which
 * says its own place, and what it cost this processor to send them. README.md says how
 * it is used. Nothing here is an example for a device of your own: ../my_device is.
 *
 * All of it does not fit 64 KiB of flash, so there are two images. `scalars` has 300 values, each a
 * Field of its own, and sends them by itself as well. `blocks` (TELEMETRY_NUCLEO_MEASURE_BLOCKS 1)
 * has values in structs and in arrays, and the SDK's Modbus server over them. The meters are in both.
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MEASURE_DEVICE_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MEASURE_DEVICE_HPP
#pragma once
#include "main.h"
#include "Meter.hpp"
#include <integration/modbus/Server.hpp>
#include <resource/Resource.hpp>
#include <telemetry/Telemetry.hpp>
#include <array>
#include <cstddef>
#include <functional>
#include <utility>

#ifndef TELEMETRY_NUCLEO_MEASURE_BLOCKS
#define TELEMETRY_NUCLEO_MEASURE_BLOCKS 0
#endif

namespace my_device {
namespace ts = telemetry;
inline constexpr bool rtu = TELEMETRY_NUCLEO_MEASURE_BLOCKS != 0;

// What the loop of the example asks of every device; this one has no ADC.
struct AdcInput {
	static void readCalibration() noexcept
	{}

	static void beginAll() noexcept
	{}

	static void pollAll() noexcept
	{}
};

// ---- Values: 300 as Fields, 304 in structs of 16, 1,024 and 500 in an array ----
inline constexpr std::size_t groups = 6, groupFields = 50, scalarFields = groups * groupFields;
inline constexpr std::size_t blockCount = 19, blockMembers = 16;

struct Sixteen {
	float M0, M1, M2, M3, M4, M5, M6, M7, M8, M9, M10, M11, M12, M13, M14, M15;
};

static_assert(sizeof(Sixteen) == blockMembers * sizeof(float));

// What stands at this place, of the scalars, of the blocks one after the other and of an
// array alike: a value that arrives under another name is seen.
constexpr float valueAt(std::size_t place) noexcept
{
	return 1.0f + static_cast<float>(place) * 0.5f;
}

inline std::array<float, scalarFields> scalars{};
inline std::array<Sixteen, blockCount> blocks{};
inline std::array<float, 1024> wave{}; // 4 KiB: goes through no frame of a serial line
inline std::array<float, 500> part{};  // nearly all that one frame takes

inline void begin() noexcept
{
	const auto fill = [](auto& values) {
		for (std::size_t place = 0; place < values.size(); ++place)
			values[place] = valueAt(place);
	};
	fill(scalars);
	fill(wave);
	fill(part);
	for (std::size_t block = 0; block < blockCount; ++block) {
		std::array<float, blockMembers> members{};
		for (std::size_t member = 0; member < blockMembers; ++member)
			members[member] = valueAt(block * blockMembers + member);
		blocks[block] = std::bit_cast<Sixteen>(members);
	}
}

// ---- What the line is to speak next ----
enum class Speech : std::uint8_t {
	Telemetry,
	ModbusRtu
};

struct TalkRequest {
	Speech Which = Speech::Telemetry;
	std::uint32_t Baud = 115200;
	std::uint16_t Seconds = 60;
};

// To be written and read back, with nothing behind it.
inline float echo = 0;

// Taken by the loop once the answer to the Command is out.
inline TalkRequest wanted;
inline bool talkWanted = false;

// From the answer on, for so many seconds; then telemetry at 115,200 baud again, whatever
// happened. So nobody is left with a board that no program finds.
inline ts::CommandResult talk(const TalkRequest& request) noexcept
{
	if (request.Which > Speech::ModbusRtu || (request.Which == Speech::ModbusRtu && !rtu) ||
	    request.Baud < 9600 || request.Baud > 3'000'000 || request.Seconds < 1 ||
	    request.Seconds > 3600)
		return ts::CommandResult::InvalidValue;
	wanted = request;
	talkWanted = true;
	return ts::CommandResult::Executed;
}

// ---- Meters ----
template<measure::Meter measure::Meters::* Which>
inline measure::Cycles cyclesOf() noexcept
{
	return (measure::meters.*Which).cycles();
}

inline void holdMeters() noexcept
{
	measure::meters.counting = false;
}

inline std::uint32_t milliseconds() noexcept
{
	return HAL_GetTick();
}

inline std::uint32_t clockHz() noexcept
{
	return SystemCoreClock;
}

inline void poll(std::uint32_t) noexcept
{}

// ---- The list ----

// "V00" to "V49", "B00" to "B18", made by the compiler, for a Model borrows its names.
template<std::size_t Count>
struct Names {
	static_assert(Count <= 100);
	char text[Count][4]{};

	consteval explicit Names(char letter)
	{
		for (std::size_t i = 0; i < Count; ++i) {
			text[i][0] = letter;
			text[i][1] = static_cast<char>('0' + i / 10);
			text[i][2] = static_cast<char>('0' + i % 10);
		}
	}
};

inline constexpr Names<groupFields> scalarNames{'V'};
inline constexpr Names<blockCount> blockNames{'B'};

template<std::size_t Group, std::size_t... I>
constexpr auto scalarGroup(const char* name, std::index_sequence<I...>) noexcept
{
	return ts::group(
	    name, ts::field(scalarNames.text[I], std::cref(scalars[Group * groupFields + I]))...);
}

template<std::size_t... I>
constexpr auto blockGroup(std::index_sequence<I...>) noexcept
{
	return ts::group("blocks", ts::field(blockNames.text[I], std::cref(blocks[I]))...);
}

inline constexpr auto inGroup = std::make_index_sequence<groupFields>{};
inline constexpr auto blockRows = blockGroup(std::make_index_sequence<blockCount>{});
inline constexpr auto arrays =
    ts::group("arrays", ts::field("Wave", std::cref(wave)), ts::field("Part", std::cref(part)));
// clang-format off
inline constexpr auto meter = ts::group("meter",
	ts::field<&cyclesOf<&measure::Meters::take>>("Take"),
	ts::field<&cyclesOf<&measure::Meters::answer>>("Answer"),
	ts::field<&cyclesOf<&measure::Meters::push>>("Push"),
	ts::field<&cyclesOf<&measure::Meters::send>>("Send"),
	ts::field<&cyclesOf<&measure::Meters::turn>>("Turn"),
	ts::field<&cyclesOf<&measure::Meters::turnaround>>("Turnaround"),
	ts::field<&clockHz>("Clock").unit("Hz"),
	ts::field<&milliseconds>("Milliseconds").unit("ms"),
	ts::command<&measure::countAnew>("Reset"),
	ts::command<&holdMeters>("Hold"));
// clang-format on
inline constexpr auto line = ts::group("line", ts::field("Echo", echo), ts::command<&talk>("Talk"));

#if TELEMETRY_NUCLEO_MEASURE_BLOCKS
inline constexpr ts::Model model{blockRows, arrays, meter, line};
// Of the values alone: the blocks are the input registers 0 to 607, 300 values in a row.
inline constexpr auto modbusMap = ts::modbus::map<model>(ts::modbus::only("blocks", "arrays"));
inline ts::modbus::Server<modbusMap> modbus;
inline constexpr std::size_t pushFields = scalarFields;
inline constexpr std::size_t partBytes = sizeof(wave); // its elements are pushed one by one
#else
inline constexpr ts::Model model{scalarGroup<0>("s0", inGroup),
                                 scalarGroup<1>("s1", inGroup),
                                 scalarGroup<2>("s2", inGroup),
                                 scalarGroup<3>("s3", inGroup),
                                 scalarGroup<4>("s4", inGroup),
                                 scalarGroup<5>("s5", inGroup),
                                 meter,
                                 line};
inline constexpr std::size_t pushFields = scalarFields;
inline constexpr std::size_t partBytes = 0;
#endif
inline constexpr bool partOfModel = true; // the array of 4 KiB
inline constexpr std::array<resource::FileEntry, 0> files{};
} // namespace my_device
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MEASURE_DEVICE_HPP
