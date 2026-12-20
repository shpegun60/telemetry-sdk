/*
 * @file Server.hpp
 * @brief A Modbus server over one map of a Model: a request in, its reply out, no heap.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 *   inline constexpr auto modbusMap = telemetry::modbus::map<model>();
 *   telemetry::modbus::Server<modbusMap> modbus;
 *
 *   // In the owner loop, for each Modbus TCP ADU the application took from port 502:
 *   const auto reply = modbus.serveTcp(request, replyBuffer); // the bytes to send; empty for none
 *   // or, for each RTU frame the application's UART took between two silences:
 *   const auto answer = modbus.serveRtu(frame, replyBuffer);  // empty for none
 *
 * It answers function codes 01 and 02 (read coils, discrete inputs), 03 and
 * 04 (read holding, input registers), 05 and 06 (write one coil, one
 * register), 15 and 16 (write many coils, many registers), and 43/14 (read
 * device identification, MB-1e). It reads a Field
 * through its getter once per request however many of its registers are
 * asked for, and writes it through its setter once per request - after one
 * read, when the request covers only some of a struct's or an array's values.
 * The setter stays the authority for writes. A read may start or end inside
 * a value of several registers; a write must cover whole values.
 *
 * The answers (doc/ModbusMap.md):
 *   an address that maps to nothing, a write over part of a value,
 *   a write to a read-only value ............................ exception 02
 *   a quantity outside the standard's limits, a malformed request,
 *   a value its type cannot hold or its setter refuses, a coil value
 *   other than 0xFF00 or 0x0000 ............................. exception 03
 *   the setter answers Busy .................................. exception 06
 *   Unavailable, or a read or a write that fails ............. exception 04
 *   a function code not served ............................... exception 01
 *   serving switched off by serve(false) ..................... no reply
 * A write over several Fields is not atomic: the Fields before the one that
 * fails stay written, and the reply is that Field's exception. Every address
 * is checked before anything is written.
 *
 * A Command or a Service (MB-1d) is a request block and a call number in
 * holding registers, and a response block and a status in input registers.
 * One write of the whole request and the call number is one call, when the
 * number differs from the last one served: the request is checked as a
 * write is, the call runs before the reply, and its outcome is the reply -
 * the normal one for a call done or accepted, exception 03 for an invalid
 * argument, 06 for busy, 04 for a failure. The same number again runs
 * nothing and answers as the first time did, so a master's retry is never
 * a second call. The status holds the last call number and its code
 * (CallCode); the request block reads back the request last called with,
 * the response block a Service's response to that call (zeros after a
 * refusal). A write over part of a request and its call number is
 * exception 02 and runs nothing.
 *
 * The getters and setters run in the owner loop, as for telemetry; it is
 * never called from an interrupt (TELEMETRY_ASSERT_OWNER()).
 *
 * image is the run table as tools/modbus_map/modbus_map.py reads it from a
 * built firmware to record or check the lock (doc/ModbusMap.md): a constant
 * kept by the linker, behind a "TMBR" marker with its version, length and
 * hash, beside the descriptor the image carries. 32 bytes of header, then 24
 * bytes a run:
 *
 *    0 char[4] "TMBR"   4 u8 version = 2   5 u8 runBytes = 24   6 u16 0
 *    8 u32 runCount    12 u8 unitId  13 u8 wordOrder  14 u16 0
 *   16 u64 descriptorFingerprint   24 u64 FNV-1a-64 of the run bytes
 *   run: 0 f64 scale  8 u32 count  12 u32 packedId  16 u16 address
 *        18 u8 table  19 u8 access  20 u8 origin  21 u8 served
 *        22 u8 part (0 a Field's value, 1 request, 2 call number, 3 response,
 *           4 status)  23 u8 category (1 Field, 2 Command, 3 Service)
 * Version 1, before MB-1d, had zeros in bytes 22 and 23: every run a Field's.
 *
 * Modbus RTU (MB-1e): serveRtu() takes one frame - the address, the PDU and
 * its CRC-16, low byte first - as the application's UART delivered it
 * between two silences of 3.5 characters (rtuFrameSilenceMicroseconds()),
 * and gives the reply frame. A frame shorter than 4 bytes, a CRC that does
 * not match, or another device's address gets no reply. Address 0 is a
 * broadcast: a write (05, 06, 15, 16) runs and nothing is replied; any other
 * broadcast is ignored. With unit 0 the server answers every address: a
 * point-to-point link only, never a shared bus.
 *
 * Function code 43/14, Read Device Identification (MB-1e), answers from the
 * device's identity, setIdentity(identity) - any object with id(), name(),
 * model() and firmware(), resource::telemetry::v3::IdentityFile among them -
 * and from the map's vendor (mb::vendor):
 *   0x00 VendorName          the map's vendor
 *   0x01 ProductCode         the identity's model
 *   0x02 MajorMinorRevision  the identity's firmware
 *   0x06 UserApplicationName the identity's name, what the user calls it
 *   0x80 (private)           the identity's id, the unit's own
 * Conformity level 0x83: basic, regular and extended, streamed or one at a
 * time. Without an identity the texts are empty. A stream that does not fit
 * one reply says "more follows" and where to go on. A read code other than
 * 1-4 is exception 03, an object read alone that the device lacks exception
 * 02, a MEI type other than 14 exception 01.
 *
 * file() is /telemetry/modbus.bin, the map as a host reads it (TMB1): a
 * DeviceServer built with .modbus = true lists it, or an application puts it
 * in its own file table. It is expanded from the runs as it is read, and is
 * empty while serving is off. With TELEMETRY_MODBUS at 0 the Server is a stub
 * that answers nothing and its file is empty.
 *
 * Component modbus_server (core and resource).
 */
#ifndef TELEMETRY_INTEGRATION_MODBUS_SERVER_HPP
#define TELEMETRY_INTEGRATION_MODBUS_SERVER_HPP
#pragma once

#include <telemetry/Config.hpp>
#include <telemetry/codec/Workspace.hpp>
#include <telemetry/modbus/Map.hpp>
#include <telemetry/result/EndpointResults.hpp>
#include <resource/Types.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <type_traits>

