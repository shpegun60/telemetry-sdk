/*
 * @file Arm.cpp
 * @brief The bench Model's Modbus server and modbus.bin as a Cortex-M7 object, for size and heap.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * run.py --arm-cxx compiles this at -Os for Cortex-M7 and reads the object:
 * no reference to malloc, free or operator new may appear, and the sizes of
 * the server's code and of the map in flash are printed. Nothing runs.
 */
#include "Bench.hpp"
#include <cstddef>
#include <span>

namespace {
mb::Server<bench::plain> modbus;
mb::Server<bench::callMap> calling; // Commands and Services (MB-1d)
} // namespace

// One Modbus TCP ADU in, its reply out: what an application's port 502 calls.
std::size_t armServeTcp(const std::byte* request, std::size_t size, std::byte* reply) noexcept
{
	const auto out = modbus.serveTcp(std::span<const std::byte>(request, size),
	                                 std::span<std::byte>(reply, mb::maxTcpBytes));
	return out.size();
}

// One request PDU to the map of Commands and Services: a call runs in it.
std::size_t armServeCall(const std::byte* request, std::size_t size, std::byte* reply) noexcept
{
	return calling.serve(std::span<const std::byte>(request, size),
	                     std::span<std::byte>(reply, mb::maxPduBytes));
}

// One Modbus RTU frame in, its reply out: what an application's UART calls (MB-1e).
std::size_t armServeRtu(const std::byte* frame, std::size_t size, std::byte* reply) noexcept
{
	return modbus
	    .serveRtu(std::span<const std::byte>(frame, size),
	              std::span<std::byte>(reply, mb::maxRtuBytes))
	    .size();
}

// A read of modbus.bin, as DeviceServer's file table makes one.
std::uint32_t armReadMap(std::uint64_t cursor, std::byte* output, std::size_t size) noexcept
{
	return modbus.file().read(cursor, std::span<std::byte>(output, size)).written;
}
