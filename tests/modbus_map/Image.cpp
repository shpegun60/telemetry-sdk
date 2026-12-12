/*
 * @file Image.cpp
 * @brief A firmware image for modbus_map.py: a Model's Modbus map behind its TMBR marker and its packed descriptor.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * Built by run.py in variants of one Model (VARIANT: 1 the first, 2 a Field
 * added in the middle, 3 a Field removed, 4 the first with a Command and a
 * Service - MB-1d) and, with -I to a folder holding
 * telemetry_modbus_lock.hpp, under that lock - as a firmware is built. The
 * executable is the image modbus_map.py reads. Run, it also stands in for the
 * device:
 *
 *   image files <dir>   writes <dir>/modbus.bin and <dir>/descriptor.bin
 *   image host          serves Modbus TCP ADUs on a pipe, as tests/modbus_server's Host.cpp
 *   image               prints its runs, one per line: table, address, count,
 *                       packed id, origin, part, category
 *
 * WRONG_DESCRIPTOR embeds another Model's descriptor instead of its own, for
 * the refusal of an image whose descriptor is not the run table's; TWO_TABLES
 * links a second server of another map, for the refusal of two run tables.
 */
#include <telemetry/Telemetry.hpp>
#include <integration/modbus/Server.hpp>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#ifndef VARIANT
#define VARIANT 1
#endif

namespace ts = telemetry;
namespace mb = telemetry::modbus;

namespace bench {
enum class State : std::uint16_t {
	Idle,
	Run
};

struct Config {
	float gain = 1.5f;
	std::uint16_t mode = 2;
};

inline float voltage = 230.0f;
inline float current = 1.5f;
inline double energy = 0.25;
inline Config config{};
inline std::uint8_t level = 3;
inline State state = State::Run;
inline std::int32_t extra = -7;

struct MulRequest {
	std::int32_t value = 0;
	std::uint16_t factor = 1;
};

struct MulReply {
	std::int32_t result = 0;
};

struct Calls {
	unsigned resets = 0, muls = 0;

	ts::CommandResult reset() noexcept
	{
		++resets;
		return ts::CommandResult::Executed;
	}

	ts::ServiceResult<MulReply> mul(const MulRequest& request) noexcept
	{
		++muls;
		return ts::ServiceResult<MulReply>::success({request.value * request.factor});
	}
};

inline Calls calls{};

inline constexpr auto metrology =
#if VARIANT == 3
    ts::group("metrology", ts::field("Voltage", std::cref(voltage)), ts::field("Current", current));
#else
    ts::group("metrology", ts::field("Voltage", std::cref(voltage)), ts::field("Current", current),
              ts::field("Energy", std::cref(energy)));
#endif
inline constexpr ts::Model model{
    ts::group("power", metrology),
#if VARIANT == 2
    ts::group("adc", ts::field("Config", config), ts::field("Extra", extra),
              ts::field("Level", level), ts::field("State", state))
#elif VARIANT == 4
    ts::group("adc", ts::field("Config", config), ts::field("Level", level),
              ts::field("State", state)),
    ts::group("control", ts::command<&Calls::reset>("Reset", calls),
              ts::service<&Calls::mul>("Mul", calls))
#else
        ts::group("adc", ts::field("Config", config), ts::field("Level", level),
                  ts::field("State", state))
#endif
};
inline constexpr auto modbusMap = mb::map<model>();
inline constexpr auto readOnlyMap = mb::map<model>(mb::readOnly());

#ifdef WRONG_DESCRIPTOR
inline constexpr ts::Model other{ts::group("other", ts::field("Level", level))};
inline constexpr ts::descriptor::Descriptor descriptor{other};
#else
inline constexpr ts::descriptor::Descriptor descriptor{model};
#endif
inline constexpr auto packed = ts::descriptor::packDescriptor<descriptor>();
} // namespace bench

namespace {
mb::Server<bench::modbusMap> server;

int host()
{
	std::array<std::byte, mb::maxTcpBytes> request{}, reply{};
	for (;;) {
		unsigned char header[2];
		if (std::fread(header, 1, 2, stdin) != 2)
			return 0;
		const std::size_t size = (std::size_t{header[0]} << 8) | header[1];
		if (size == 0)
			return 0;
		if (size > request.size() || std::fread(request.data(), 1, size, stdin) != size)
			return 1;
		const auto out = server.serveTcp(std::span<const std::byte>(request.data(), size), reply);
		const unsigned char length[2] = {static_cast<unsigned char>(out.size() >> 8),
		                                 static_cast<unsigned char>(out.size())};
		std::fwrite(length, 1, 2, stdout);
		if (!out.empty())
			std::fwrite(out.data(), 1, out.size(), stdout);
		std::fflush(stdout);
	}
}

bool write(const std::string& path, const void* data, std::size_t size)
{
	std::FILE* file = std::fopen(path.c_str(), "wb");
	if (file == nullptr)
		return false;
	const bool ok = std::fwrite(data, 1, size, file) == size;
	return std::fclose(file) == 0 && ok;
}

int files(const std::string& folder)
{
	std::array<std::byte, 64 * 1024> bytes{};
	resource::Cursor cursor = 0;
	std::size_t size = 0;
	for (;;) {
		const auto read = server.file().read(cursor, std::span<std::byte>(bytes).subspan(size));
		if (read.status != resource::Status::Ok)
			return 1;
		size += read.written;
		cursor = read.next;
		if (read.eof)
			break;
	}
	return write(folder + "/modbus.bin", bytes.data(), size) &&
	               write(folder + "/descriptor.bin", bench::packed.data(), bench::packed.size())
	           ? 0
	           : 1;
}
} // namespace

int main(int argc, char** argv)
{
#ifdef _WIN32
	_setmode(_fileno(stdin), _O_BINARY);
	_setmode(_fileno(stdout), _O_BINARY);
#endif
	// The run table and the descriptor stay in the image whatever is asked.
	std::array<std::byte, mb::maxPduBytes> reply{};
	const std::array<std::byte, 1> nothing{};
	(void)server.serve(std::span<const std::byte>(nothing.data(), 0), reply);
	volatile const auto* descriptor = bench::packed.data();
	(void)descriptor;
#ifdef TWO_TABLES
	static mb::Server<bench::readOnlyMap> second;
	(void)second.serve(std::span<const std::byte>(nothing.data(), 0), reply);
#endif
	if (argc > 2 && std::strcmp(argv[1], "files") == 0)
		return files(argv[2]);
	if (argc > 1 && std::strcmp(argv[1], "host") == 0)
		return host();
	for (const auto& run : bench::modbusMap.runs())
		std::printf("%u 0x%04x %u %08x %u %u %u\n", unsigned(run.table), unsigned(run.address),
		            unsigned(run.count), unsigned(run.id), unsigned(run.origin), unsigned(run.part),
		            unsigned(run.category));
	return 0;
}
