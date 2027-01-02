// The device of Session.cpp: a struct, an array larger than a reply, three hundred values of
// one reading, and a Field behind which nobody may be. MIT.
#include "../lost_answers/Device.hpp"
#include "Scope.hpp"

#include <resource/protocol/Packets.hpp>
#include <wire/ListWire.hpp>

#include <vector>

namespace lost_answers {
namespace ts = telemetry;

namespace {
float speed() noexcept
{
	return scope::told.speed;
}

scope::Mode mode() noexcept
{
	return scope::told.mode;
}

scope::Frame frame() noexcept
{
	static std::uint32_t count = 0;
	scope::Frame made{++count, float(count) + 0.5f, {}};
	for (std::size_t i = 0; i < made.Raw.size(); ++i)
		made.Raw[i] = std::uint16_t(count + i);
	return made;
}

template<std::uint32_t Size>
std::array<std::uint32_t, Size> places() noexcept
{
	static std::uint32_t count = 0;
	std::array<std::uint32_t, Size> made{};
	++count;
	for (std::uint32_t i = 0; i < Size; ++i)
		made[i] = scope::said(i, count);
	return made;
}

ts::FunctionSlot<std::uint32_t() noexcept> sensor;

constexpr ts::Model model{ts::group(
    "m", ts::field<&speed>("Speed"), ts::field<&mode>("Mode"), ts::field<&frame>("Frame"),
    ts::field<&places<scope::manyItems>>("Many"), ts::field<&places<scope::waveItems>>("Wave"),
    ts::field("Sensor", sensor), ts::field<&places<1500>>("Large"))};

class Scope final : public Device {
public:
	void accept() override
	{
		server_.accept();
	}

	tcp::FeedResult receive(Input bytes) override
	{
		return server_.receive(bytes);
	}

	tcp::FeedResult receiveFrame(Input bytes) override
	{
		return server_.receiveFrame(bytes);
	}

	Input outgoing(std::uint32_t nowMs, bool writable) override
	{
		if (scope::told.sensor)
			sensor.bind([]() noexcept {
				return std::uint32_t{77};
			});
		else
			sensor.reset();
		// As if another program had ended the list: a write of its own, and nobody gets the answer.
		if (scope::told.forget && server_.outgoing(nowMs, false).empty()) {
			namespace lists = ts::protocol::encoded::lists;
			std::array<std::byte, lists::listHeaderBytes> off{};
			lists::writeSettings(off, {});
			std::array<std::byte, 64> packet{};
			const auto built =
			    resource::protocol::client::makeWrite(packet, 4, 0, off, true).written;
			if (server_.receiveFrame(Input{packet}.first(built)).status == tcp::Status::Ready) {
				(void)server_.outgoing(nowMs);
				server_.sent();
				scope::told.forget = false;
			}
		}
		const auto out = server_.outgoing(nowMs, writable);
		if (!ts::protocol::encoded::subscribe::isPush(out))
			return out;
		if (scope::told.forge == 0)
			return out;
		if (out.data() != from_)
			--scope::told.forge;
		from_ = out.data();
		forged_.assign(out.begin(), out.end());
		forged_.back() ^= std::byte{1};
		return forged_;
	}

	void sent() override
	{
		from_ = nullptr;
		server_.sent();
	}

	void close() override
	{
		server_.close();
	}

	bool closed() const override
	{
		return server_.closed();
	}

private:
	tcp::DeviceServer<model, {.rxBytes = 512,
	                          .txBytes = 2048,
	                          .pushFields = 320,
	                          .pushBytes = 1400,
	                          .partOfModel = true,
	                          .partBytes = 4096}>
	    server_{};
	const std::byte* from_ = nullptr;
	std::vector<std::byte> forged_;
};
} // namespace

std::unique_ptr<Device> makeDevice()
{
	return std::make_unique<Scope>();
}

void serving(Device*) noexcept
{}
} // namespace lost_answers
