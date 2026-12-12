/*
 * @file Host.cpp
 * @brief The bench Model's Modbus server behind a pipe: one Modbus TCP ADU in, its reply out.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * run.py opens a real TCP port and relays every ADU a master sends to this
 * program and its reply back, so the SDK needs no socket code to be checked
 * against a reference master. On standard input: a big-endian u16 length and
 * that many ADU bytes; on standard output: a u16 length and the reply (0 for
 * none). The first argument picks the map: "plain" or "shaped"; a second,
 * "rtu", takes RTU frames (address, PDU, CRC-16) in place of TCP ADUs
 * (MB-1e). Both servers answer function code 43/14 from one identity. A
 * length of 0 ends it.
 */
#include "Bench.hpp"
#include <integration/telemetry/v3/IdentityFile.hpp>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {
resource::telemetry::v3::IdentityFile identity;

template<class S>
int run(S& server, bool rtu)
{
	identity.set("bench-0001", "Bench A", "PA-3", "1.4.2");
	server.setIdentity(identity);
	std::array<std::byte, (mb::maxTcpBytes > mb::maxRtuBytes ? mb::maxTcpBytes : mb::maxRtuBytes)>
	    request{}, reply{};
	for (;;) {
		unsigned char header[2];
		if (std::fread(header, 1, 2, stdin) != 2)
			return 0;
		const std::size_t size = (std::size_t{header[0]} << 8) | header[1];
		if (size == 0)
			return 0;
		if (size > request.size() || std::fread(request.data(), 1, size, stdin) != size)
			return 1;
		const std::span<const std::byte> in(request.data(), size);
		const auto out = rtu ? server.serveRtu(in, reply) : server.serveTcp(in, reply);
		const unsigned char length[2] = {static_cast<unsigned char>(out.size() >> 8),
		                                 static_cast<unsigned char>(out.size())};
		std::fwrite(length, 1, 2, stdout);
		if (!out.empty())
			std::fwrite(out.data(), 1, out.size(), stdout);
		std::fflush(stdout);
	}
}
} // namespace

int main(int argc, char** argv)
{
#ifdef _WIN32
	_setmode(_fileno(stdin), _O_BINARY);
	_setmode(_fileno(stdout), _O_BINARY);
#endif
	const bool rtu = argc > 2 && std::strcmp(argv[2], "rtu") == 0;
	if (argc > 1 && std::strcmp(argv[1], "shaped") == 0) {
		static mb::Server<bench::shaped> server;
		return run(server, rtu);
	}
	static mb::Server<bench::plain> server;
	return run(server, rtu);
}