namespace telemetry::modbus {

// The Modbus exception codes this server answers.
enum class Exception : std::uint8_t {
	None = 0,
	IllegalFunction = 1,
	IllegalDataAddress = 2,
	IllegalDataValue = 3,
	ServerDeviceFailure = 4,
	ServerDeviceBusy = 6
};

// The largest request or reply PDU the standard allows, in bytes.
inline constexpr std::size_t maxPduBytes = 253;
// A Modbus TCP ADU: the 7-byte MBAP header and a PDU.
inline constexpr std::size_t mbapBytes = 7;
inline constexpr std::size_t maxTcpBytes = mbapBytes + maxPduBytes;
// A Modbus RTU frame: the address, a PDU and the CRC-16 (MB-1e).
inline constexpr std::size_t maxRtuBytes = 1 + maxPduBytes + 2;

// The silence that ends an RTU frame, 3.5 characters of 11 bits, and the
// longest gap allowed inside one, 1.5 characters; fixed at 1750 and 750
// microseconds above 19200 baud, as the standard says. For the application's
// UART: a frame is what arrives between two such silences.
[[nodiscard]] constexpr std::uint32_t rtuFrameSilenceMicroseconds(std::uint32_t baud) noexcept
{
	return baud == 0 ? 0u : baud > 19200 ? 1750u : (38'500'000u + baud - 1) / baud;
}

[[nodiscard]] constexpr std::uint32_t rtuCharacterGapMicroseconds(std::uint32_t baud) noexcept
{
	return baud == 0 ? 0u : baud > 19200 ? 750u : (16'500'000u + baud - 1) / baud;
}

// modbus.bin (TMB1 version 2): a 32-byte header, then one 32-byte entry per value.
inline constexpr std::size_t mapHeaderBytes = 32;

// What the status block of a Command or a Service says of its last call
// (MB-1d), the second of its two registers.
enum class CallCode : std::uint16_t {
	None = 0,           // no call served since the device started
	Done = 1,           // a Command executed, a Service answered
	Accepted = 2,       // a Command queued by its owner to run later
	Busy = 3,           // refused for now: exception 06
	Failed = 4,         // a failure, or the endpoint unavailable: exception 04
	InvalidArgument = 5 // the endpoint refused the request: exception 03
};

namespace detail {

constexpr std::uint32_t scalarBytes(ScalarCode code) noexcept
{
	switch (code) {
		case ScalarCode::U16:
		case ScalarCode::S16:
			return 2;
		case ScalarCode::U32:
		case ScalarCode::S32:
		case ScalarCode::F32:
			return 4;
		case ScalarCode::U64:
		case ScalarCode::S64:
		case ScalarCode::F64:
			return 8;
		default:
			return 1;
	}
}

constexpr bool signedCode(ScalarCode code) noexcept
{
	return code == ScalarCode::S8 || code == ScalarCode::S16 || code == ScalarCode::S32 ||
	       code == ScalarCode::S64;
}

inline std::uint64_t loadLittle(const std::byte* bytes, std::uint32_t size) noexcept
{
	std::uint64_t bits = 0;
	for (std::uint32_t i = 0; i < size; ++i)
		bits |= std::uint64_t(std::to_integer<std::uint8_t>(bytes[i])) << (8 * i);
	return bits;
}

inline void storeLittle(std::byte* bytes, std::uint64_t bits, std::uint32_t size) noexcept
{
	for (std::uint32_t i = 0; i < size; ++i)
		bytes[i] = std::byte(static_cast<std::uint8_t>(bits >> (8 * i)));
}

inline std::int64_t signExtend(std::uint64_t bits, std::uint32_t bytes) noexcept
{
	const unsigned shift = 64u - 8u * bytes;
	return shift == 0 ? std::int64_t(bits) : std::int64_t(bits << shift) >> shift;
}

// The CRC-16 of a Modbus RTU frame: polynomial 0xA001 (reflected 0x8005),
// starting at 0xFFFF; sent low byte first.
constexpr std::uint16_t crc16(std::span<const std::byte> bytes) noexcept
{
	std::uint16_t crc = 0xffff;
	for (const auto byte : bytes) {
		crc ^= std::to_integer<std::uint16_t>(byte);
		for (int bit = 0; bit < 8; ++bit)
			crc = (crc & 1u) != 0 ? static_cast<std::uint16_t>((crc >> 1) ^ 0xa001u)
			                      : static_cast<std::uint16_t>(crc >> 1);
	}
	return crc;
}

inline std::uint16_t loadBig(const std::byte* bytes) noexcept
{
	return static_cast<std::uint16_t>((std::to_integer<unsigned>(bytes[0]) << 8) |
	                                  std::to_integer<unsigned>(bytes[1]));
}

inline void storeBig(std::byte* bytes, std::uint16_t value) noexcept
{
	bytes[0] = std::byte(static_cast<std::uint8_t>(value >> 8));
	bytes[1] = std::byte(static_cast<std::uint8_t>(value));
}

// A scalar's bits as a number, for scaling.
inline double numberOf(ScalarCode code, std::uint64_t bits) noexcept
{
	switch (code) {
		case ScalarCode::F32:
			return double(std::bit_cast<float>(static_cast<std::uint32_t>(bits)));
		case ScalarCode::F64:
			return std::bit_cast<double>(bits);
		default:
			return signedCode(code) ? double(signExtend(bits, scalarBytes(code))) : double(bits);
	}
}

// A number in served's bits: rounded, saturated, NaN the signed minimum or
// the unsigned maximum.
inline std::uint64_t servedBits(ScalarCode served, double value) noexcept
{
	const bool isSigned = signedCode(served);
	const std::uint32_t bytes = scalarBytes(served);
	const double high = isSigned ? double((std::uint64_t{1} << (8 * bytes - 1)) - 1)
	                             : double((std::uint64_t{1} << (8 * bytes)) - 1);
	const double low = isSigned ? -high - 1 : 0.0;
	const std::uint64_t mask = (std::uint64_t{1} << (8 * bytes)) - 1;
	if (std::isnan(value))
		return isSigned ? std::uint64_t(std::int64_t(low)) & mask : mask;
	const double rounded = std::round(value);
	const double held = rounded < low ? low : rounded > high ? high : rounded;
	return (isSigned ? std::uint64_t(std::int64_t(held)) : std::uint64_t(held)) & mask;
}

// A number written into a scalar's bits, or false when its type cannot
// hold it exactly (an integer outside its range; a float is cast).
inline bool numberBits(ScalarCode code, double value, std::uint64_t& bits) noexcept
{
	if (code == ScalarCode::F32) {
		bits = std::bit_cast<std::uint32_t>(static_cast<float>(value));
		return true;
	}
	if (code == ScalarCode::F64) {
		bits = std::bit_cast<std::uint64_t>(value);
		return true;
	}
	if (std::isnan(value))
		return false;
	const double rounded = std::round(value);
	const std::uint32_t bytes = scalarBytes(code);
	if (code == ScalarCode::Bool) {
		if (rounded != 0 && rounded != 1)
			return false;
		bits = rounded != 0;
		return true;
	}
	if (signedCode(code)) {
		const double high = double((std::uint64_t{1} << (8 * bytes - 1)) - 1);
		if (rounded < -high - 1 || rounded > high)
			return false;
		bits = std::uint64_t(std::int64_t(rounded)) &
		       (bytes == 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * bytes)) - 1);
		return true;
	}
	const double high =
	    bytes == 8 ? 18446744073709549568.0 : double((std::uint64_t{1} << (8 * bytes)) - 1);
	if (rounded < 0 || rounded > high)
		return false;
	bits = std::uint64_t(rounded);
	return true;
}
} // namespace detail

