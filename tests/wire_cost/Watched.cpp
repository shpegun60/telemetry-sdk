// The device of the Watchlist, of the single requests and of the files. MIT.
#include "Devices.hpp"

#include <resource/BytesFile.hpp>
#include <telemetry/Telemetry.hpp>
#include <algorithm>
#include <bit>

namespace wire_cost {
namespace {
namespace ts = telemetry;
using namespace watched;

struct Sixteen {
	float M0, M1, M2, M3, M4, M5, M6, M7, M8, M9, M10, M11, M12, M13, M14, M15;
};

static_assert(sizeof(Sixteen) == members * sizeof(float));

constexpr auto made = [] {
	std::array<float, scalars> result{};
	for (std::size_t i = 0; i < scalars; ++i)
		result[i] = value(i);
	return result;
}();
std::array<float, scalars> values = made;
// A value of these, too, says its place.
constexpr auto madeBlocks = [] {
	std::array<Sixteen, structs> result{};
	for (std::size_t i = 0; i < structs; ++i) {
		std::array<float, members> each{};
		for (std::size_t k = 0; k < members; ++k)
			each[k] = value(i * members + k);
		result[i] = std::bit_cast<Sixteen>(each);
	}
	return result;
}();
constexpr auto madeWave = [] {
	std::array<float, elements> result{};
	for (std::size_t i = 0; i < elements; ++i)
		result[i] = value(i);
	return result;
}();
std::array<Sixteen, structs> blocks = madeBlocks;
std::array<float, elements> wave = madeWave;
std::array<float, steps> targets{};
float setpoint = 0;
unsigned starts = 0;

constexpr Names<groupFields> names{"Value"};
constexpr Names<structs> blockNames{"Block"};
constexpr Names<steps> stepNames{"Level"};

template<std::size_t Group, std::size_t... I>
constexpr auto rows(const char* name, std::index_sequence<I...>) noexcept
{
	return ts::group(name, ts::field(names.text[I], std::cref(values[Group * groupFields + I]))...);
}

template<std::size_t... I>
constexpr auto blockRows(std::index_sequence<I...>) noexcept
{
	return ts::group("Blocks", ts::field(blockNames.text[I], std::cref(blocks[I]))...);
}

template<std::size_t... I>
constexpr auto stepRows(std::index_sequence<I...>) noexcept
{
	return ts::group("Steps", ts::field(stepNames.text[I], targets[I])...);
}

constexpr auto each = std::make_index_sequence<groupFields>{};
constexpr ts::Model model{
    rows<0>("Group0", each),
    rows<1>("Group1", each),
    rows<2>("Group2", each),
    rows<3>("Group3", each),
    rows<4>("Group4", each),
    rows<5>("Group5", each),
    blockRows(std::make_index_sequence<structs>{}),
    ts::group("Scope", ts::field("Wave", std::cref(wave))),
    stepRows(std::make_index_sequence<steps>{}),
    ts::group("Motor", ts::field("Setpoint", setpoint), ts::command("Start", []() noexcept {
	              ++starts;
              }))};

// A file to write into, kept in memory.
struct Written {
	std::array<std::byte, fileBytes> bytes{};

	resource::FileSize size() const noexcept
	{
		return resource::FileSize(bytes.size());
	}

	resource::WriteResult write(resource::Cursor cursor, resource::Input piece, bool final) noexcept
	{
		if (cursor > bytes.size() || piece.size() > bytes.size() - std::size_t(cursor))
			return {resource::Status::InvalidCursor, cursor};
		std::copy(piece.begin(), piece.end(), bytes.begin() + std::ptrdiff_t(cursor));
		const auto next = cursor + piece.size();
		return {resource::Status::Ok, next, std::uint32_t(piece.size()),
		        final && next == bytes.size()};
	}
};

// The bytes of a record: none of them in an order that a line would like or not.
std::array<std::byte, fileBytes> recorded() noexcept
{
	std::array<std::byte, fileBytes> result{};
	std::uint32_t state = 1;
	for (auto& byte : result) {
		state = state * 1664525u + 1013904223u;
		byte = std::byte(state >> 24);
	}
	return result;
}

struct Files {
	std::array<std::byte, fileBytes> bytes = recorded();
	resource::BytesFile record{bytes};
	Written config;

	template<class Server>
	Server serve() noexcept
	{
		return Server{resource::file(readFile, record), resource::file(writeFile, config)};
	}
};

// The array of 4 KiB goes through no frame of the serial line: part of the Model. Its
// elements can be pushed, each cut from a buffer of its own.
constexpr tcp::DeviceServerOptions onSerial{.rxBytes = serialBytes,
                                            .txBytes = serialBytes,
                                            .files = 2,
                                            .pushFields = scalars,
                                            .pushBytes = serialBytes,
                                            .partOfModel = true,
                                            .partBytes = elements * sizeof(float)};
constexpr tcp::DeviceServerOptions onTcp{.rxBytes = tcpBytes,
                                         .txBytes = tcpBytes,
                                         .files = 2,
                                         .pushFields = scalars,
                                         .pushBytes = tcpBytes};
} // namespace

std::unique_ptr<Device> makeWatched(Line line)
{
	if (line == Line::Serial)
		return std::make_unique<Serving<model, onSerial, Files>>();
	return std::make_unique<Serving<model, onTcp, Files>>();
}
} // namespace wire_cost
