/*
 * @file Discovery.cpp
 * @brief The portable discovery a client on a microcontroller runs before admission, heap trapped.
 * SPDX-License-Identifier: MIT
 *
 * A real DeviceServer answers whole frames, as over a COBS UART; the
 * descriptor lands in a caller's buffer or in storage a hook hands out; every
 * listed path reaches the Listed hook; the refusals a small client meets are
 * named; and the C++ heap is trapped for the whole run. Built with
 * -DDISCOVERY_HEAP_CONTROL it allocates once, to prove the trap is live.
 */
#include <integration/files/Discovery.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <telemetry/Telemetry.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <new>
#include <string_view>

[[noreturn]] static void heapDetected() noexcept
{
	std::fputs("runtime heap allocation refused\n", stderr);
	std::_Exit(86);
}

void* operator new(std::size_t)
{
	heapDetected();
}

void* operator new[](std::size_t)
{
	heapDetected();
}

void* operator new(std::size_t, std::align_val_t)
{
	heapDetected();
}

void* operator new[](std::size_t, std::align_val_t)
{
	heapDetected();
}

void* operator new(std::size_t, const std::nothrow_t&) noexcept
{
	heapDetected();
}

void* operator new[](std::size_t, const std::nothrow_t&) noexcept
{
	heapDetected();
}

void operator delete(void*) noexcept
{
	heapDetected();
}

void operator delete[](void*) noexcept
{
	heapDetected();
}

void operator delete(void*, std::size_t) noexcept
{
	heapDetected();
}

void operator delete[](void*, std::size_t) noexcept
{
	heapDetected();
}

namespace {
namespace rc = resource::protocol::client;
namespace many = telemetry::protocol::encoded::read_many;
namespace batch = telemetry::protocol::encoded::batch;
namespace ew = telemetry::protocol::encoded;
using Discovery = telemetry::integration::files::DescriptorDiscovery;
using Refusal = Discovery::Refusal;
using Input = std::span<const std::byte>;
using Op = resource::protocol::Op;
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Discovery check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

std::uint32_t served = 42;
std::uint16_t count = 7;
constexpr telemetry::Model model{
    telemetry::group("test", telemetry::field("Value", served), telemetry::field("Count", count))};
using Device = telemetry::integration::tcp::DeviceServer<model>;
constexpr auto descriptorBytes = Device::packedDescriptor.size();

// The paths the Listed hook saw, copied into fixed storage.
struct Paths {
	std::array<std::array<char, 48>, 16> text{};
	std::array<std::size_t, 16> length{};
	std::size_t count = 0, calls = 0;

	bool has(std::string_view path) const noexcept
	{
		for (std::size_t i = 0; i < count; ++i)
			if (std::string_view{text[i].data(), length[i]} == path)
				return true;
		return false;
	}

	static void record(void* context, std::string_view path) noexcept
	{
		auto& self = *static_cast<Paths*>(context);
		++self.calls;
		if (self.count < self.text.size() && path.size() <= self.text[0].size()) {
			std::copy(path.begin(), path.end(), self.text[self.count].begin());
			self.length[self.count++] = path.size();
		}
	}
};

// A Storage hook that hands out a fixed array and records what it was asked.
struct Hooked {
	std::array<std::byte, 2048> bytes{};
	std::size_t asked = 0, calls = 0;

	static std::span<std::byte> storage(void* context, std::size_t size) noexcept
	{
		auto& self = *static_cast<Hooked*>(context);
		++self.calls;
		self.asked = size;
		return size <= self.bytes.size() ? std::span<std::byte>{self.bytes}.first(size)
		                                 : std::span<std::byte>{};
	}
};

// One discovery against a device that answers whole frames.
bool drive(Discovery& discovery, Device& device)
{
	for (unsigned step = 0; step < 64 && !discovery.complete(); ++step) {
		std::array<std::byte, 32> frame{};
		const auto built = discovery.request(frame);
		CHECK(built.status == rc::BuildStatus::Ok);
		const auto fed = device.receiveFrame(Input{frame}.first(built.written));
		CHECK(fed.status == telemetry::integration::tcp::Status::Ready);
		std::array<std::byte, 1024> reply{};
		const auto out = device.outgoing(0);
		CHECK(out.size() <= reply.size());
		std::copy(out.begin(), out.end(), reply.begin());
		device.sent();
		if (!discovery.accept(Input{reply}.first(out.size())))
			return false;
	}
	return discovery.complete();
}

bool sameDescriptor(Input bytes)
{
	return bytes.size() == descriptorBytes &&
	       std::equal(bytes.begin(), bytes.end(), Device::packedDescriptor.begin());
}

// Hand-made replies, for what a DeviceServer never sends.
struct Reply {
	std::array<std::byte, 256> bytes{};
	std::size_t size = 0;