// Public methods:
// - serve(): One request PDU in, its reply PDU out; 0 bytes for no reply.
// - serveTcp(): One Modbus TCP ADU in, its reply ADU out; empty for none.
// - serve(bool)/serving(): Switch answering on and off at run time.
// - setUnit()/unit(): The unit id answered over TCP; 0 answers any.
// - setTcpPort(): The port modbus.bin names; 0 (the default) for not known.
// - serveRtu(): One Modbus RTU frame in, its reply frame out; empty for none.
// - setIdentity(): The device's identity function code 43/14 reads.
// - file(): /telemetry/modbus.bin, a resource provider.
namespace detail {
inline constexpr std::size_t imageHeaderBytes = 32;
inline constexpr std::size_t imageRunBytes = 24;

template<const auto& map>
consteval auto runImage() noexcept
{
	constexpr std::size_t runs = map.count;
	std::array<std::uint8_t, imageHeaderBytes + imageRunBytes*(runs == 0 ? 1 : runs)> out{};
	const auto put = [&out](std::size_t at, std::uint64_t value, std::size_t size) {
		for (std::size_t i = 0; i < size; ++i)
			out[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
	};
	out[0] = 'T';
	out[1] = 'M';
	out[2] = 'B';
	out[3] = 'R';
	out[4] = 2;
	out[5] = static_cast<std::uint8_t>(imageRunBytes);
	put(8, runs, 4);
	out[12] = map.unitId;
	out[13] = static_cast<std::uint8_t>(map.words);
	put(16, map.fingerprint, 8);
	std::uint64_t hash = telemetry::descriptor::fingerprintBasis;
	for (std::size_t r = 0; r < runs; ++r) {
		const auto& run = map.table[r];
		const auto at = imageHeaderBytes + imageRunBytes * r;
		put(at, std::bit_cast<std::uint64_t>(run.scale), 8);
		put(at + 8, run.count, 4);
		put(at + 12, run.id, 4);
		put(at + 16, run.address, 2);
		out[at + 18] = static_cast<std::uint8_t>(run.table);
		out[at + 19] = run.access;
		out[at + 20] = static_cast<std::uint8_t>(run.origin);
		out[at + 21] = run.served;
		out[at + 22] = static_cast<std::uint8_t>(run.part);
		out[at + 23] = static_cast<std::uint8_t>(run.category);
		for (std::size_t b = 0; b < imageRunBytes; ++b) {
			hash ^= out[at + b];
			hash *= telemetry::descriptor::fingerprintPrime;
		}
	}
	put(24, hash, 8);
	return out;
}

// Takes a constant's address where the compiler cannot see it go unused, so
// the linker keeps it.
inline void keep(const void* address) noexcept
{
#if defined(__GNUC__) || defined(__clang__)
	asm volatile("" : : "r"(address) : "memory");
#else
	static_cast<void>(address);
#endif
}
} // namespace detail

template<const auto& map>
class Server {
	// A Field's value read or written, or a request taken in before its call.
	static constexpr std::size_t valueBytes = std::max<std::size_t>(
	    {std::size_t{map.largestField}, std::size_t{map.largestRequest}, std::size_t{1}});
	static constexpr std::size_t scratchBytes = map.scratch == 0 ? 1 : map.scratch;
	static constexpr std::size_t callBytes = map.callBytes == 0 ? 1 : map.callBytes;
	static constexpr std::size_t callSlots = map.callCount == 0 ? 1 : map.callCount;
	// A map without Commands or Services compiles none of their paths.
	static constexpr bool hasCalls = map.callCount != 0;

public:
	// The run table behind its TMBR marker, as modbus_map.py reads it (above).
	static constexpr auto image = detail::runImage<map>();

	Server() noexcept = default;
	Server(const Server&) = delete;
	Server& operator=(const Server&) = delete;

	void serve(bool on) noexcept
	{
		serving_ = on;
	}

	[[nodiscard]] bool serving() const noexcept
	{
		return serving_;
	}

	void setUnit(std::uint8_t id) noexcept
	{
		unit_ = id;
	}

	[[nodiscard]] std::uint8_t unit() const noexcept
	{
		return unit_;
	}

	void setTcpPort(std::uint16_t port) noexcept
	{
		port_ = port;
	}

	// The identity function code 43/14 reads: any object with id(), name(),
	// model() and firmware() giving std::string_view, borrowed for as long as
	// the server answers - resource::telemetry::v3::IdentityFile, which keeps
	// a rename coherent, among them.
	template<class Identity>
	void setIdentity(const Identity& identity) noexcept
	{
		identity_ = &identity;
		identityText_ = [](const void* source, std::uint8_t object) noexcept -> std::string_view {
			const auto& from = *static_cast<const Identity*>(source);
			switch (object) {
				case 0x01:
					return from.model();
				case 0x02:
					return from.firmware();
				case 0x06:
					return from.name();
				default:
					return from.id();
			}
		};
	}

	// The map as a host reads it: a size and reads at any cursor.
	class File {
	public:
		explicit File(const Server& server) noexcept : server_(server)
		{}

		[[nodiscard]] resource::FileSize size() const noexcept
		{
			if constexpr (!enabled)
				return 0;
			else
				return server_.serving_ ? static_cast<resource::FileSize>(
				                              mapHeaderBytes + detail::entryBytes * map.values)
				                        : 0;
		}

		[[nodiscard]] resource::ReadResult read(resource::Cursor cursor,
		                                        resource::Output output) const noexcept
		{
			const auto bytes = size();
			if (cursor > bytes)
				return {resource::Status::InvalidCursor, cursor};
			if (cursor == bytes)
				return {resource::Status::Ok, cursor, 0, true};
			if (output.empty())
				return {resource::Status::BufferTooSmall, cursor};
			const auto count = static_cast<std::uint32_t>(
			    std::min<resource::Cursor>(output.size(), bytes - cursor));
			for (std::uint32_t i = 0; i < count;) {
				const auto offset = static_cast<std::uint32_t>(cursor + i);
				if (offset < mapHeaderBytes) {
					output[i++] = std::byte(header(offset));
					continue;
				}
				// One entry made once for all of its bytes the read asks for.
				const auto within = (offset - mapHeaderBytes) % detail::entryBytes;
				const auto made = entryAt((offset - mapHeaderBytes) / detail::entryBytes);
				for (auto b = within; b < detail::entryBytes && i < count; ++b)
					output[i++] = std::byte(made[b]);
			}
			return {resource::Status::Ok, cursor + count, count, cursor + count == bytes};
		}

