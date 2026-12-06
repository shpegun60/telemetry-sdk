/*
 * @file YourOwnParts.cpp
 * @brief Only the parts you want, beside your own code: codec, a custom Service, your transport.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Four ways to take a part of the SDK without the rest:
 *   1. the codec alone, writing a struct into a frame of your own;
 *   2. a Service as an endpoint of your own, assembling whatever it likes;
 *   3. telemetry for settings beside a fast stream you write by hand;
 *   4. your own transport: your handler calls the encoded dispatch.
 */

#include <telemetry/Telemetry.hpp>
#include <telemetry/codec/Codec.hpp>

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>

namespace ts = telemetry;

namespace {
unsigned checks = 0;
#define CHECK(expression)                                                                          \
	do {                                                                                           \
		++checks;                                                                                  \
		assert((expression));                                                                      \
	} while (false)

// The application's measurement, which it owns and updates as it likes.
struct Phase {
	float voltage;
	float current;
};

struct Metering {
	std::array<Phase, 3> phases{{{230.0f, 1.0f}, {231.0f, 2.0f}, {229.0f, 3.0f}}};
	std::uint32_t sequence = 0;
	float frequency = 50.0f;
};

Metering metering{};

// ---- 1. The codec alone: a struct into a frame of your own -------------------
// A hand-made frame: a 2-byte tag and a 2-byte length, then the canonical value.
// The SDK only encodes the value; the frame, the socket and the rest are yours.
struct Frame {
	std::array<std::byte, 64> bytes{};
	std::size_t size = 0;
};

Frame frameOf(std::uint16_t tag, const Phase& phase)
{
	Frame frame;
	constexpr auto length = ts::wireSize<Phase>;
	frame.bytes[0] = std::byte(tag & 0xff);
	frame.bytes[1] = std::byte(tag >> 8);
	frame.bytes[2] = std::byte(length & 0xff);
	frame.bytes[3] = std::byte(length >> 8);
	const auto status = ts::encode(phase, std::span{frame.bytes}.subspan(4, length));
	frame.size = status == ts::CodecStatus::Ok ? 4 + length : 0;
	return frame;
}

// ---- 2. A Service as an endpoint of your own ---------------------------------
// The client calls one Service; what it returns is whatever the application
// assembles - here a summary across the phases, never a Field of its own.
struct Summary {
	float voltageMean;
	float currentTotal;
	std::uint32_t sequence;
};

Summary summary() noexcept
{
	Summary result{0.0f, 0.0f, metering.sequence};
	for (const auto& phase : metering.phases) {
		result.voltageMean += phase.voltage / 3.0f;
		result.currentTotal += phase.current;
	}
	return result;
}

// ---- 3. Settings through telemetry, a fast stream by hand ---------------------
// The settings a client edits are Fields; the 1 kHz samples are the
// application's own stream, encoded with the codec straight into its packets.
struct Settings {
	std::uint16_t streamRateHz = 1000;
	bool streaming = false;
};

Settings settings{};

ts::WriteResult checkSettings(const Settings& value) noexcept
{
	return value.streamRateHz >= 10 && value.streamRateHz <= 4000 ? ts::WriteResult::Applied
	                                                              : ts::WriteResult::InvalidValue;
}

struct Packet {
	std::array<std::byte, ts::wireSize<Phase> * 4> bytes{};
	std::size_t samples = 0;
};

// Four samples a packet, appended by the application at its own rate.
bool append(Packet& packet, const Phase& sample)
{
	if (packet.samples == 4)
		return false;
	const auto at =
	    std::span{packet.bytes}.subspan(packet.samples * ts::wireSize<Phase>, ts::wireSize<Phase>);
	if (ts::encode(sample, at) != ts::CodecStatus::Ok)
		return false;
	++packet.samples;
	return true;
}

inline constexpr ts::Model model{ts::group("meter", ts::field("Settings", settings, &checkSettings),
                                           ts::field("Frequency", std::cref(metering.frequency)),
                                           ts::service<&summary>("Summary"))};

// ---- 4. Your own transport ----------------------------------------------------
// The application's request handler - an HTTP route, a WebSocket message, a
// CAN frame - asks the encoded dispatch for a Field's bytes by its ID and
// sends them however it sends things.
std::size_t handleRead(ts::PackedId id, std::span<std::byte> reply)
{
	std::array<std::byte, 64> scratch{};
	ts::Workspace workspace{scratch};
	const auto result = model.view().fields.readEncoded(id, reply, workspace);
	return result.dispatch == ts::DispatchStatus::Ok ? result.written : 0;
}
} // namespace

int main()
{
	// 1. A frame of your own around the canonical value.
	const auto frame = frameOf(0x0101, metering.phases[1]);
	CHECK(frame.size == 4 + ts::wireSize<Phase>);
	CHECK(frame.bytes[0] == std::byte{0x01} && frame.bytes[2] == std::byte{ts::wireSize<Phase>});
	Phase back{};
	CHECK(ts::decode(std::span{frame.bytes}.subspan(4, ts::wireSize<Phase>), back) ==
	      ts::CodecStatus::Ok);
	CHECK(back.voltage == 231.0f && back.current == 2.0f);

	// 2. The Service returns what the application assembles.
	metering.sequence = 41;
	const auto called = ts::call<model, "meter/Summary">();
	CHECK(called.hasValue() && called.value().currentTotal == 6.0f &&
	      called.value().sequence == 41);

	// 3. Settings through telemetry: checked, then applied; the stream is the
	// application's, its packets made with the codec.
	const auto refused = ts::write<model, "meter/Settings">(Settings{5000, true});
	CHECK(refused == ts::WriteResult::InvalidValue && !settings.streaming);
	const auto applied = ts::write<model, "meter/Settings">(Settings{2000, true});
	CHECK(applied == ts::WriteResult::Applied && settings.streaming &&
	      settings.streamRateHz == 2000);
	Packet packet;
	for (const auto& phase : metering.phases)
		CHECK(append(packet, phase));
	CHECK(append(packet, metering.phases[0]) && !append(packet, metering.phases[0]));
	Phase third{};
	CHECK(ts::decode(std::span{packet.bytes}.subspan(2 * ts::wireSize<Phase>, ts::wireSize<Phase>),
	                 third) == ts::CodecStatus::Ok &&
	      third.voltage == 229.0f);

	// 4. Your handler, the SDK's dispatch.
	std::array<std::byte, 16> reply{};
	const auto written = handleRead(ts::idOf<model, "meter/Frequency">(), reply);
	float frequency = 0;
	std::memcpy(&frequency, reply.data(), sizeof frequency);
	CHECK(written == 4 && frequency == 50.0f);

	std::printf("Your own parts guide: %u checks passed\n", checks);
}