	Input view() const noexcept
	{
		return Input{bytes}.first(size);
	}
};

template<class T>
void store(std::span<std::byte> bytes, std::size_t offset, T value)
{
	for (std::size_t i = 0; i < sizeof(T); ++i)
		bytes[offset + i] = std::byte((std::uint64_t(value) >> (8 * i)) & 0xffu);
}

Reply list(resource::Cursor next, bool eof, std::initializer_list<std::string_view> paths)
{
	Reply reply;
	auto payload =
	    std::span<std::byte>{reply.bytes}.subspan(resource::protocol::wire::chunkReplyHeaderSize);
	std::size_t used = 0;
	for (const auto path : paths) {
		store(payload, used, static_cast<std::uint16_t>(path.size()));
		for (std::size_t i = 0; i < path.size(); ++i)
			payload[used + 2 + i] = std::byte(static_cast<unsigned char>(path[i]));
		used += 2 + path.size();
	}
	reply.bytes[0] = std::byte(resource::Status::Ok);
	store(std::span<std::byte>{reply.bytes}, 1, next);
	reply.bytes[9] = std::byte(eof);
	store(std::span<std::byte>{reply.bytes}, 10, static_cast<std::uint16_t>(used));
	reply.size = resource::protocol::wire::chunkReplyHeaderSize + used;
	return reply;
}

Reply stat(resource::FileSize size)
{
	Reply reply;
	reply.bytes[0] = std::byte(resource::Status::Ok);
	store(std::span<std::byte>{reply.bytes}, 1, size);
	reply.bytes[5] = std::byte(resource::FileFlag::Readable);
	reply.size = resource::protocol::wire::statReplySize;
	return reply;
}

// The profile TCP serves, on a frame link, into a caller's buffer: the
// session the client asked for, both capability records, and every path.
void encodedProfile()
{
	Device device;
	std::array<std::byte, 2048> buffer{};
	Paths paths;
	Discovery discovery;
	discovery.useBuffer(buffer);
	discovery.setListed(&Paths::record, &paths);
	CHECK(!discovery.complete() && discovery.operation() == Op::List &&
	      discovery.descriptor().empty());
	discovery.resetOptionalEncoded(9);
	CHECK(drive(discovery, device) && !discovery.epochSession() && discovery.listed());
	CHECK(discovery.refusal() == Refusal::None);
	CHECK(sameDescriptor(discovery.descriptor()) && discovery.descriptor().data() == buffer.data());
	CHECK(discovery.descriptorReceived() == descriptorBytes &&
	      discovery.descriptorTotal() == descriptorBytes);
	const auto readMany = many::parseCapability(discovery.capability());
	CHECK(readMany && readMany.value.session == 9);
	const auto batched = batch::parseCapability(discovery.batchCapability());
	CHECK(batched && batched.value.session == 9 &&
	      batched.value.fingerprint == Device::descriptor.fingerprint());
	CHECK(device.session() == 9);
	CHECK(paths.calls == paths.count && paths.count >= 4);
	for (const auto path : {"/telemetry/descriptor.bin", "/telemetry/session.bin",
	                        "/telemetry/read-many.bin", "/telemetry/batch.bin"})
		CHECK(paths.has(path));
	// Nothing more to ask once complete; another reply is a protocol error.
	std::array<std::byte, 32> frame{};
	CHECK(discovery.request(frame).status != rc::BuildStatus::Ok);

	// A Field read under the session the discovery wrote is answered.
	std::array<std::byte, ew::headerBytes> read{};
	ew::Header header{};
	header.session = 9;
	header.requestId = 1;
	header.endpoint = telemetry::idOf<model, "test/Value">();
	header.expectedResponseBytes = 4;
	CHECK(ew::writeHeader(read, header) == ew::Status::Ok);
	CHECK(device.receiveFrame(read).status == telemetry::integration::tcp::Status::Ready);
	const auto reply = ew::parse(device.outgoing(0));
	CHECK(reply && reply.header.session == 9 && reply.payload.size() == 4 &&
	      reply.payload[0] == std::byte{42});
	device.sent();

	// A copy shares the storage and keeps its own capability records; the
	// original starting over leaves the copy as it was.
	const Discovery copy = discovery;
	discovery.reset();
	CHECK(!discovery.complete() && discovery.descriptor().empty() &&
	      discovery.capability().empty());
	CHECK(copy.complete() && sameDescriptor(copy.descriptor()));
	CHECK(many::parseCapability(copy.capability()).value.session == 9);

	// The hooks stay across a reset: the Descriptor alone, with no capability.
	paths = Paths{};
	CHECK(drive(discovery, device) && sameDescriptor(discovery.descriptor()));
	CHECK(discovery.capability().empty() && discovery.batchCapability().empty() &&
	      paths.has("/telemetry/descriptor.bin"));
}

// The descriptor's storage: a hook asked once with its size, a buffer too
// small, no storage at all.
void storage()
{
	{
		Device device;
		Hooked hooked;
		Discovery discovery;
		discovery.setStorage(&Hooked::storage, &hooked);
		discovery.resetSerial(3);
		CHECK(drive(discovery, device) && device.session() == 3);
		CHECK(hooked.calls == 1 && hooked.asked == descriptorBytes);
		CHECK(sameDescriptor(discovery.descriptor()) &&
		      discovery.descriptor().data() == hooked.bytes.data());
		// A buffer replaces the hook.
		std::array<std::byte, 2048> buffer{};
		discovery.useBuffer(buffer);
		discovery.reset();
		CHECK(drive(discovery, device) && hooked.calls == 1 &&
		      discovery.descriptor().data() == buffer.data());
	}
	{
		Device device;
		std::array<std::byte, 64> small{};
		static_assert(descriptorBytes > 64);
		Discovery discovery;
		discovery.useBuffer(small);
		discovery.reset();
		CHECK(!drive(discovery, device));
		CHECK(discovery.refusal() == Refusal::DescriptorSize &&
		      discovery.descriptorSize() == descriptorBytes);
		CHECK(discovery.listed() && discovery.descriptor().empty() &&
		      discovery.descriptorReceived() == 0);
	}
	{
		Device device;
		Discovery discovery;
		discovery.reset();
		CHECK(!drive(discovery, device) && discovery.refusal() == Refusal::DescriptorSize);
	}
}

// What a device can get wrong, named: no descriptor, one listed twice, a
// descriptor longer than its Stat, a required capability missing.
void refusals()
{
	std::array<std::byte, 128> buffer{};
	Discovery discovery;
	discovery.useBuffer(buffer);

	discovery.reset();
	CHECK(!discovery.accept(list(1, true, {"/logs/events.csv"}).view()));
	CHECK(discovery.refusal() == Refusal::NoDescriptor && discovery.listed());

	discovery.reset();
	CHECK(!discovery.accept(
	    list(2, true, {"/telemetry/descriptor.bin", "/telemetry/descriptor.bin"}).view()));
	CHECK(discovery.refusal() == Refusal::Protocol);

	// A device with no ReadMany is not refused here; requiring it is the caller's.
	discovery.resetSerial(1);
	CHECK(discovery.accept(list(1, true, {"/telemetry/descriptor.bin"}).view()));
	CHECK(discovery.refusal() == Refusal::None);

	discovery.reset();
	CHECK(discovery.accept(list(1, true, {"/telemetry/descriptor.bin"}).view()));
	CHECK(discovery.accept(stat(64).view()) && discovery.operation() == Op::Read);
	Reply longer;
	longer.bytes[0] = std::byte(resource::Status::Ok);
	store(std::span<std::byte>{longer.bytes}, 1, resource::Cursor{65});
	longer.bytes[9] = std::byte{1};
	store(std::span<std::byte>{longer.bytes}, 10, std::uint16_t{65});
	longer.size = resource::protocol::wire::chunkReplyHeaderSize + 65;
	CHECK(!discovery.accept(longer.view()) && discovery.refusal() == Refusal::DescriptorLength);
	CHECK(discovery.descriptorReceived() == 0 && discovery.descriptorTotal() == 64);

	// A size outside what any client accepts is refused before storage is asked.
	discovery.reset();
	CHECK(discovery.accept(list(1, true, {"/telemetry/descriptor.bin"}).view()));
	CHECK(!discovery.accept(stat(telemetry::Limits::maxDescriptorBytes + 1).view()));
	CHECK(discovery.refusal() == Refusal::DescriptorSize &&
	      discovery.descriptorSize() == telemetry::Limits::maxDescriptorBytes + 1);
}
} // namespace

int main()
{
#ifdef DISCOVERY_HEAP_CONTROL
	auto* volatile probe = new int(1);
	(void)probe;
#endif
	encodedProfile();
	storage();
	refusals();
	std::printf("Discovery: %u checks, 0 failures\n", checks);
}