	private:
		std::array<std::uint8_t, detail::entryBytes> entryAt(std::uint32_t index) const noexcept
		{
			// The run holding entry index: the last whose first value is not past it.
			std::uint32_t low = 0, high = map.count;
			while (high - low > 1) {
				const auto middle = low + (high - low) / 2;
				if (map.firstValue[middle] <= index)
					low = middle;
				else
					high = middle;
			}
			const auto& run = map.table[low];
			const auto model = map.model();
			TypeId field = detail::noEnum;
			if constexpr (map.callCount != 0) {
				field = detail::runType(model, run);
			} else {
				const auto type = model.fieldTypeId(run.id);
				field = type ? *type : detail::noEnum;
			}
			const auto leaf = detail::runLeaf(model.types, map.registersOfType, map.valuesOfType,
			                                  run, field, index - map.firstValue[low]);
			return detail::entry(run, leaf);
		}

		std::uint8_t header(std::uint32_t offset) const noexcept
		{
			const auto little = [&](std::uint64_t value, std::uint32_t at) {
				return static_cast<std::uint8_t>(value >> (8 * (offset - at)));
			};
			if (offset < 4)
				return static_cast<std::uint8_t>("TMB1"[offset]);
			switch (offset) {
				case 4:
					return 2; // version
				case 5:
					return static_cast<std::uint8_t>(map.words);
				case 6:
					return server_.unit_;
				case 7:
					return 0; // flags
				case 8:
				case 9:
					return little(server_.port_, 8);
				case 10:
				case 11:
					return 0; // reserved
				default:
					break;
			}
			if (offset < 16)
				return little(map.values, 12);
			if (offset < 24)
				return little(map.fingerprint, 16);
			return little(map.hash, 24);
		}

		const Server& server_;
	};

	[[nodiscard]] File& file() noexcept
	{
		return file_;
	}

	// pdu is a function code and its data; reply holds maxPduBytes. Returns
	// the reply's size, 0 for none (serving off, an empty request, a reply
	// buffer too small).
	[[nodiscard]] std::size_t serve(std::span<const std::byte> pdu,
	                                std::span<std::byte> reply) noexcept
	{
		TELEMETRY_ASSERT_OWNER();
		if constexpr (!enabled)
			return 0;
		detail::keep(image.data());
		if (!serving_ || pdu.empty() || reply.size() < maxPduBytes)
			return 0;
		const auto function = std::to_integer<std::uint8_t>(pdu[0]);
		switch (function) {
			case 1:
				return readBits(Table::Coil, pdu, reply);
			case 2:
				return readBits(Table::DiscreteInput, pdu, reply);
			case 3:
				return readRegisters(Table::Holding, pdu, reply);
			case 4:
				return readRegisters(Table::Input, pdu, reply);
			case 5:
				return writeCoil(pdu, reply);
			case 6:
				return writeRegister(pdu, reply);
			case 15:
				return writeCoils(pdu, reply);
			case 16:
				return writeRegisters(pdu, reply);
			case 43:
				return identify(pdu, reply);
			default:
				return refuse(function, Exception::IllegalFunction, reply);
		}
	}

	// frame is an RTU address, a PDU and its CRC-16; reply holds maxRtuBytes.
	// A frame too short, a CRC that does not match, another device's address
	// or a broadcast gets no reply; a broadcast write runs.
	[[nodiscard]] std::span<const std::byte> serveRtu(std::span<const std::byte> frame,
	                                                  std::span<std::byte> reply) noexcept
	{
		if (frame.size() < 4 || reply.size() < maxRtuBytes)
			return {};
		const auto body = frame.first(frame.size() - 2);
		const auto sent =
		    static_cast<std::uint16_t>(detail::loadLittle(frame.data() + frame.size() - 2, 2));
		if (detail::crc16(body) != sent)
			return {};
		const auto address = std::to_integer<std::uint8_t>(frame[0]);
		if (address == 0) {
			// A broadcast: only a write, and never a reply.
			const auto function = std::to_integer<std::uint8_t>(frame[1]);
			if (function == 5 || function == 6 || function == 15 || function == 16) {
				std::array<std::byte, maxPduBytes> discarded{};
				(void)serve(body.subspan(1), discarded);
			}
			return {};
		}
		if (unit_ != 0 && address != unit_)
			return {};
		const auto written = serve(body.subspan(1), reply.subspan(1, maxPduBytes));
		if (written == 0)
			return {};
		reply[0] = frame[0];
		const auto crc = detail::crc16(reply.first(1 + written));
		reply[1 + written] = std::byte(static_cast<std::uint8_t>(crc));
		reply[2 + written] = std::byte(static_cast<std::uint8_t>(crc >> 8));
		return reply.first(3 + written);
	}

	// adu is an MBAP header and a PDU; reply holds maxTcpBytes. A header with
	// a protocol id other than 0, a length that does not match, or a unit id
	// the server does not answer gets no reply.
	[[nodiscard]] std::span<const std::byte> serveTcp(std::span<const std::byte> adu,
	                                                  std::span<std::byte> reply) noexcept
	{
		if (adu.size() < mbapBytes + 1 || reply.size() < maxTcpBytes)
			return {};
		if (detail::loadBig(adu.data() + 2) != 0 ||
		    detail::loadBig(adu.data() + 4) != adu.size() - 6)
			return {};
		const auto unitId = std::to_integer<std::uint8_t>(adu[6]);
		if (unit_ != 0 && unitId != unit_)
			return {};
		const auto written = serve(adu.subspan(mbapBytes), reply.subspan(mbapBytes));
		if (written == 0)
			return {};
		reply[0] = adu[0];
		reply[1] = adu[1];
		detail::storeBig(reply.data() + 2, 0);
		detail::storeBig(reply.data() + 4, static_cast<std::uint16_t>(written + 1));
		reply[6] = adu[6];
		return reply.first(mbapBytes + written);
	}

private:
	static ModelView view() noexcept
	{
		return map.model();
	}

	static std::uint32_t wireBytesOf(const ModelView& model, PackedId id) noexcept
	{
		const auto type = model.fieldTypeId(id);
		return type && *type < model.types.count ? model.types.data[*type].wireBytes : 0;
	}

