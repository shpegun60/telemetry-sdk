/*
 * @file Host.cpp
 * @brief The bench Model's Modbus server behind a pipe: one Modbus TCP ADU in, its reply out.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * run.py opens a real TCP port and relays every ADU a master sends to this
 * program and its reply back, so the SDK needs no socket code to be checked
 * against a reference master. On standard input: a big-endian u16 length and
 * that many ADU bytes; on standard output: a u16 length and the reply (0 for
 * none). The first argument picks the map: "plain" or "shaped". A length of
 * 0 ends it.
 */
#include "Bench.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {
template<class S>
int run(S& server)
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
} // namespace

int main(int argc, char** argv)
{
#ifdef _WIN32
	_setmode(_fileno(stdin), _O_BINARY);
	_setmode(_fileno(stdout), _O_BINARY);
#endif
	if (argc > 1 && std::strcmp(argv[1], "shaped") == 0) {
		static mb::Server<bench::shaped> server;
		return run(server);
	}
	static mb::Server<bench::plain> server;
	return run(server);
}
