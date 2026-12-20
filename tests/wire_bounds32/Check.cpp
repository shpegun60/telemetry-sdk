/*
 * @file Check.cpp
 * @brief Parsers fed corrupted lengths and counters whose old arithmetic wrapped a 32-bit size_t.
 * SPDX-License-Identifier: MIT
 *
 * Each case has a length or count that made `offset + length` or `size * count` wrap to a small
 * value on a 32-bit size_t (so the old check passed and the parser read past the buffer), and one
 * that is only just past the buffer. Built for a 32-bit target (run.py: arm-none-eabi-g++ under
 * qemu-arm) a wrap is caught; on a 64-bit host the same cases still run, as plain bounds checks.
 */
#include <telemetry/modbus/Map.hpp>
#include <wire/IdentityWire.hpp>
#include <wire/ModbusMapWire.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#ifdef __arm__
extern "C" void* memset(void* to, int value, std::size_t n)
{
	auto* p = static_cast<unsigned char*>(to);
	while (n--)
		*p++ = static_cast<unsigned char>(value);
	return to;
}

extern "C" void* memcpy(void* to, const void* from, std::size_t n)
{
	auto* p = static_cast<unsigned char*>(to);
	const auto* q = static_cast<const unsigned char*>(from);
	while (n--)
		*p++ = *q++;
	return to;
}

extern "C" void* memmove(void* to, const void* from, std::size_t n)
{
	auto* p = static_cast<unsigned char*>(to);
	const auto* q = static_cast<const unsigned char*>(from);
	if (p < q)
		while (n--)
			*p++ = *q++;
	else
		while (n--)
			p[n] = q[n];
	return to;
}

extern "C" int memcmp(const void* a, const void* b, std::size_t n)
{
	const auto* p = static_cast<const unsigned char*>(a);
	const auto* q = static_cast<const unsigned char*>(b);
	for (; n; --n, ++p, ++q)
		if (*p != *q)
			return *p < *q ? -1 : 1;
	return 0;
}

extern "C" std::size_t strlen(const char* s)
{
	std::size_t n = 0;
	while (s[n])
		++n;
	return n;
}
#else
#include <cstdio>
#endif

namespace {
int failures = 0, checks = 0;

void check(bool ok, const char* what)
{
	++checks;
	if (ok)
		return;
	++failures;
#ifdef __arm__
	register long r7 asm("r7") = 4;
	register long r0 asm("r0") = 2;
	register const char* r1 asm("r1") = what;
	register long r2 asm("r2") = static_cast<long>(strlen(what));
	asm volatile("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2) : "memory");
#else
	std::printf("FAIL %s\n", what);
#endif
}

namespace mm = telemetry::protocol::modbus_map;
namespace id = telemetry::protocol::identity;

void put(std::byte* at, std::uint32_t value, unsigned width)
{
	for (unsigned i = 0; i < width; ++i)
		at[i] = std::byte(value >> (8 * i));
}

// A modbus.bin of `entries` zeroed entries after a header that claims `count`.
mm::Problem mapWith(std::uint8_t version, std::size_t entries, std::uint32_t count)
{
	const std::size_t entry = version == 1 ? mm::entryBytesV1 : mm::entryBytes;
	std::array<std::byte, mm::headerBytes + 3 * mm::entryBytes> bytes{};
	bytes[0] = std::byte{'T'};
	bytes[1] = std::byte{'M'};
	bytes[2] = std::byte{'B'};
	bytes[3] = std::byte{'1'};
	bytes[4] = std::byte{version};
	put(bytes.data() + 12, count, 4);
	mm::Header header;
	return mm::parse(std::span<const std::byte>{bytes}.first(mm::headerBytes + entry * entries),
	                 header);
}

void modbusMap()
{
	// 32 * 0x08000001 and 24 * 0x20000001 are 2^32 + one entry: the old sum was the file's size.
	check(mapWith(2, 1, 0x08000001u) == mm::Problem::Size, "map v2 count wraps to one entry");
	check(mapWith(1, 1, 0x20000001u) == mm::Problem::Size, "map v1 count wraps to one entry");
	check(mapWith(2, 0, 0x08000000u) == mm::Problem::Size, "map v2 count wraps to no entry");
	check(mapWith(2, 1, 2) == mm::Problem::Size, "map v2 one entry past the buffer");
	check(mapWith(1, 1, 2) == mm::Problem::Size, "map v1 one entry past the buffer");
	check(mapWith(2, 1, 0xffffffffu) == mm::Problem::Size, "map v2 count UINT32_MAX");
	check(mapWith(2, 0, 0) == mm::Problem::Hash, "map v2 empty passes the size check");
}

// An identity.bin whose second text claims `length` bytes.
id::Problem identityWith(std::uint16_t length)
{
	std::array<std::byte, 64> bytes{};
	bytes[0] = std::byte{'T'};
	bytes[1] = std::byte{'I'};
	bytes[2] = std::byte{'D'};
	bytes[3] = std::byte{'1'};
	put(bytes.data() + 4, 1, 2);
	put(bytes.data() + 8, 20, 2);
	put(bytes.data() + 10, 4, 2);
	std::size_t at = id::headerBytes;
	put(bytes.data() + at, 1, 2);
	bytes[at + 2] = std::byte{'a'};
	at += 3;
	put(bytes.data() + at, length, 2);
	id::Identity out;
	return id::parse(std::span<const std::byte>{bytes}.first(20), out);
}

void identity()
{
	check(identityWith(0xffff) == id::Problem::Truncated, "identity text length 0xffff");
	check(identityWith(0xfffd) == id::Problem::Truncated, "identity text length near 16 bits");
	check(identityWith(20 - 17 + 1) == id::Problem::Truncated, "identity text one past the end");
}

// An attribute area: one attribute whose length is `length`, with `tail` bytes after its header.
std::size_t rangeFor(std::uint32_t length, std::size_t tail)
{
	std::array<std::byte, 16> area{};
	area[0] = std::byte{telemetry::descriptor::rangeTag};
	put(area.data() + 1, length, 4);
	return telemetry::modbus::detail::rangeValue(std::span<const std::byte>{area}.first(5 + tail))
	    .size();
}

void rangeArea()
{
	// 5 + 0xfffffffb and 5 + 0xffffffff wrap to 0 and 4: the old check passed and subspan overran.
	check(rangeFor(0xfffffffbu, 3) == 0, "range length wraps the end to 0");
	check(rangeFor(0xffffffffu, 3) == 0, "range length UINT32_MAX");
	check(rangeFor(4, 3) == 0, "range one byte past the area");
	check(rangeFor(3, 3) == 3, "range exactly to the end is kept");
}
} // namespace

#ifdef __arm__
extern "C" [[noreturn]] void _start()
{
	modbusMap();
	identity();
	rangeArea();
	register long r7 asm("r7") = 1;
	register long r0 asm("r0") = failures != 0 ? 1 : (checks > 0 ? 0 : 2);
	asm volatile("svc 0" ::"r"(r7), "r"(r0));
	for (;;) {
	}
}
#else
int main()
{
	modbusMap();
	identity();
	rangeArea();
	std::printf("wire_bounds32 checks=%d failures=%d sizeof(size_t)=%zu\n", checks, failures,
	            sizeof(std::size_t));
	return failures != 0;
}
#endif