	// The value holding the register at offset within a run of a Field of type.
	static detail::Leaf locate(const ModelView& model, const Run& run,
	                           std::uint32_t offset) noexcept
	{
		TypeId found = detail::noEnum;
		if constexpr (hasCalls) {
			if (run.part == Part::Call || run.part == Part::Status)
				return {2 * offset, offset, ScalarCode::U16, 1};
			found = detail::runType(model, run);
		} else {
			const auto field = model.fieldTypeId(run.id);
			found = field ? *field : detail::noEnum;
		}
		if (found == detail::noEnum)
			return {};
		const auto type = &found;
		if (run.scaled()) {
			const auto served = static_cast<ScalarCode>(run.served);
			const auto per = scalarRegisters(served);
			const auto& field = model.types.data[*type];
			const bool array = field.kind == TypeKind::Array;
			const auto& element = array ? model.types.data[field.relatedTypeId] : field;
			const auto index = offset / per;
			return {index * element.wireBytes, index * per, element.scalarCode, per};
		}
		return locateIn(model, *type, offset, 0);
	}

	static detail::Leaf locateIn(const ModelView& model, TypeId id, std::uint32_t offset,
	                             unsigned depth) noexcept
	{
		if (id >= model.types.count || depth > 64)
			return {};
		const auto& type = model.types.data[id];
		switch (type.kind) {
			case TypeKind::Scalar:
				return {0, 0, type.scalarCode, scalarRegisters(type.scalarCode)};
			case TypeKind::Enum: {
				auto leaf = locateIn(model, type.relatedTypeId, offset, depth + 1);
				leaf.enumType = id;
				return leaf;
			}
			case TypeKind::Array: {
				const auto per = map.registersOfType[type.relatedTypeId];
				if (per == 0)
					return {};
				const auto index = offset / per;
				auto leaf = locateIn(model, type.relatedTypeId, offset - index * per, depth + 1);
				leaf.byteOffset += index * model.types.data[type.relatedTypeId].wireBytes;
				leaf.firstRegister += index * per;
				return leaf;
			}
			case TypeKind::Struct: {
				std::uint32_t registers = 0, bytes = 0;
				for (std::uint32_t i = 0; i < type.memberCount; ++i) {
					const auto member = type.memberData[i].typeId;
					const auto count = map.registersOfType[member];
					if (offset < registers + count) {
						auto leaf = locateIn(model, member, offset - registers, depth + 1);
						leaf.byteOffset += bytes;
						leaf.firstRegister += registers;
						if (leaf.owner == detail::noEnum) {
							leaf.owner = id;
							leaf.member = i;
						}
						return leaf;
					}
					registers += count;
					bytes += model.types.data[member].wireBytes;
				}
				return {};
			}
			default:
				return {};
		}
	}

	// The leaf's registers, k = 0 first on the wire.
	static std::uint16_t registerOf(const Run& run, const detail::Leaf& leaf,
	                                const std::byte* value, std::uint32_t k) noexcept
	{
		const auto bits =
		    detail::loadLittle(value + leaf.byteOffset, detail::scalarBytes(leaf.code));
		std::uint64_t served = bits;
		if (run.scaled()) {
			served = detail::servedBits(static_cast<ScalarCode>(run.served),
			                            detail::numberOf(leaf.code, bits) / run.scale);
		} else if (leaf.code == ScalarCode::S8) {
			served = std::uint64_t(detail::signExtend(bits, 1)) & 0xffffu;
		}
		const auto words = leaf.registers;
		const auto shift = map.words == WordOrder::HighWordFirst ? 16 * (words - 1 - k) : 16 * k;
		return static_cast<std::uint16_t>(served >> shift);
	}

