/*
 * @file Check.cpp
 * @brief The Modbus server over a Model's map, request by request: values, exceptions, calls.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * Every function code the server answers, on a Model with every kind of
 * Field: the registers of each value in both word orders, a read that starts
 * inside a value, a read over two Fields, a scaled value read and written, a
 * partial struct write (one getter, one setter, the other members kept), a
 * whole one (no getter), the exceptions of doc/ModbusMap.md's table, a write
 * over two Fields that stops at the one that refuses, Modbus TCP framing and
 * the unit id. Prints one line per check and a count; no network.
 */
#include "Bench.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <vector>

namespace {
int checks = 0, failures = 0;

void check(bool ok, const char* what)
{
	++checks;
	std::printf("modbus server %s %d: %s\n", ok ? "PASS" : "FAIL", checks, what);
	if (!ok)
		++failures;
}

using Bytes = std::vector<std::uint8_t>;

template<class S>
Bytes ask(S& server, std::initializer_list<int> request)
{
	std::vector<std::byte> pdu;
	for (const int b : request)
		pdu.push_back(std::byte(static_cast<std::uint8_t>(b)));
	std::array<std::byte, mb::maxPduBytes> reply{};
	const auto size = server.serve(pdu, reply);
	Bytes out;
	for (std::size_t i = 0; i < size; ++i)
		out.push_back(std::to_integer<std::uint8_t>(reply[i]));
	return out;
}

Bytes bytes(std::initializer_list<int> list)
{
	Bytes out;
	for (const int b : list)
		out.push_back(static_cast<std::uint8_t>(b));
	return out;
}

std::uint16_t word(const Bytes& reply, std::size_t index)
{
	return static_cast<std::uint16_t>((reply[2 + 2 * index] << 8) | reply[3 + 2 * index]);
}
} // namespace

