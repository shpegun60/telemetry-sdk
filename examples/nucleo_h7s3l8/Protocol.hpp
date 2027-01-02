/**
 * @file Protocol.hpp
 * @brief The Model served by the SDK DeviceServer, one frame at a time: the read-only
 *        demonstration, or the one of my_device/MyDevice.hpp.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_PROTOCOL_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_PROTOCOL_HPP
#pragma once
#include <integration/tcp/DeviceServer.hpp>
#include <integration/telemetry/v3/IdentityFile.hpp>
#include <resource/BytesFile.hpp>
#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>

#ifndef TELEMETRY_NUCLEO_READ_MANY
#define TELEMETRY_NUCLEO_READ_MANY 0
#endif
#ifndef TELEMETRY_NUCLEO_MY_DEVICE
#define TELEMETRY_NUCLEO_MY_DEVICE 0
#endif
#if TELEMETRY_NUCLEO_MY_DEVICE
#if TELEMETRY_NUCLEO_READ_MANY
#error "Choose the ReadMany fixture or MyDevice.hpp, not both"
#endif
#include <MyDevice.hpp>
#endif

namespace nucleo_demo {
struct Voltage {
	float Ua, Ub, Uc;
};
enum class Mode : std::int16_t {
	Idle = -7,
	Active = 12
};

struct Probe {
	std::array<std::array<std::int32_t, 3>, 2> Matrix;
	bool Enabled;
	Mode mode;
};

struct Status {
	std::uint32_t uptimeMs, requests, fieldReads, refused;
	bool demonstration;
};

inline Status status{0, 0, 0, 0, true};

inline Voltage voltage() noexcept
{
	return {230.1f, 229.8f, 231.2f};
}

inline std::uint64_t counter() noexcept
{
	return UINT64_MAX;
}

inline const Status& readStatus() noexcept
{
	return status;
}

inline Probe probe() noexcept
{
	return {{{{1, -2, 3}, {4, 5, -6}}}, true, static_cast<Mode>(-2)};
}
} // namespace nucleo_demo

namespace telemetry::reflection {
template<>
struct EnumReflection<nucleo_demo::Mode> {
	inline static constexpr auto entries = enumEntries(
	    enumEntry(nucleo_demo::Mode::Idle, "Idle"), enumEntry(nucleo_demo::Mode::Active, "Active"));
};
} // namespace telemetry::reflection

namespace nucleo_demo {
#if TELEMETRY_NUCLEO_MY_DEVICE
inline constexpr const auto& model = my_device::model;
inline constexpr std::size_t pushFields = my_device::pushFields;
inline constexpr std::size_t partBytes = my_device::partBytes;
inline constexpr const auto& ownFiles = my_device::files;
inline constexpr bool partOfModel = my_device::partOfModel;

inline void readCalibration() noexcept
{
	my_device::AdcInput::readCalibration();
}

inline void begin() noexcept
{
	my_device::begin();
	my_device::AdcInput::beginAll();
}

// Every pass of the loop, before a request is answered. It never waits.
inline void poll(std::uint32_t now) noexcept
{
	my_device::AdcInput::pollAll();
	my_device::poll(now);
}
#else
inline void readCalibration() noexcept
{}

inline void begin() noexcept
{}

inline void poll(std::uint32_t) noexcept
{}

inline constexpr std::size_t pushFields = 0;
inline constexpr std::size_t partBytes = 0;
inline constexpr std::array<resource::FileEntry, 0> ownFiles{};
inline constexpr bool partOfModel = false;

#if TELEMETRY_NUCLEO_READ_MANY
// Stable native owners, with position-encoding values for exact wire checks.
// Counters measure actual scalar getter execution, independently of dispatch.
struct ScalarFixture {
	std::uint32_t calls = 0;

	template<std::size_t I>
	std::uint32_t u32() noexcept
	{
		++calls;
		return 0x10203040u + std::uint32_t{I} * 0x01010101u;
	}

	template<std::size_t I>
	std::uint64_t u64() noexcept
	{
		++calls;
		return UINT64_MAX - std::uint64_t{I} * UINT64_C(0x0102030405060708);
	}

	template<std::size_t I>
	bool flag() noexcept
	{
		++calls;
		return I % 2 == 0;
	}

	template<std::size_t I>
	Mode mode() noexcept
	{
		++calls;
		return static_cast<Mode>(-2 - static_cast<std::int16_t>(I));
	}
};

inline ScalarFixture scalarFixture;
inline telemetry::OwnerSlot<ScalarFixture> unavailableFixture;
#endif
inline constexpr auto measure = telemetry::group("measure", telemetry::field<&voltage>("Voltage"));
inline constexpr auto device =
    telemetry::group("device", telemetry::field<&counter>("Counter"),
                     telemetry::field<&readStatus>("Status"), telemetry::field<&probe>("Probe"));
#if TELEMETRY_NUCLEO_READ_MANY
inline constexpr auto batch32 =
    telemetry::group("batch32", telemetry::field<&ScalarFixture::u32<0>>("U32_0", scalarFixture),
                     telemetry::field<&ScalarFixture::u32<1>>("U32_1", scalarFixture),
                     telemetry::field<&ScalarFixture::u32<2>>("U32_2", scalarFixture),
                     telemetry::field<&ScalarFixture::u32<3>>("U32_3", scalarFixture),
                     telemetry::field<&ScalarFixture::u32<4>>("U32_4", scalarFixture),
                     telemetry::field<&ScalarFixture::u32<5>>("U32_5", scalarFixture),
                     telemetry::field<&ScalarFixture::u32<6>>("U32_6", scalarFixture),
                     telemetry::field<&ScalarFixture::u32<7>>("U32_7", scalarFixture));
inline constexpr auto batch64 =
    telemetry::group("batch64", telemetry::field<&ScalarFixture::u64<0>>("U64_0", scalarFixture),
                     telemetry::field<&ScalarFixture::u64<1>>("U64_1", scalarFixture),
                     telemetry::field<&ScalarFixture::u64<2>>("U64_2", scalarFixture),
                     telemetry::field<&ScalarFixture::u64<3>>("U64_3", scalarFixture),
                     telemetry::field<&ScalarFixture::u64<4>>("U64_4", scalarFixture),
                     telemetry::field<&ScalarFixture::u64<5>>("U64_5", scalarFixture),
                     telemetry::field<&ScalarFixture::u64<6>>("U64_6", scalarFixture),
                     telemetry::field<&ScalarFixture::u64<7>>("U64_7", scalarFixture));
inline constexpr auto flags =
    telemetry::group("flags", telemetry::field<&ScalarFixture::flag<0>>("Bool_0", scalarFixture),
                     telemetry::field<&ScalarFixture::flag<1>>("Bool_1", scalarFixture),
                     telemetry::field<&ScalarFixture::flag<2>>("Bool_2", scalarFixture),
                     telemetry::field<&ScalarFixture::flag<3>>("Bool_3", scalarFixture),
                     telemetry::field<&ScalarFixture::flag<4>>("Bool_4", scalarFixture),
                     telemetry::field<&ScalarFixture::flag<5>>("Bool_5", scalarFixture),
                     telemetry::field<&ScalarFixture::flag<6>>("Bool_6", scalarFixture),
                     telemetry::field<&ScalarFixture::flag<7>>("Bool_7", scalarFixture));
inline constexpr auto modes =
    telemetry::group("modes", telemetry::field<&ScalarFixture::mode<0>>("Mode_0", scalarFixture),
                     telemetry::field<&ScalarFixture::mode<1>>("Mode_1", scalarFixture),
                     telemetry::field<&ScalarFixture::mode<2>>("Mode_2", scalarFixture),
                     telemetry::field<&ScalarFixture::mode<3>>("Mode_3", scalarFixture),
                     telemetry::field<&ScalarFixture::mode<4>>("Mode_4", scalarFixture),
                     telemetry::field<&ScalarFixture::mode<5>>("Mode_5", scalarFixture),
                     telemetry::field<&ScalarFixture::mode<6>>("Mode_6", scalarFixture),
                     telemetry::field<&ScalarFixture::mode<7>>("Unavailable", unavailableFixture));
// Existing four IDs are unchanged. Counter plus 31 new getters are exactly
// 32 readable scalar Field IDs; Unavailable is a separate scalar-typed row.
inline constexpr telemetry::Model model{measure, device, batch32, batch64, flags, modes};
#else
inline constexpr telemetry::Model model{measure, device};
#endif
// The IDs a host reads, from their paths: groups are numbered in tree order.
static_assert(telemetry::idOf<model, "measure/Voltage">() == 0x00000000u);
static_assert(telemetry::idOf<model, "device/Counter">() == 0x00010000u);
static_assert(telemetry::idOf<model, "device/Probe">() == 0x00010002u);
#endif // TELEMETRY_NUCLEO_MY_DEVICE
inline constexpr telemetry::descriptor::Descriptor descriptor{model};
inline constexpr auto packedDescriptor = telemetry::descriptor::packDescriptor<descriptor>();
inline constexpr std::array<std::byte, 4> versionBytes{std::byte{1}, std::byte{0}, std::byte{0},
                                                       std::byte{0}};
inline constexpr resource::BytesFile versionFile{versionBytes};

// Which board this is, served as /telemetry/identity.bin. main.cpp gives it the
// chip's own number; until then the file is empty and the board has no ID.
inline resource::telemetry::v3::IdentityFile identity;

inline bool identify(std::span<const std::byte> chipNumber) noexcept
{
	std::array<char, telemetry::protocol::identity::maxText> text{};
	return identity.set(telemetry::protocol::identity::hexId(chipNumber, text), "NUCLEO-H7S3L8",
	                    "STM32H7S3L8");
}

// The largest frame body of the serial profile (integration/serial/Profile.hpp):
// every request and reply fits one.
inline constexpr std::size_t frameBodyBytes = 2048;

// The SDK's DeviceServer fed whole frames: the profile every SDK host opens -
// /telemetry/descriptor.bin, session.bin, read-many.bin, batch.bin, and
// subscribe.bin for a device that pushes - then identity.bin, the demo's
// /device/version.bin and a MyDevice.hpp's own. A host writes its session to
// session.bin; the next host's write starts a new connection.
using Server = telemetry::integration::tcp::DeviceServer<model, {.rxBytes = frameBodyBytes,
                                                                 .txBytes = frameBodyBytes,
                                                                 .files = 2 + ownFiles.size(),
                                                                 .pushFields = pushFields,
                                                                 .pushBytes = frameBodyBytes,
                                                                 .partOfModel = partOfModel,
                                                                 .partBytes = partBytes}>;

// One frame in, its reply (or none) out, counting what the demo publishes in
// device/Status; and the values that go out by themselves. The server lives at
// a stable address for the whole run.
class Protocol {
public:
	Protocol() noexcept : Protocol(std::make_index_sequence<ownFiles.size()>{})
	{}

	Protocol(const Protocol&) = delete;
	Protocol& operator=(const Protocol&) = delete;
	Protocol(Protocol&&) = delete;
	Protocol& operator=(Protocol&&) = delete;

	// The reply's length in output, or 0 when the frame is refused (no reply).
	[[nodiscard]] std::size_t dispatch(resource::Input input, resource::Output output,
	                                   std::uint32_t now) noexcept
	{
		status.uptimeMs = now;
		++status.requests;
		const auto fed = server_.receiveFrame(input);
		if (fed.status != telemetry::integration::tcp::Status::Ready)
			return refuse();
		const auto reply = server_.outgoing(now);
		const auto written = reply.size();
		if (written == 0 || written > output.size()) {
			server_.sent();
			return refuse();
		}
		std::memcpy(output.data(), reply.data(), written);
		server_.sent();
		if (input[0] == std::byte{0x54})
			++status.fieldReads;
		return written;
	}

	// The length in output of the push that goes out now, or 0. The loop asks in every
	// pass, also while the line is taken: a push that falls due then waits, and the
	// server learns for how long.
	[[nodiscard]] std::size_t push(resource::Output output, std::uint32_t now,
	                               bool lineFree) noexcept
	{
		if constexpr (pushFields == 0) {
			return 0;
		} else {
			const auto due = server_.outgoing(now, lineFree);
			if (due.empty() || due.size() > output.size())
				return 0;
			std::memcpy(output.data(), due.data(), due.size());
			server_.sent();
			return due.size();
		}
	}

	[[nodiscard]] Server& server() noexcept
	{
		return server_;
	}

private:
	template<std::size_t... I>
	explicit Protocol(std::index_sequence<I...>) noexcept
	    : server_{resource::file(telemetry::protocol::identity::path, identity),
	              resource::file("/device/version.bin", versionFile), ownFiles[I]...}
	{}

	std::size_t refuse() noexcept
	{
		++status.refused;
		return 0;
	}

	Server server_;
};
} // namespace nucleo_demo
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_PROTOCOL_HPP