	// The registers of a leaf, written into its bytes; false when its type
	// cannot hold the value.
	static bool store(const ModelView& model, const Run& run, const detail::Leaf& leaf,
	                  const std::byte* registers, std::byte* value) noexcept
	{
		std::uint64_t bits = 0;
		for (std::uint32_t k = 0; k < leaf.registers; ++k) {
			const std::uint64_t word = detail::loadBig(registers + 2 * k);
			const auto shift =
			    map.words == WordOrder::HighWordFirst ? 16 * (leaf.registers - 1 - k) : 16 * k;
			bits |= word << shift;
		}
		const auto bytes = detail::scalarBytes(leaf.code);
		if (run.scaled()) {
			const auto served = static_cast<ScalarCode>(run.served);
			std::uint64_t result = 0;
			if (!detail::numberBits(leaf.code, detail::numberOf(served, bits) * run.scale,
			                        result) ||
			    !declared(run, leaf, result))
				return false;
			detail::storeLittle(value + leaf.byteOffset, result, bytes);
			return true;
		}
		switch (leaf.code) {
			case ScalarCode::Bool:
				if (bits > 1)
					return false;
				break;
			case ScalarCode::U8:
				if (bits > 0xff)
					return false;
				break;
			case ScalarCode::S8: {
				const auto wide = detail::signExtend(bits, 2);
				if (wide < -128 || wide > 127)
					return false;
				bits = std::uint64_t(wide) & 0xffu;
				break;
			}
			default:
				break;
		}
		if (!declared(run, leaf, bits))
			return false;
		// An enum takes only the codes of its dictionary.
		if (leaf.enumType != detail::noEnum) {
			const auto& type = model.types.data[leaf.enumType];
			const auto mask =
			    bytes == 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * bytes)) - 1;
			bool known = false;
			for (std::uint32_t i = 0; i < type.enumCount && !known; ++i)
				known = (type.enumData[i].codeBits & mask) == (bits & mask);
			if (!known)
				return false;
		}
		detail::storeLittle(value + leaf.byteOffset, bits, bytes);
		return true;
	}

	// Inside the range the device declares for the value (VL-1), or no range:
	// the device-side twin of a host's check, before the setter runs.
	static bool declared(const Run& run, const detail::Leaf& leaf, std::uint64_t bits) noexcept
	{
		// A request's ranges are its members'; a Field's own range is never a call's.
		if (run.part != Part::Value && leaf.owner == detail::noEnum)
			return true;
		for (std::uint32_t i = 0; i < map.rangeCount; ++i) {
			const auto& range = map.ranges[i];
			const bool mine = leaf.owner == detail::noEnum
			                      ? range.owner == detail::noEnum && range.field == run.id
			                      : range.owner == leaf.owner && range.member == leaf.member;
			if (!mine)
				continue;
			const auto size = detail::scalarBytes(range.code);
			switch (range.code) {
				case ScalarCode::F32: {
					const auto value = std::bit_cast<float>(static_cast<std::uint32_t>(bits));
					return value >= std::bit_cast<float>(static_cast<std::uint32_t>(range.low)) &&
					       value <= std::bit_cast<float>(static_cast<std::uint32_t>(range.high));
				}
				case ScalarCode::F64: {
					const auto value = std::bit_cast<double>(bits);
					return value >= std::bit_cast<double>(range.low) &&
					       value <= std::bit_cast<double>(range.high);
				}
				default:
					if (detail::signedCode(range.code)) {
						const auto value = detail::signExtend(bits, size);
						return value >= detail::signExtend(range.low, size) &&
						       value <= detail::signExtend(range.high, size);
					}
					return bits >= range.low && bits <= range.high;
			}
		}
		return true;
	}

	// The text of a device identification object (function code 43/14).
	std::string_view identityText(std::uint8_t object) const noexcept
	{
		if (object == 0x00)
			return map.vendor;
		return identity_ != nullptr ? identityText_(identity_, object) : std::string_view{};
	}

	// Function code 43/14, Read Device Identification: the objects of a read
	// code from the one asked for, as many as one reply holds.
	std::size_t identify(std::span<const std::byte> pdu, std::span<std::byte> reply) const noexcept
	{
		constexpr std::uint8_t objects[] = {0x00, 0x01, 0x02, 0x06, 0x80};
		constexpr std::size_t inCode[] = {0, 3, 4, 5}; // objects each stream code reads
		if (pdu.size() >= 2 && std::to_integer<std::uint8_t>(pdu[1]) != 0x0e)
			return refuse(43, Exception::IllegalFunction, reply);
		if (pdu.size() != 4)
			return refuse(43, Exception::IllegalDataValue, reply);
		const auto code = std::to_integer<std::uint8_t>(pdu[2]);
		const auto asked = std::to_integer<std::uint8_t>(pdu[3]);
		if (code < 1 || code > 4)
			return refuse(43, Exception::IllegalDataValue, reply);
		std::size_t first = 0, last = 0;
		if (code == 4) {
			while (first < std::size(objects) && objects[first] != asked)
				++first;
			if (first == std::size(objects))
				return refuse(43, Exception::IllegalDataAddress, reply);
			last = first + 1;
		} else {
			last = inCode[code];
			// An object this read code lacks starts it from its first.
			while (first < last && objects[first] != asked)
				++first;
			if (first == last)
				first = 0;
		}
		reply[0] = std::byte{43};
		reply[1] = std::byte{0x0e};
		reply[2] = std::byte(code);
		reply[3] = std::byte{0x83};
		reply[4] = std::byte{0};
		reply[5] = std::byte{0};
		std::size_t at = 7, count = 0;
		for (auto i = first; i < last; ++i) {
			auto text = identityText(objects[i]);
			if (text.size() > 0xff)
				text = std::string_view(text.data(), 0xff);
			if (at + 2 + text.size() > maxPduBytes) {
				reply[4] = std::byte{0xff}; // more follows, from this object
				reply[5] = std::byte(objects[i]);
				break;
			}
			reply[at] = std::byte(objects[i]);
			reply[at + 1] = std::byte(static_cast<std::uint8_t>(text.size()));
			for (std::size_t k = 0; k < text.size(); ++k)
				reply[at + 2 + k] = std::byte(static_cast<std::uint8_t>(text[k]));
			at += 2 + text.size();
			++count;
		}
		reply[6] = std::byte(static_cast<std::uint8_t>(count));
		return at;
	}

	static std::size_t refuse(std::uint8_t function, Exception code,
	                          std::span<std::byte> reply) noexcept
	{
		reply[0] = std::byte(static_cast<std::uint8_t>(function | 0x80u));
		reply[1] = std::byte(static_cast<std::uint8_t>(code));
		return 2;
	}

	static Exception fromWrite(const EncodedWriteResult& result) noexcept
	{
		if (result.dispatch == DispatchStatus::InvalidPayload)
			return Exception::IllegalDataValue;
		if (result.dispatch != DispatchStatus::Ok)
			return Exception::ServerDeviceFailure;
		switch (result.endpointStatus) {
			case WriteResult::Applied:
				return Exception::None;
			case WriteResult::InvalidValue:
				return Exception::IllegalDataValue;
			case WriteResult::Busy:
				return Exception::ServerDeviceBusy;
			case WriteResult::ReadOnly:
			case WriteResult::NotFound:
				return Exception::IllegalDataAddress;
			default:
				return Exception::ServerDeviceFailure;
		}
	}

	// Every address of [start, end) in table maps to a run; for a write, to a
	// writable run, with whole values at both ends of each.
	Exception covered(const ModelView& model, Table table, std::uint32_t start, std::uint32_t end,
	                  bool writing) const noexcept
	{
		for (auto address = start; address < end;) {
			const auto* run = map.find(table, address);
			if (run == nullptr || (writing && !run->writable()))
				return Exception::IllegalDataAddress;
			const auto stop = std::min<std::uint32_t>(run->end(), end);
			// A call's request and its number are written together, whole.
			if (hasCalls && writing && (run->part == Part::Request || run->part == Part::Call)) {
				const auto* slot = map.call(*run);
				if (slot == nullptr)
					return Exception::IllegalDataAddress;
				const auto request = requestRegisters(*slot);
				const std::uint32_t first =
				    run->part == Part::Request ? run->address : run->address - request;
				const std::uint32_t last = run->part == Part::Request ? run->end() + 1 : run->end();
				if (start > first || end < last)
					return Exception::IllegalDataAddress;
			}
			if (writing && table != Table::Coil) {
				const auto first = address - run->address, last = stop - run->address;
				if (locate(model, *run, first).firstRegister != first ||
				    (last != run->count && locate(model, *run, last).firstRegister != last))
					return Exception::IllegalDataAddress;
			}
			address = stop;
		}
		return Exception::None;
	}

	bool readField(const ModelView& model, PackedId id) noexcept
	{
		const auto result = model.fields.readEncoded(id, std::span<std::byte>(value_), workspace_);
		return result.dispatch == DispatchStatus::Ok;
	}

	static std::uint32_t requestRegisters(const CallSlot& slot) noexcept
	{
		return slot.request < map.registersOfType.size() ? map.registersOfType[slot.request] : 0;
	}

	std::uint32_t slotIndex(const CallSlot& slot) const noexcept
	{
		return static_cast<std::uint32_t>(&slot - map.calls.data());
	}

	// The bytes a run's registers are read from: a Field's value through its
	// getter; a call's stored request or response; its number and its code,
	// two u16 little-endian words. nullptr when the getter fails.
	const std::byte* load(const ModelView& model, const Run& run) noexcept
	{
		if constexpr (hasCalls) {
			if (run.part != Part::Value) {
				const auto* slot = map.call(run);
				if (slot == nullptr)
					return nullptr;
				auto& store = calls_;
				const auto& state = store.states[slotIndex(*slot)];
				switch (run.part) {
					case Part::Request:
						return store.data.data() + slot->requestAt;
					case Part::Response:
						return store.data.data() + slot->responseAt;
					default:
						detail::storeLittle(store.word.data(), state.number, 2);
						detail::storeLittle(store.word.data() + 2,
						                    static_cast<std::uint16_t>(state.code), 2);
						return store.word.data();
				}
			}
		}
		return readField(model, run.id) ? value_.data() : nullptr;
	}

	static Exception fromCode(CallCode code) noexcept
	{
		switch (code) {
			case CallCode::Busy:
				return Exception::ServerDeviceBusy;
			case CallCode::Failed:
				return Exception::ServerDeviceFailure;
			case CallCode::InvalidArgument:
				return Exception::IllegalDataValue;
			default:
				return Exception::None;
		}
	}

	static CallCode codeOf(const EncodedCommandResult& result) noexcept
	{
		if (result.dispatch == DispatchStatus::InvalidPayload)
			return CallCode::InvalidArgument;
		if (result.dispatch != DispatchStatus::Ok)
			return CallCode::Failed;
		switch (result.endpointStatus) {
			case CommandResult::Executed:
				return CallCode::Done;
			case CommandResult::Accepted:
				return CallCode::Accepted;
			case CommandResult::ArgumentCountMismatch:
			case CommandResult::InvalidValue:
				return CallCode::InvalidArgument;
			case CommandResult::Busy:
				return CallCode::Busy;
			default:
				return CallCode::Failed;
		}
	}

	static CallCode codeOf(const EncodedCallResult& result, std::uint32_t expected) noexcept
	{
		if (result.dispatch == DispatchStatus::InvalidPayload)
			return CallCode::InvalidArgument;
		if (result.dispatch != DispatchStatus::Ok)
			return CallCode::Failed;
		switch (result.endpointStatus) {
			case ServiceStatus::Ok:
				return result.written == expected ? CallCode::Done : CallCode::Failed;
			case ServiceStatus::InvalidArgument:
				return CallCode::InvalidArgument;
			case ServiceStatus::Busy:
				return CallCode::Busy;
			default:
				return CallCode::Failed;
		}
	}

	// A write of a call number: the call runs with the request taken in,
	// once per new number; the same number again answers as it did.
	Exception call(const ModelView& model, const Run& run, std::uint16_t number) noexcept
	{
		const auto* slot = map.call(run);
		if (slot == nullptr)
			return Exception::IllegalDataAddress;
		auto& state = calls_.states[slotIndex(*slot)];
		if (state.code != CallCode::None && state.number == number)
			return fromCode(state.code);
		const std::span<const std::byte> request(value_.data(), slot->requestBytes);
		std::copy(request.begin(), request.end(), calls_.data.begin() + slot->requestAt);
		const std::span<std::byte> response(calls_.data.data() + slot->responseAt,
		                                    slot->responseBytes);
		CallCode code = CallCode::Failed;
		if (slot->category == Category::Command) {
			code = codeOf(model.commands.executeEncoded(slot->id, request, workspace_));
		} else {
			code = codeOf(model.services.callEncoded(slot->id, request, response, workspace_),
			              slot->responseBytes);
			if (code != CallCode::Done)
				std::fill(response.begin(), response.end(), std::byte{0});
		}
		state.number = number;
		state.code = code;
		return fromCode(code);
	}

	std::size_t readBits(Table table, std::span<const std::byte> pdu,
	                     std::span<std::byte> reply) noexcept
	{
		const auto function = std::to_integer<std::uint8_t>(pdu[0]);
		if (pdu.size() != 5)
			return refuse(function, Exception::IllegalDataValue, reply);
		const std::uint32_t start = detail::loadBig(pdu.data() + 1),
		                    quantity = detail::loadBig(pdu.data() + 3);
		if (quantity < 1 || quantity > 2000)
			return refuse(function, Exception::IllegalDataValue, reply);
		if (start + quantity > 0x10000u)
			return refuse(function, Exception::IllegalDataAddress, reply);
		const auto model = view();
		if (const auto why = covered(model, table, start, start + quantity, false);
		    why != Exception::None)
			return refuse(function, why, reply);
		const auto count = (quantity + 7) / 8;
		std::fill(reply.begin() + 2, reply.begin() + 2 + count, std::byte{0});
		for (std::uint32_t i = 0; i < quantity; ++i) {
			const auto* run = map.find(table, start + i);
			if (!readField(model, run->id))
				return refuse(function, Exception::ServerDeviceFailure, reply);
			if (value_[0] != std::byte{0})
				reply[2 + i / 8] |= std::byte(static_cast<std::uint8_t>(1u << (i % 8)));
		}
		reply[0] = pdu[0];
		reply[1] = std::byte(static_cast<std::uint8_t>(count));
		return 2 + count;
	}

	std::size_t readRegisters(Table table, std::span<const std::byte> pdu,
	                          std::span<std::byte> reply) noexcept
	{
		const auto function = std::to_integer<std::uint8_t>(pdu[0]);
		if (pdu.size() != 5)
			return refuse(function, Exception::IllegalDataValue, reply);
		const std::uint32_t start = detail::loadBig(pdu.data() + 1),
		                    quantity = detail::loadBig(pdu.data() + 3);
		if (quantity < 1 || quantity > 125)
			return refuse(function, Exception::IllegalDataValue, reply);
		if (start + quantity > 0x10000u)
			return refuse(function, Exception::IllegalDataAddress, reply);
		const auto model = view();
		if (const auto why = covered(model, table, start, start + quantity, false);
		    why != Exception::None)
			return refuse(function, why, reply);
		std::byte* out = reply.data() + 2;
		for (auto address = start; address < start + quantity;) {
			const auto* run = map.find(table, address);
			const auto stop = std::min<std::uint32_t>(run->end(), start + quantity);
			// One getter call per Field, however many of its registers.
			const std::byte* source = load(model, *run);
			if (source == nullptr)
				return refuse(function, Exception::ServerDeviceFailure, reply);
			for (; address < stop; ++address, out += 2) {
				const auto offset = address - run->address;
				const auto leaf = locate(model, *run, offset);
				detail::storeBig(out, registerOf(*run, leaf, source, offset - leaf.firstRegister));
			}
		}
		reply[0] = pdu[0];
		reply[1] = std::byte(static_cast<std::uint8_t>(2 * quantity));
		return 2 + 2 * quantity;
	}

	// Writes registers [start, start + quantity) of the holding table from data.
	Exception putRegisters(std::uint32_t start, std::uint32_t quantity,
	                       const std::byte* data) noexcept
	{
		const auto model = view();
		if (const auto why = covered(model, Table::Holding, start, start + quantity, true);
		    why != Exception::None)
			return why;
		for (auto address = start; address < start + quantity;) {
			const auto* run = map.find(Table::Holding, address);
			const auto stop = std::min<std::uint32_t>(run->end(), start + quantity);
			if constexpr (hasCalls) {
				if (run->part == Part::Call) {
					if (const auto why =
					        call(model, *run, detail::loadBig(data + 2 * (address - start)));
					    why != Exception::None)
						return why;
					address = stop;
					continue;
				}
				if (run->part == Part::Request) {
					// The request taken in whole, checked as a write is; it
					// runs with the call number that follows.
					std::fill(value_.begin(), value_.end(), std::byte{0});
					while (address < stop) {
						const auto offset = address - run->address;
						const auto leaf = locate(model, *run, offset);
						if (!store(model, *run, leaf, data + 2 * (address - start), value_.data()))
							return Exception::IllegalDataValue;
						address += leaf.registers;
					}
					continue;
				}
			}
			const auto bytes = wireBytesOf(model, run->id);
			// A write that covers the whole Field needs no read first.
			if ((address != run->address || stop != run->end()) && !readField(model, run->id))
				return Exception::ServerDeviceFailure;
			while (address < stop) {
				const auto offset = address - run->address;
				const auto leaf = locate(model, *run, offset);
				if (!store(model, *run, leaf, data + 2 * (address - start), value_.data()))
					return Exception::IllegalDataValue;
				address += leaf.registers;
			}
			const auto written = model.fields.writeEncoded(
			    run->id, std::span<const std::byte>(value_.data(), bytes), workspace_);
			if (const auto why = fromWrite(written); why != Exception::None)
				return why;
		}
		return Exception::None;
	}

	Exception putCoil(std::uint32_t address, bool on) noexcept
	{
		const auto model = view();
		const auto* run = map.find(Table::Coil, address);
		if (run == nullptr || !run->writable())
			return Exception::IllegalDataAddress;
		value_[0] = on ? std::byte{1} : std::byte{0};
		return fromWrite(model.fields.writeEncoded(
		    run->id, std::span<const std::byte>(value_.data(), 1), workspace_));
	}

	std::size_t writeRegister(std::span<const std::byte> pdu, std::span<std::byte> reply) noexcept
	{
		if (pdu.size() != 5)
			return refuse(6, Exception::IllegalDataValue, reply);
		const auto why = putRegisters(detail::loadBig(pdu.data() + 1), 1, pdu.data() + 3);
		if (why != Exception::None)
			return refuse(6, why, reply);
		std::copy(pdu.begin(), pdu.end(), reply.begin());
		return 5;
	}

	std::size_t writeRegisters(std::span<const std::byte> pdu, std::span<std::byte> reply) noexcept
	{
		if (pdu.size() < 6)
			return refuse(16, Exception::IllegalDataValue, reply);
		const std::uint32_t start = detail::loadBig(pdu.data() + 1),
		                    quantity = detail::loadBig(pdu.data() + 3);
		const auto count = std::to_integer<std::uint32_t>(pdu[5]);
		if (quantity < 1 || quantity > 123 || count != 2 * quantity || pdu.size() != 6 + count)
			return refuse(16, Exception::IllegalDataValue, reply);
		if (start + quantity > 0x10000u)
			return refuse(16, Exception::IllegalDataAddress, reply);
		if (const auto why = putRegisters(start, quantity, pdu.data() + 6); why != Exception::None)
			return refuse(16, why, reply);
		std::copy(pdu.begin(), pdu.begin() + 5, reply.begin());
		return 5;
	}

	std::size_t writeCoil(std::span<const std::byte> pdu, std::span<std::byte> reply) noexcept
	{
		if (pdu.size() != 5)
			return refuse(5, Exception::IllegalDataValue, reply);
		const auto value = detail::loadBig(pdu.data() + 3);
		if (value != 0xff00u && value != 0)
			return refuse(5, Exception::IllegalDataValue, reply);
		if (const auto why = putCoil(detail::loadBig(pdu.data() + 1), value != 0);
		    why != Exception::None)
			return refuse(5, why, reply);
		std::copy(pdu.begin(), pdu.end(), reply.begin());
		return 5;
	}

	std::size_t writeCoils(std::span<const std::byte> pdu, std::span<std::byte> reply) noexcept
	{
		if (pdu.size() < 6)
			return refuse(15, Exception::IllegalDataValue, reply);
		const std::uint32_t start = detail::loadBig(pdu.data() + 1),
		                    quantity = detail::loadBig(pdu.data() + 3);
		const auto count = std::to_integer<std::uint32_t>(pdu[5]);
		if (quantity < 1 || quantity > 1968 || count != (quantity + 7) / 8 ||
		    pdu.size() != 6 + count)
			return refuse(15, Exception::IllegalDataValue, reply);
		if (start + quantity > 0x10000u)
			return refuse(15, Exception::IllegalDataAddress, reply);
		if (const auto why = covered(view(), Table::Coil, start, start + quantity, true);
		    why != Exception::None)
			return refuse(15, why, reply);
		for (std::uint32_t i = 0; i < quantity; ++i) {
			const bool on = (std::to_integer<unsigned>(pdu[6 + i / 8]) >> (i % 8)) & 1u;
			if (const auto why = putCoil(start + i, on); why != Exception::None)
				return refuse(15, why, reply);
		}
		std::copy(pdu.begin(), pdu.begin() + 5, reply.begin());
		return 5;
	}

	alignas(std::max_align_t) std::array<std::byte, valueBytes> value_{};
	WorkspaceStorage<scratchBytes> workspace_{};

	// Every call's last number and code, and its request and response bytes;
	// nothing for a map without Commands or Services.
	struct CallState {
		std::uint16_t number = 0;
		CallCode code = CallCode::None;
	};

	struct CallStore {
		std::array<CallState, callSlots> states{};
		alignas(std::max_align_t) std::array<std::byte, callBytes> data{};
		std::array<std::byte, 4> word{};
	};

	struct NoCalls {};

	[[no_unique_address]] std::conditional_t<hasCalls, CallStore, NoCalls> calls_{};
	bool serving_ = true;
	std::uint8_t unit_ = map.unitId;
	std::uint16_t port_ = 0;
	// The device's identity function code 43/14 reads; none until set.
	const void* identity_ = nullptr;
	std::string_view (*identityText_)(const void*, std::uint8_t) noexcept = nullptr;
	File file_{*this};
};

} // namespace telemetry::modbus

#endif // TELEMETRY_INTEGRATION_MODBUS_SERVER_HPP