int main()
{
	using namespace bench;
	mb::Server<plain> server;
	mb::Server<shaped> low;

	// FC 03: a struct's eight registers, one getter call.
	auto reply = ask(server, {3, 0x00, 0x02, 0x00, 0x08});
	check(
	    reply.size() == 18 && reply[0] == 3 && reply[1] == 16 && word(reply, 0) == 0x3fc0 &&
	        word(reply, 1) == 0 && word(reply, 2) == 0x1234 && word(reply, 3) == 1 &&
	        word(reply, 4) == 0xffff && word(reply, 5) == 0xfffe && word(reply, 6) == 0xfffd &&
	        word(reply, 7) == 0 && owner.reads == 1,
	    "FC03 reads adc/Config as gain (2), mode, enabled, offset (2), trim, armed with one getter call");
	reply = ask(server, {3, 0x00, 0x03, 0x00, 0x03});
	check(reply.size() == 8 && word(reply, 0) == 0 && word(reply, 1) == 0x1234 &&
	          word(reply, 2) == 1 && owner.reads == 2,
	      "FC03 may start inside a value: the float's low word, mode, enabled");
	reply = ask(server, {3, 0x00, 0x08, 0x00, 0x04});
	check(reply.size() == 10 && word(reply, 0) == 0xfffd && word(reply, 1) == 0 &&
	          word(reply, 2) == 1 && word(reply, 3) == 3 && owner.reads == 3,
	      "FC03 over two Fields: Config's trim and armed, then Taps[0] and Taps[1]");
	reply = ask(server, {3, 0x00, 0x0e, 0x00, 0x04});
	check(word(reply, 0) == 0x0102 && word(reply, 1) == 0x0304 && word(reply, 2) == 0x0506 &&
	          word(reply, 3) == 0x0708,
	      "FC03 reads a u64 high word first");
	reply = ask(low, {3, 0x00, 0x0d, 0x00, 0x04});
	check(word(reply, 0) == 0x0708 && word(reply, 1) == 0x0506 && word(reply, 2) == 0x0304 &&
	          word(reply, 3) == 0x0102,
	      "FC03 reads the same u64 low word first under wordOrder(LowWordFirst)");
	reply = ask(server, {3, 0x00, 0x12, 0x00, 0x03});
	check(word(reply, 0) == 1 && word(reply, 1) == 3 && word(reply, 2) == 0xffff,
	      "FC03 reads an enum as its code, a u8 as is and an s8 sign-extended");
	check(ask(server, {3, 0x00, 0x25, 0x00, 0x01}) == bytes({0x83, 2}),
	      "FC03 past the last register: exception 02");
	check(ask(server, {3, 0x00, 0x24, 0x00, 0x02}) == bytes({0x83, 2}),
	      "FC03 from a mapped register into nothing: exception 02");
	check(ask(server, {3, 0x00, 0x00, 0x00, 0x00}) == bytes({0x83, 3}) &&
	          ask(server, {3, 0x00, 0x00, 0x00, 0x7e}) == bytes({0x83, 3}) &&
	          ask(server, {3, 0x00, 0x00, 0x00}) == bytes({0x83, 3}),
	      "FC03 with a quantity of 0 or 126, or cut short: exception 03");
	check(ask(server, {3, 0xff, 0xff, 0x00, 0x02}) == bytes({0x83, 2}),
	      "FC03 past address 65535: exception 02");

	// FC 04, 01, 02.
	reply = ask(server, {4, 0x00, 0x00, 0x00, 0x06});
	const auto voltageBits = std::bit_cast<std::uint32_t>(voltage);
	const auto energyBits = std::bit_cast<std::uint64_t>(energy);
	check(reply.size() == 14 && word(reply, 0) == (voltageBits >> 16) &&
	          word(reply, 1) == (voltageBits & 0xffff) && word(reply, 2) == (energyBits >> 48) &&
	          word(reply, 5) == (energyBits & 0xffff),
	      "FC04 reads an f32 and an f64 as their IEEE 754 bits");
	check(ask(server, {1, 0x00, 0x00, 0x00, 0x01}) == bytes({1, 1, 0x00}),
	      "FC01 reads the coil power/Relay");
	check(ask(server, {2, 0x00, 0x00, 0x00, 0x01}) == bytes({2, 1, 0x01}),
	      "FC02 reads the discrete input power/Alarm");
	check(ask(server, {1, 0x00, 0x00, 0x00, 0x02}) == bytes({0x81, 2}),
	      "FC01 past the last coil: exception 02");
	check(ask(server, {1, 0x00, 0x00, 0x07, 0xd1}) == bytes({0x81, 3}),
	      "FC01 with 2001 bits: exception 03");

	// FC 06 and 16: partial and whole struct writes.
	owner.reads = owner.writes = 0;
	reply = ask(server, {6, 0x00, 0x04, 0x00, 0x42});
	check(reply == bytes({6, 0x00, 0x04, 0x00, 0x42}) && owner.config.mode == 0x42 &&
	          owner.config.gain == 1.5f && owner.config.offset == -2 && owner.reads == 1 &&
	          owner.writes == 1,
	      "FC06 writes Config.mode: one getter, one setter, the other members kept");
	check(ask(server, {6, 0x00, 0x02, 0x40, 0x00}) == bytes({0x86, 2}) && owner.writes == 1,
	      "FC06 over half of a float: exception 02, nothing written");
	owner.reads = 0;
	reply = ask(server, {16,   0x00, 0x02, 0x00, 0x08, 16,   0x40, 0x20, 0x00, 0x00, 0x00,
	                     0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x04, 0x00, 0x01});
	check(reply == bytes({16, 0x00, 0x02, 0x00, 0x08}) && owner.config.gain == 2.5f &&
	          owner.config.mode == 7 && !owner.config.enabled && owner.config.offset == 9 &&
	          owner.config.inner.trim == 4 && owner.config.inner.armed && owner.reads == 0 &&
	          owner.writes == 2,
	      "FC16 writes the whole Config with no getter call");
	check(ask(server, {16, 0x00, 0x05, 0x00, 0x01, 2, 0x00, 0x02}) == bytes({0x90, 3}) &&
	          !owner.config.enabled,
	      "FC16 of 2 into a bool member: exception 03");
	check(ask(server, {16, 0x00, 0x05, 0x00, 0x01, 3, 0x00, 0x02}) == bytes({0x90, 3}),
	      "FC16 whose byte count disagrees with its quantity: exception 03");
	check(ask(server, {6, 0x00, 0x13, 0x01, 0x2c}) == bytes({0x86, 3}) && level == 3,
	      "FC06 of 300 into a u8: exception 03");
	check(ask(server, {6, 0x00, 0x14, 0xff, 0x80}) == bytes({6, 0x00, 0x14, 0xff, 0x80}) &&
	          trimByte == -128,
	      "FC06 of 0xff80 into an s8 writes -128");
	check(ask(server, {6, 0x00, 0x14, 0x00, 0x80}) == bytes({0x86, 3}) && trimByte == -128,
	      "FC06 of 128 into an s8: exception 03");
	check(ask(server, {6, 0x00, 0x12, 0x00, 0x09}) == bytes({0x86, 3}) && state == State::Run,
	      "FC06 of a code the enum lacks: exception 03");
	check(ask(server, {16, 0x00, 0x15, 0x00, 0x08, 16, 0, 0, 0, 0, 0,
	                   0,  0,    0,    0,    0,    0,  0, 0, 0, 0, 0}) == bytes({0x90, 6}),
	      "FC16 to a Field whose setter answers Busy: exception 06");
	check(ask(server, {16, 0x00, 0x1d, 0x00, 0x08, 16, 0, 0, 0, 0, 0,
	                   0,  0,    0,    0,    0,    0,  0, 0, 0, 0, 0}) == bytes({0x90, 3}),
	      "FC16 to a Field whose setter answers InvalidValue: exception 03");
	const auto before = state;
	check(ask(server, {16, 0x00, 0x12, 0x00, 0x02, 4, 0x00, 0x02, 0x01, 0x2c}) ==
	              bytes({0x90, 3}) &&
	          state == State::Fault && before == State::Run,
	      "FC16 over two Fields is not atomic: State written, Level refused with exception 03");
	check(ask(server, {16, 0x00, 0x10, 0x00, 0x04, 8, 0, 0, 0, 0, 0, 0, 0, 0}) ==
	              bytes({0x90, 2}) &&
	          counter == 0x0102030405060708ull,
	      "FC16 over the last half of a u64 and into State: exception 02, nothing written");

	// FC 05 and 15.
	check(ask(server, {5, 0x00, 0x00, 0xff, 0x00}) == bytes({5, 0x00, 0x00, 0xff, 0x00}) && relay,
	      "FC05 0xff00 sets the coil");
	check(ask(server, {5, 0x00, 0x00, 0x12, 0x34}) == bytes({0x85, 3}) && relay,
	      "FC05 of 0x1234: exception 03");
	check(ask(server, {5, 0x00, 0x01, 0x00, 0x00}) == bytes({0x85, 2}),
	      "FC05 past the last coil: exception 02");
	check(ask(server, {15, 0x00, 0x00, 0x00, 0x01, 1, 0x00}) ==
	              bytes({15, 0x00, 0x00, 0x00, 0x01}) &&
	          !relay,
	      "FC15 clears the coil");
	check(ask(server, {15, 0x00, 0x00, 0x00, 0x01, 2, 0x00, 0x00}) == bytes({0x8f, 3}),
	      "FC15 whose byte count disagrees with its quantity: exception 03");

	// Scaled values: round(value / scale), saturated; written back x scale.
	// shaped: Current 0x0000 (1 register), Config 0x0001 (8), Taps 0x0009 (4), Counter 0x000d (4).
	reply = ask(low, {3, 0x00, 0x00, 0x00, 0x01});
	check(reply.size() == 4 && word(reply, 0) == 150, "Current x 0.01 reads 150");
	reply = ask(low, {3, 0x00, 0x09, 0x00, 0x04});
	check(reply.size() == 10 && word(reply, 0) == 2 && word(reply, 1) == 6 &&
	          word(reply, 2) == 0xfff6 && word(reply, 3) == 14,
	      "Taps x 0.5 read 2, 6, -10, 14");
	check(ask(low, {6, 0x00, 0x00, 0x00, 0xfa}) == bytes({6, 0x00, 0x00, 0x00, 0xfa}) &&
	          current == 2.5f,
	      "a written 250 sets Current to 2.5");
	check(ask(low, {6, 0x00, 0x0a, 0xff, 0xf8}) == bytes({6, 0x00, 0x0a, 0xff, 0xf8}) &&
	          taps[1] == -4,
	      "a written -8 sets Taps[1] to -4");
	current = -1.0f;
	check(word(ask(low, {3, 0x00, 0x00, 0x00, 0x01}), 0) == 0,
	      "a negative Current saturates to 0 as UInt16");
	current = std::numeric_limits<float>::quiet_NaN();
	check(word(ask(low, {3, 0x00, 0x00, 0x00, 0x01}), 0) == 0xffff,
	      "NaN reads as the unsigned maximum");
	current = 1.5f;

	// Other function codes, serving off.
	check(ask(server, {0x2b, 0x0e, 0x01, 0x00}) == bytes({0xab, 1}),
	      "an unserved function code: exception 01");
	server.serve(false);
	check(ask(server, {3, 0x00, 0x02, 0x00, 0x01}).empty() && !server.serving(),
	      "serve(false) answers nothing");
	server.serve(true);

	// Modbus TCP: the MBAP header, the transaction id, the unit id.
	const auto tcp = [&](auto& s, std::initializer_list<int> request) {
		std::vector<std::byte> adu;
		for (const int b : request)
			adu.push_back(std::byte(static_cast<std::uint8_t>(b)));
		std::array<std::byte, mb::maxTcpBytes> buffer{};
		Bytes out;
		for (const auto b : s.serveTcp(adu, buffer))
			out.push_back(std::to_integer<std::uint8_t>(b));
		return out;
	};
	check(tcp(server, {0x12, 0x34, 0, 0, 0, 6, 1, 3, 0x00, 0x12, 0x00, 0x01}) ==
	          bytes({0x12, 0x34, 0, 0, 0, 5, 1, 3, 2, 0x00, 0x02}),
	      "serveTcp echoes the transaction and unit ids with the reply's length");
	check(tcp(server, {0x12, 0x34, 0, 1, 0, 6, 1, 3, 0x00, 0x12, 0x00, 0x01}).empty() &&
	          tcp(server, {0x12, 0x34, 0, 0, 0, 7, 1, 3, 0x00, 0x12, 0x00, 0x01}).empty(),
	      "serveTcp answers nothing to a protocol id other than 0 or a wrong length");
	check(tcp(low, {0, 1, 0, 0, 0, 6, 7, 3, 0x00, 0x00, 0x00, 0x01}).size() == 11 &&
	          tcp(low, {0, 1, 0, 0, 0, 6, 1, 3, 0x00, 0x00, 0x00, 0x01}).empty(),
	      "unit(7) answers unit id 7 and not 1");
	low.setUnit(0);
	check(tcp(low, {0, 1, 0, 0, 0, 6, 1, 3, 0x00, 0x00, 0x00, 0x01}).size() == 11 &&
	          low.unit() == 0,
	      "setUnit(0) answers any unit id");

	std::printf("modbus server checks=%d failures=%d\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
