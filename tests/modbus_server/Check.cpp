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
#include <integration/telemetry/v3/IdentityFile.hpp>
#include <wire/ModbusMapWire.hpp>
#include <string>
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
	// The device's own ranges (VL-1), held before the setter runs.
	check(plain.rangeCount == 2, "the map holds the Model's two ranges, a member's and a Field's");
	owner.writes = 0;
	check(ask(server, {6, 0x00, 0x04, 0x00, 0xc8}) == bytes({0x86, 3}) && owner.config.mode == 7 &&
	          owner.writes == 0,
	      "FC06 of 200 into Config.mode, range 0 to 100: exception 03, the setter not called");
	check(ask(server, {6, 0x00, 0x13, 0x00, 0x3c}) == bytes({0x86, 3}) && level == 3,
	      "FC06 of 60 into Level, range 0 to 50: exception 03");
	check(ask(server, {6, 0x00, 0x13, 0x00, 0x32}) == bytes({6, 0x00, 0x13, 0x00, 0x32}) &&
	          level == 50,
	      "FC06 of 50 into Level, its high bound, is written");
	level = 3;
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
	check(ask(server, {0x08, 0x00, 0x00, 0x00, 0x00}) == bytes({0x88, 1}),
	      "an unserved function code (08, diagnostics): exception 01");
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

	// modbus.bin: the map as a host reads it, read in pieces of 7 bytes.
	const auto readAll = [](auto& file) {
		Bytes out;
		std::array<std::byte, 7> piece{};
		resource::Cursor cursor = 0;
		for (;;) {
			const auto result = file.read(cursor, piece);
			if (result.status != resource::Status::Ok)
				return Bytes{};
			for (std::uint32_t i = 0; i < result.written; ++i)
				out.push_back(std::to_integer<std::uint8_t>(piece[i]));
			cursor = result.next;
			if (result.eof)
				return out;
		}
	};
	const auto u16 = [](const Bytes& b, std::size_t at) {
		return unsigned(b[at] | (b[at + 1] << 8));
	};
	const auto u32 = [](const Bytes& b, std::size_t at) {
		return std::uint32_t(b[at]) | (std::uint32_t(b[at + 1]) << 8) |
		       (std::uint32_t(b[at + 2]) << 16) | (std::uint32_t(b[at + 3]) << 24);
	};
	const auto u64 = [&](const Bytes& b, std::size_t at) {
		return std::uint64_t(u32(b, at)) | (std::uint64_t(u32(b, at + 4)) << 32);
	};
	server.setTcpPort(502);
	const auto file = readAll(server.file());
	const auto entries = plain.values;
	check(file.size() == 32 + 32 * entries && server.file().size() == file.size() && entries == 31,
	      "modbus.bin holds a 32-byte header and one 32-byte entry for each of the 31 values");
	check(file.size() >= 32 && file[0] == 'T' && file[1] == 'M' && file[2] == 'B' &&
	          file[3] == '1' && file[4] == 2 && file[5] == 0 && file[6] == 0 && file[7] == 0 &&
	          u16(file, 8) == 502 && u16(file, 10) == 0 && u32(file, 12) == entries,
	      "the header: TMB1, version 2, high word first, any unit, port 502, the entry count");
	static constexpr auto descriptor = ts::descriptor::Descriptor{model};
	check(file.size() >= 32 && u64(file, 16) == descriptor.fingerprint() &&
	          plain.fingerprint == descriptor.fingerprint(),
	      "the header names the fingerprint of the descriptor a DeviceServer serves");
	std::uint64_t hash = ts::descriptor::fingerprintBasis;
	bool sorted = true;
	bool fields = true;
	for (std::size_t e = 0; e < entries && file.size() == 32 + 32 * entries; ++e) {
		const auto at = 32 + 32 * e;
		for (std::size_t b = 0; b < 32; ++b)
			if (b != 15) {
				hash ^= file[at + b];
				hash *= ts::descriptor::fingerprintPrime;
			}
		fields = fields && file[at + 24] == 1 && file[at + 25] == 0;
		for (std::size_t b = 26; b < 32; ++b)
			fields = fields && file[at + b] == 0;
		if (e > 0) {
			const auto before = at - 32;
			sorted = sorted && (file[before] < file[at] ||
			                    (file[before] == file[at] &&
			                     u16(file, before + 2) + file[before + 1] <= u16(file, at + 2)));
		}
	}
	check(file.size() >= 32 && u64(file, 24) == hash && plain.hash == hash,
	      "the map hash is the FNV-1a-64 of every entry byte but the origin");
	check(sorted, "the entries are sorted by table, then address, and no two of one table overlap");
	check(fields, "every entry of a map of Fields: category 1, part 0, six reserved zeros");
	const auto entryAt = [&](std::size_t e) {
		return Bytes(file.begin() + 32 + 32 * e, file.begin() + 32 + 32 * (e + 1));
	};
	// coil Relay, discrete Alarm, input Voltage, Energy, then holding: Current, Config's six values...
	const auto relayEntry = entryAt(0), gainEntry = entryAt(5), offsetEntry = entryAt(8),
	           armedEntry = entryAt(10);
	check(relayEntry[0] == 1 && relayEntry[1] == 1 && u16(relayEntry, 2) == 0 &&
	          relayEntry[12] == 1 && relayEntry[14] == 3,
	      "entry 0: the coil power/Relay, one bit, a writable bool");
	check(
	    gainEntry[0] == 4 && gainEntry[1] == 2 && u16(gainEntry, 2) == 2 &&
	        u32(gainEntry, 8) == 0 && gainEntry[12] == 10 && gainEntry[13] == 10 &&
	        gainEntry[15] == 0,
	    "entry 5: Config.gain, holding 0x0002, two registers, byte 0, f32 served as f32, automatic");
	check(offsetEntry[1] == 2 && u16(offsetEntry, 2) == 6 && u32(offsetEntry, 8) == 7 &&
	          offsetEntry[12] == 7,
	      "entry 8: Config.offset, holding 0x0006, byte 7 of the wire value, s32");
	check(armedEntry[1] == 1 && u16(armedEntry, 2) == 9 && u32(armedEntry, 8) == 13 &&
	          armedEntry[12] == 1,
	      "entry 10: Config.inner.armed, a bool in one register at 0x0009, byte 13");
	low.setUnit(7);
	const auto shapedFile = readAll(low.file());
	bool scaledFound = false;
	for (std::size_t e = 0; shapedFile.size() == 32 + 32 * shaped.values && e < shaped.values;
	     ++e) {
		const auto at = 32 + 32 * e;
		double scale = 0;
		std::uint64_t bits = 0;
		for (int b = 0; b < 8; ++b)
			bits |= std::uint64_t(shapedFile[at + 16 + b]) << (8 * b);
		scale = std::bit_cast<double>(bits);
		if (shapedFile[at] == 4 && u16(shapedFile, at + 2) == 0)
			scaledFound = shapedFile[at + 1] == 1 && shapedFile[at + 12] == 10 &&
			              shapedFile[at + 13] == 4 && scale == 0.01;
	}
	check(shapedFile.size() >= 32 && shapedFile[5] == 1 && shapedFile[6] == 7 && scaledFound,
	      "the shaped map's file: low word first, unit 7, Current an f32 served as u16 x 0.01");
	// A host reads the same bytes with wire/ModbusMapWire.hpp: accepted, every
	// entry as served, and each damage refused with its reason.
	{
		namespace wire = telemetry::protocol::modbus_map;
		const auto asBytes = [](const Bytes& from) {
			std::vector<std::byte> out;
			for (const auto b : from)
				out.push_back(std::byte(b));
			return out;
		};
		const auto bytesOf = asBytes(file);
		wire::Header header;
		check(
		    wire::parse(bytesOf, header) == wire::Problem::None && header.entryCount == entries &&
		        header.tcpPort == 502 && header.fingerprint == descriptor.fingerprint() &&
		        header.mapHash == plain.hash,
		    "ModbusMapWire accepts modbus.bin: 31 entries, port 502, the fingerprint and the hash");
		const auto gain = wire::entryAt(bytesOf, 5);
		check(
		    gain.table == wire::Table::Holding && gain.registers == 2 && gain.address == 2 &&
		        gain.byteOffset == 0 && gain.scalarCode == 10 && gain.writable() &&
		        gain.modicon() == 40003,
		    "entry 5 read by the host: Config.gain, holding 0x0002, Modicon 40003, two registers");
		const auto refused = [&](auto damage, wire::Problem want) {
			auto damaged = bytesOf;
			damage(damaged);
			wire::Header ignored;
			return wire::parse(damaged, ignored) == want;
		};
		check(
		    refused(
		        [](auto& b) {
			        b[0] = std::byte{'X'};
		        },
		        wire::Problem::Magic) &&
		        refused(
		            [](auto& b) {
			            b[4] = std::byte{3};
		            },
		            wire::Problem::Version) &&
		        refused(
		            [](auto& b) {
			            b[7] = std::byte{1};
		            },
		            wire::Problem::Reserved) &&
		        refused(
		            [](auto& b) {
			            b.pop_back();
		            },
		            wire::Problem::Size) &&
		        refused(
		            [](auto& b) {
			            b[32 + 32 * 6 + 16] = std::byte{0x55};
		            },
		            wire::Problem::Hash) &&
		        refused(
		            [](auto& b) {
			            b[32 + 32 * 6 + 1] = std::byte{3};
		            },
		            wire::Problem::Entry) &&
		        refused(
		            [](auto& b) {
			            std::swap_ranges(b.begin() + 32 + 32 * 5, b.begin() + 32 + 32 * 6,
			                             b.begin() + 32 + 32 * 6);
		            },
		            wire::Problem::Order) &&
		        refused(
		            [](auto& b) {
			            b.clear();
		            },
		            wire::Problem::Empty) &&
		        refused(
		            [](auto& b) {
			            b[32 + 32 * 6 + 30] = std::byte{1};
		            },
		            wire::Problem::Reserved) &&
		        refused(
		            [](auto& b) {
			            b[32 + 32 * 6 + 25] = std::byte{2};
		            },
		            wire::Problem::Entry),
		    "ModbusMapWire refuses a wrong magic, version, reserved bit, size, hash, entry, order, an "
		    "empty file, a reserved entry byte and a Field's entry naming a call's part");
		// A version-1 map, as a device before MB-1d served it: 24-byte
		// entries, every one a Field's value.
		auto old = std::vector<std::byte>(bytesOf.begin(), bytesOf.begin() + 32);
		old[4] = std::byte{1};
		std::uint64_t oldHash = ts::descriptor::fingerprintBasis;
		for (std::uint32_t e = 0; e < entries; ++e)
			for (std::size_t b = 0; b < 24; ++b) {
				const auto byte = bytesOf[32 + 32 * e + b];
				old.push_back(byte);
				if (b != 15) {
					oldHash ^= std::to_integer<std::uint8_t>(byte);
					oldHash *= ts::descriptor::fingerprintPrime;
				}
			}
		for (int b = 0; b < 8; ++b)
			old[24 + b] = std::byte(static_cast<std::uint8_t>(oldHash >> (8 * b)));
		wire::Header oldHeader;
		const auto oldGain = wire::entryAt(old, 5);
		check(wire::parse(old, oldHeader) == wire::Problem::None && oldHeader.version == 1 &&
		          oldHeader.entryCount == entries && oldGain.address == 2 &&
		          oldGain.registers == 2 && oldGain.category == wire::Category::Field &&
		          oldGain.part == wire::Part::Value,
		      "ModbusMapWire reads a version-1 map: 24-byte entries, every one a Field's value");
	}
	// Commands and Services (MB-1d): one write of a request and its call
	// number is one call; the status says how the last one ended.
	{
		mb::Server<callMap> calling;
		check(ask(calling, {4, 0x00, 0x00, 0x00, 0x02}) == bytes({4, 4, 0, 0, 0, 0}),
		      "Reset's status before any call: number 0, code 0 (none since start)");
		check(ask(calling, {6, 0x00, 0x01, 0x00, 0x05}) == bytes({6, 0x00, 0x01, 0x00, 0x05}) &&
		          calls.resets == 1 &&
		          ask(calling, {4, 0x00, 0x00, 0x00, 0x02}) == bytes({4, 4, 0, 5, 0, 1}),
		      "FC06 number 5 to Reset's call number runs it once: the normal reply, status 5 done");
		check(ask(calling, {6, 0x00, 0x01, 0x00, 0x05}) == bytes({6, 0x00, 0x01, 0x00, 0x05}) &&
		          calls.resets == 1,
		      "the same number again is a retry, not a call: the same reply, Reset not run");
		check(ask(calling, {6, 0x00, 0x01, 0x00, 0x06}).size() == 5 && calls.resets == 2 &&
		          ask(calling, {3, 0x00, 0x01, 0x00, 0x01}) == bytes({3, 2, 0, 6}),
		      "a new number runs Reset again; the call number reads back the last one served");
		check(ask(calling, {6, 0x00, 0x04, 0x00, 0x01}) == bytes({0x86, 2}) && calls.moves == 0,
		      "FC06 to Move's call number without its request: exception 02, nothing runs");
		check(ask(calling, {16, 0x00, 0x02, 0x00, 0x02, 4, 0x01, 0x2c, 0xff, 0xf9}) ==
		              bytes({0x90, 2}) &&
		          ask(calling, {16, 0x00, 0x03, 0x00, 0x02, 4, 0xff, 0xf9, 0x00, 0x01}) ==
		              bytes({0x90, 2}) &&
		          calls.moves == 0,
		      "FC16 over Move's request without its call number, or over part of the request: "
		      "exception 02");
		check(ask(calling, {16, 0x00, 0x02, 0x00, 0x03, 6, 0x01, 0x2c, 0xff, 0xf9, 0x00, 0x01}) ==
		              bytes({16, 0x00, 0x02, 0x00, 0x03}) &&
		          calls.moves == 1 && calls.lastMove.speed == 300 && calls.lastMove.steps == -7,
		      "FC16 of Move's request and call number: one call, speed 300 and steps -7");
		check(ask(calling, {3, 0x00, 0x02, 0x00, 0x03}) ==
		              bytes({3, 6, 0x01, 0x2c, 0xff, 0xf9, 0x00, 0x01}) &&
		          ask(calling, {4, 0x00, 0x02, 0x00, 0x02}) == bytes({4, 4, 0, 1, 0, 1}),
		      "Move's request reads back as last called with, its status 1 done");
		check(
		    ask(calling, {16, 0x00, 0x02, 0x00, 0x03, 6, 0x07, 0xd0, 0x00, 0x00, 0x00, 0x02}) ==
		            bytes({0x90, 3}) &&
		        calls.moves == 1 &&
		        ask(calling, {4, 0x00, 0x02, 0x00, 0x02}) == bytes({4, 4, 0, 1, 0, 1}) &&
		        ask(calling, {3, 0x00, 0x02, 0x00, 0x02}) == bytes({3, 4, 0x01, 0x2c, 0xff, 0xf9}),
		    "speed 2000, outside its range 0..1000: exception 03, nothing runs, the request and the "
		    "status kept");
		calls.moveAnswer = ts::CommandResult::Busy;
		check(ask(calling, {16, 0x00, 0x02, 0x00, 0x03, 6, 0x00, 0x0a, 0x00, 0x01, 0x00, 0x03}) ==
		              bytes({0x90, 6}) &&
		          calls.moves == 2 &&
		          ask(calling, {4, 0x00, 0x02, 0x00, 0x02}) == bytes({4, 4, 0, 3, 0, 3}),
		      "Move answers Busy: exception 06, status 3 busy");
		check(ask(calling, {16, 0x00, 0x02, 0x00, 0x03, 6, 0x00, 0x0a, 0x00, 0x01, 0x00, 0x03}) ==
		              bytes({0x90, 6}) &&
		          calls.moves == 2,
		      "the same number again answers 06 as it did, without calling Move");
		calls.moveAnswer = ts::CommandResult::Accepted;
		check(ask(calling, {16, 0x00, 0x02, 0x00, 0x03, 6, 0x00, 0x0a, 0x00, 0x01, 0x00, 0x04})
		                  .size() == 5 &&
		          calls.moves == 3 &&
		          ask(calling, {4, 0x00, 0x02, 0x00, 0x02}) == bytes({4, 4, 0, 4, 0, 2}),
		      "Move accepted to run later: the normal reply, status 2 accepted");
		calls.moveAnswer = ts::CommandResult::Executed;
		check(ask(calling, {16, 0x00, 0x05, 0x00, 0x04, 8, 0xff, 0xff, 0xff, 0xfa, 0x00, 0x07, 0x00,
		                    0x01}) == bytes({16, 0x00, 0x05, 0x00, 0x04}) &&
		          calls.muls == 1 &&
		          ask(calling, {4, 0x00, 0x04, 0x00, 0x05}) ==
		              bytes({4, 10, 0xff, 0xff, 0xff, 0xd6, 0, 0, 0, 1, 0, 1}),
		      "Mul -6 by 7: its response -42 without overflow and its status 1 done, in one read");
		check(ask(calling, {16, 0x00, 0x05, 0x00, 0x04, 8, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
		                    0x02}) == bytes({0x90, 3}) &&
		          calls.muls == 2 &&
		          ask(calling, {4, 0x00, 0x04, 0x00, 0x05}) ==
		              bytes({4, 10, 0, 0, 0, 0, 0, 0, 0, 2, 0, 5}),
		      "Mul refuses factor 0: exception 03, the response zeros, status 5 invalid argument");
		check(ask(calling, {16, 0x00, 0x05, 0x00, 0x04, 8, 0x00, 0x00, 0x00, 0x05, 0x00, 0x63, 0x00,
		                    0x03}) == bytes({0x90, 6}) &&
		          ask(calling, {4, 0x00, 0x07, 0x00, 0x02}) == bytes({4, 4, 0, 3, 0, 3}) &&
		          ask(calling, {16, 0x00, 0x05, 0x00, 0x04, 8, 0x00, 0x00, 0x00, 0x05, 0x00, 0x62,
		                        0x00, 0x04}) == bytes({0x90, 4}) &&
		          ask(calling, {4, 0x00, 0x07, 0x00, 0x02}) == bytes({4, 4, 0, 4, 0, 4}) &&
		          calls.muls == 4,
		      "Mul busy: exception 06, status 3; Mul failed: exception 04, status 4");
		check(ask(calling, {16, 0x00, 0x00, 0x00, 0x02, 4, 0x00, 0x2a, 0x00, 0x07}) ==
		              bytes({16, 0x00, 0x00, 0x00, 0x02}) &&
		          limit == 42 && calls.resets == 3,
		      "one FC16 over the Field Limit and Reset's call number writes Limit and runs Reset");
		check(ask(calling, {3, 0x00, 0x09, 0x00, 0x01}) == bytes({0x83, 2}) &&
		          ask(calling, {4, 0x00, 0x09, 0x00, 0x01}) == bytes({0x84, 2}),
		      "past Mul's call number and past its status: exception 02");

		const auto callFile = readAll(calling.file());
		const auto callEntry = [&](unsigned table, unsigned address) {
			for (std::size_t e = 0;
			     e < callMap.values && callFile.size() == 32 + 32 * callMap.values; ++e) {
				const auto at = 32 + 32 * e;
				if (callFile[at] == table && u16(callFile, at + 2) == address)
					return Bytes(callFile.begin() + at, callFile.begin() + at + 32);
			}
			return Bytes(32, 0);
		};
		const auto moveCall = callEntry(4, 4), overflow = callEntry(3, 6), code = callEntry(3, 8),
		           speed = callEntry(4, 2);
		check(callFile.size() == 32 + 32 * 16 && callMap.values == 16 && callMap.callCount == 3,
		      "modbus.bin of the call map, an entry a value: Limit, Reset (call, status 2), Move "
		      "(request 2, call, status 2), Mul (request 2, call, response 2, status 2) - 16");
		check(moveCall[1] == 1 && u32(moveCall, 4) == 0x10001 && moveCall[12] == 4 &&
		          moveCall[14] == 3 && moveCall[24] == 2 && moveCall[25] == 2 && speed[24] == 2 &&
		          speed[25] == 1 && speed[12] == 4 && u32(speed, 8) == 0,
		      "Move's call number: a writable u16, category 2 Command, part 2; its speed part 1 "
		      "request at byte 0");
		check(
		    overflow[24] == 3 && overflow[25] == 3 && overflow[12] == 1 && u32(overflow, 8) == 4 &&
		        overflow[14] == 1 && code[24] == 3 && code[25] == 4 && u32(code, 8) == 2,
		    "Mul's response overflow: category 3 Service, part 3, a bool at byte 4, read-only; its "
		    "status code: part 4 at byte 2");
		namespace wire = telemetry::protocol::modbus_map;
		std::vector<std::byte> wireBytes;
		for (const auto b : callFile)
			wireBytes.push_back(std::byte(b));
		wire::Header header;
		bool named = false;
		const bool parsed = wire::parse(wireBytes, header) == wire::Problem::None;
		for (std::uint32_t e = 0; parsed && e < header.entryCount; ++e) {
			const auto entry = wire::entryAt(wireBytes, e);
			if (entry.table == wire::Table::Holding && entry.address == 4)
				named = entry.category == wire::Category::Command &&
				        entry.part == wire::Part::Call && entry.writable();
		}
		check(named && header.version == 2 && header.mapHash == callMap.hash,
		      "ModbusMapWire reads the call map: Move's call number a Command's part 2");
		const auto& image = mb::Server<callMap>::image;
		// Runs sorted: input Reset, Move, Mul response, Mul status; holding
		// Limit, Reset, Move's request, Move's call number...
		check(
		    image[4] == 2 && image[32 + 24 * 7 + 22] == 2 && image[32 + 24 * 7 + 23] == 2 &&
		        image[32 + 24 * 4 + 22] == 0 && image[32 + 24 * 4 + 23] == 1,
		    "the TMBR image, version 2: Move's call number part 2 of a Command, Limit a Field's value");

		mb::Server<callHolding> held;
		check(ask(held, {16, 0x40, 0x00, 0x00, 0x04, 8, 0x00, 0x00, 0x00, 0x03, 0x00, 0x05, 0x00,
		                 0x01}) == bytes({16, 0x40, 0x00, 0x00, 0x04}) &&
		          ask(held, {3, 0x40, 0x00, 0x00, 0x09}) ==
		              bytes({3, 18, 0, 0, 0, 3, 0, 5, 0, 1, 0, 0, 0, 15, 0, 0, 0, 1, 0, 1}),
		      "Mul pinned at 0x4000, read-only values as holding: request, number, response 15 and "
		      "status in one FC03");
		check(ask(held, {6, 0x40, 0x04, 0x00, 0x01}) == bytes({0x86, 2}),
		      "a write to the response, read-only in holding: exception 02");
		const auto* lockedMul = callLocked.find(mb::Table::Holding, 0x0100);
		const auto* lockedMove = callLocked.find(mb::Table::Holding, 0x0200);
		check(
		    callReadOnly.callCount == 0 && callReadOnly.count == 1 && callScoped.callCount == 2 &&
		        lockedMul != nullptr && lockedMul->part == mb::Part::Request &&
		        lockedMul->origin == mb::Origin::Lock && lockedMove == nullptr,
		    "readOnly() leaves every call out, except() one; the lock keeps Mul and leaves Move's "
		    "broken unit a hole");
	}
	// Modbus RTU (MB-1e): one frame - address, PDU, CRC-16 low byte first -
	// in, its reply frame out.
	{
		const auto frame = [](int address, std::initializer_list<int> pdu, bool damaged = false) {
			std::vector<std::byte> out{std::byte(static_cast<std::uint8_t>(address))};
			for (const int b : pdu)
				out.push_back(std::byte(static_cast<std::uint8_t>(b)));
			auto crc = mb::detail::crc16(out);
			if (damaged)
				crc ^= 1u;
			out.push_back(std::byte(static_cast<std::uint8_t>(crc)));
			out.push_back(std::byte(static_cast<std::uint8_t>(crc >> 8)));
			return out;
		};
		const auto rtu = [](auto& on, const std::vector<std::byte>& in) {
			std::array<std::byte, mb::maxRtuBytes> reply{};
			const auto out = on.serveRtu(in, reply);
			Bytes bytes;
			for (const auto b : out)
				bytes.push_back(std::to_integer<std::uint8_t>(b));
			return bytes;
		};
		const std::array<std::byte, 6> vector{std::byte{1}, std::byte{3}, std::byte{0},
		                                      std::byte{0}, std::byte{0}, std::byte{10}};
		check(mb::detail::crc16(vector) == 0xcdc5,
		      "CRC-16 of the standard's example 01 03 00 00 00 0A is C5 CD");
		check(mb::rtuFrameSilenceMicroseconds(9600) == 4011 &&
		          mb::rtuFrameSilenceMicroseconds(19200) == 2006 &&
		          mb::rtuFrameSilenceMicroseconds(115200) == 1750 &&
		          mb::rtuCharacterGapMicroseconds(9600) == 1719 &&
		          mb::rtuCharacterGapMicroseconds(115200) == 750,
		      "the frame silence 3.5 characters and the gap 1.5, fixed above 19200 baud");
		const auto pdu = ask(low, {3, 0x00, 0x00, 0x00, 0x01});
		auto reply = rtu(low, frame(7, {3, 0x00, 0x00, 0x00, 0x01}));
		const std::vector<std::byte> replyBody = [&] {
			std::vector<std::byte> out;
			for (std::size_t i = 0; i + 2 < reply.size(); ++i)
				out.push_back(std::byte(reply[i]));
			return out;
		}();
		const auto crc = mb::detail::crc16(replyBody);
		check(reply.size() == pdu.size() + 3 && reply[0] == 7 &&
		          Bytes(reply.begin() + 1, reply.end() - 2) == pdu &&
		          reply[reply.size() - 2] == (crc & 0xff) && reply[reply.size() - 1] == (crc >> 8),
		      "RTU: address 7 answered with its PDU's reply framed, the CRC low byte first");
		check(
		    rtu(low, frame(8, {3, 0x00, 0x00, 0x00, 0x01})).empty() &&
		        rtu(low, frame(7, {3, 0x00, 0x00, 0x00, 0x01}, true)).empty() &&
		        rtu(low, std::vector<std::byte>{std::byte{7}, std::byte{3}, std::byte{0}}).empty(),
		    "RTU: another address, a damaged CRC or a frame too short get no reply");
		const auto reads = owner.reads;
		check(rtu(server, frame(0, {3, 0x00, 0x02, 0x00, 0x08})).empty() && owner.reads == reads,
		      "RTU: a broadcast read is ignored, the getter not called");
		check(rtu(server, frame(0, {6, 0x00, 0x13, 0x00, 0x07})).empty() && level == 7,
		      "RTU: a broadcast write runs and is not answered");
		reply = rtu(server, frame(17, {3, 0x00, 0x13, 0x00, 0x01}));
		check(reply.size() == 7 && reply[0] == 17 && reply[3] == 0 && reply[4] == 7,
		      "RTU: a map that answers any unit answers address 17 too");
	}
	// Function code 43/14, Read Device Identification (MB-1e), from the
	// device's identity and the map's vendor.
	{
		resource::telemetry::v3::IdentityFile identity;
		identity.set("bench-0001", "Bench A", "PA-3", "1.4.2");
		const auto text = [](std::string_view s) {
			Bytes out;
			for (const char ch : s)
				out.push_back(static_cast<std::uint8_t>(ch));
			return out;
		};
		const auto object = [&](int id, std::string_view value) {
			Bytes out{static_cast<std::uint8_t>(id), static_cast<std::uint8_t>(value.size())};
			const auto bytes = text(value);
			out.insert(out.end(), bytes.begin(), bytes.end());
			return out;
		};
		const auto expect = [&](int code, int more, int next,
		                        std::initializer_list<Bytes> objects) {
			Bytes out{43,
			          14,
			          static_cast<std::uint8_t>(code),
			          0x83,
			          static_cast<std::uint8_t>(more),
			          static_cast<std::uint8_t>(next),
			          static_cast<std::uint8_t>(objects.size())};
			for (const auto& o : objects)
				out.insert(out.end(), o.begin(), o.end());
			return out;
		};
		check(ask(server, {43, 14, 1, 0}) ==
		          expect(1, 0, 0, {object(0, ""), object(1, ""), object(2, "")}),
		      "43/14 without an identity or a vendor: the basic objects, empty");
		low.setIdentity(identity);
		check(
		    ask(low, {43, 14, 1, 0}) ==
		        expect(1, 0, 0, {object(0, "Bench Vendor"), object(1, "PA-3"), object(2, "1.4.2")}),
		    "43/14 basic: the map's vendor, the identity's model and firmware");
		check(ask(low, {43, 14, 2, 0}) == expect(2, 0, 0,
		                                         {object(0, "Bench Vendor"), object(1, "PA-3"),
		                                          object(2, "1.4.2"), object(6, "Bench A")}) &&
		          ask(low, {43, 14, 3, 0}) ==
		              expect(3, 0, 0,
		                     {object(0, "Bench Vendor"), object(1, "PA-3"), object(2, "1.4.2"),
		                      object(6, "Bench A"), object(0x80, "bench-0001")}),
		      "43/14 regular adds the user's name, extended the unit's id (object 0x80)");
		check(ask(low, {43, 14, 4, 6}) == expect(4, 0, 0, {object(6, "Bench A")}) &&
		          ask(low, {43, 14, 4, 3}) == bytes({0xab, 2}),
		      "43/14 one object: the name; an object the device lacks: exception 02");
		check(
		    ask(low, {43, 14, 2, 2}) ==
		            expect(2, 0, 0, {object(2, "1.4.2"), object(6, "Bench A")}) &&
		        ask(low, {43, 14, 1, 0x80}) ==
		            expect(1, 0, 0,
		                   {object(0, "Bench Vendor"), object(1, "PA-3"), object(2, "1.4.2")}),
		    "43/14 a stream from an object goes on from it; from one its code lacks, from the first");
		check(
		    ask(low, {43, 14, 5, 0}) == bytes({0xab, 3}) &&
		        ask(low, {43, 13, 1, 0}) == bytes({0xab, 1}) &&
		        ask(low, {43, 14, 1}) == bytes({0xab, 3}),
		    "43/14 read code 5: exception 03; MEI type 13: exception 01; cut short: exception 03");
		const std::string long64(63, 'x');
		resource::telemetry::v3::IdentityFile wide;
		check(wide.set("u" + long64, "n" + long64, "m" + long64, "f" + long64),
		      "an identity of four 64-byte texts");
		low.setIdentity(wide);
		const auto streamed = ask(low, {43, 14, 3, 0});
		check(streamed.size() == 7 + 14 + 3 * 66 && streamed[4] == 0xff && streamed[5] == 0x80 &&
		          streamed[6] == 4,
		      "43/14 extended past one reply: four objects, more follows from 0x80");
		check(ask(low, {43, 14, 3, 0x80}) == expect(3, 0, 0, {object(0x80, "u" + long64)}),
		      "43/14 the stream goes on from 0x80");
		low.setIdentity(identity);
		const auto framed = [&] {
			std::vector<std::byte> in{std::byte{7}, std::byte{43}, std::byte{14}, std::byte{1},
			                          std::byte{0}};
			const auto crc = mb::detail::crc16(in);
			in.push_back(std::byte(static_cast<std::uint8_t>(crc)));
			in.push_back(std::byte(static_cast<std::uint8_t>(crc >> 8)));
			std::array<std::byte, mb::maxRtuBytes> reply{};
			return low.serveRtu(in, reply).size();
		}();
		check(framed == 1 + ask(low, {43, 14, 1, 0}).size() + 2, "43/14 over RTU, framed");
	}
	server.serve(false);
	check(server.file().size() == 0 && readAll(server.file()).empty(),
	      "with serving off modbus.bin is empty");
	server.serve(true);

	std::printf("modbus server checks=%d failures=%d\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
