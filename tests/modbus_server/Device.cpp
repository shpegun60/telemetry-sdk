/*
 * @file Device.cpp
 * @brief A DeviceServer with .modbus lists /telemetry/modbus.bin; run.py reads it back.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * Builds the bench Model's DeviceServer twice - with .modbus = true and the
 * plain map's Server, and without - and prints each one's file table. The
 * modbus.bin found in the first is read through the table, in pieces, and
 * written to the path given as the first argument, for run.py's own parser
 * and its check of every entry over TCP. Built with TELEMETRY_MODBUS=0 (as
 * off), .modbus must be accepted and list nothing.
 */
#include "Bench.hpp"
#include <integration/tcp/DeviceServer.hpp>
#include <array>
#include <cstdio>
#include <string_view>
#include <vector>

namespace {
namespace tcp = telemetry::integration::tcp;

inline mb::Server<bench::plain> modbus;
inline tcp::DeviceServer<bench::model, {.modbus = true}> withModbus{modbus};
inline tcp::DeviceServer<bench::model> without{};

template<class Device>
int list(const char* name, Device& device)
{
	int found = -1, index = 0;
	std::printf("%s:", name);
	for (const auto file : device.files()) {
		std::printf(" %.*s", int(file.path().size()), file.path().data());
		if (file.path() == std::string_view{"/telemetry/modbus.bin"})
			found = index;
		++index;
	}
	std::printf("\n");
	return found;
}
} // namespace

int main(int argc, char** argv)
{
	const bool fault = withModbus.fault() != tcp::DeviceServerFault::None ||
	                   without.fault() != tcp::DeviceServerFault::None;
	const auto at = list("with .modbus", withModbus);
	const auto none = list("without", without);
	if (fault || none != -1)
		return 1;
	if (!mb::enabled) {
		// Off: an empty map, a Server that answers nothing, an empty file.
		std::array<std::byte, mb::maxPduBytes> reply{};
		const std::array<std::byte, 5> request{std::byte{3}, std::byte{0}, std::byte{0},
		                                       std::byte{0}, std::byte{1}};
		const bool quiet = bench::plain.count == 0 && modbus.serve(request, reply) == 0 &&
		                   modbus.file().size() == 0;
		std::printf("off: %s\n", quiet ? "an empty map, no reply, an empty file" : "FAILED");
		return at == -1 && quiet ? 0 : 1;
	}
	if (at != 4 || argc < 2)
		return 1;
	const auto file = withModbus.files()[static_cast<resource::FileIndex>(at)];
	std::vector<std::byte> bytes;
	std::array<std::byte, 50> piece{};
	for (resource::Cursor cursor = 0;;) {
		const auto result = file.read(cursor, piece);
		if (result.status != resource::Status::Ok)
			return 1;
		bytes.insert(bytes.end(), piece.begin(), piece.begin() + result.written);
		cursor = result.next;
		if (result.eof)
			break;
	}
	if (bytes.size() != file.stat().size)
		return 1;
	std::FILE* out = std::fopen(argv[1], "wb");
	if (out == nullptr || std::fwrite(bytes.data(), 1, bytes.size(), out) != bytes.size())
		return 1;
	std::fclose(out);
	std::printf("modbus.bin: %zu bytes, the fifth file\n", bytes.size());
	return 0;
}
