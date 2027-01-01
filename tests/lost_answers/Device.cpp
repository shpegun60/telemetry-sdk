// What the device of these checks does. MIT.
#include "Device.hpp"
#include "board/Places.hpp"

#include <algorithm>

namespace lost_answers {
namespace ts = telemetry;

namespace {
thread_local Device* served = nullptr;

Done& counts() noexcept
{
	return served->done;
}

float reading() noexcept
{
	++counts().reads;
	return 42.5f;
}

template<unsigned>
float another() noexcept
{
	++counts().reads;
	return 7.25f;
}

ts::WriteResult write(float value) noexcept
{
	++counts().writes;
	counts().writtenAgain += counts().level.exchange(value) == value;
	return ts::WriteResult::Applied;
}

ts::CommandResult start() noexcept
{
	++counts().commands;
	return ts::CommandResult::Executed;
}

struct Question {
	std::uint32_t Number;
};

struct Answer {
	std::uint32_t Number;
};

Answer ask(const Question& question) noexcept
{
	++counts().services;
	return {question.Number + 1};
}

// As on the board: board/MyDevice.hpp.
struct BadLineDevice {
	static std::uint32_t timesRead() noexcept
	{
		static std::uint32_t times = 0;
		// Not slept here: this is the port's thread, which has to say meanwhile that the
		// request has left.
		counts().takesMs = takesMs(++times, 115200);
		return said(0, times);
	}

	static std::uint32_t damagedBytes() noexcept
	{
		return counts().damaged;
	}

	template<unsigned N>
	static std::uint32_t place() noexcept
	{
		static std::uint32_t count = 0;
		++count;
		return said(counts().mixesUp && count % 10 == 0 ? N % places + 1 : N, count);
	}
};

constexpr ts::Model model{
    ts::group("bench", ts::field<&reading>("Reading"), ts::field<&another<1>>("Second"),
              ts::field<&another<2>>("Third"), ts::field<&another<3>, &write>("Level"),
              ts::command<&start>("Start"), ts::service<&ask>("Ask")),
    lineGroup<BadLineDevice>(), placesGroup<BadLineDevice>()};

struct Log {
	resource::FileSize size() const noexcept
	{
		return logBytes;
	}

	resource::ReadResult read(resource::Cursor cursor, resource::Output out) const noexcept
	{
		++counts().fileReads;
		if (cursor > logBytes)
			return {resource::Status::InvalidCursor, cursor};
		const auto count = std::min(out.size(), logBytes - std::size_t(cursor));
		for (std::size_t i = 0; i < count; ++i)
			out[i] = logByte(std::size_t(cursor) + i);
		return {resource::Status::Ok, cursor + count, std::uint32_t(count),
		        cursor + count == logBytes};
	}
};

struct Settings {
	resource::FileSize size() const noexcept
	{
		return settingsBytes;
	}

	resource::WriteResult write(resource::Cursor cursor, resource::Input piece, bool final) noexcept
	{
		++counts().pieces;
		return {resource::Status::Ok, cursor + piece.size(), std::uint32_t(piece.size()), final};
	}

	resource::SaveResult save(resource::Cursor cursor) noexcept
	{
		++counts().saves;
		return {resource::Status::Ok, cursor, true};
	}
};

class Served final : public Device {
public:
	void accept() override
	{
		server_.accept();
	}

	tcp::FeedResult receive(Input bytes) override
	{
		return server_.receive(bytes);
	}

	tcp::FeedResult receiveFrame(Input frame) override
	{
		return server_.receiveFrame(frame);
	}

	Input outgoing(std::uint32_t nowMs, bool writable) override
	{
		return server_.outgoing(nowMs, writable);
	}

	void sent() override
	{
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
	Log log_;
	Settings settings_;
	tcp::DeviceServer<
	    model, {.rxBytes = 2048, .txBytes = 2048, .files = 2, .pushFields = 32, .pushBytes = 2048}>
	    server_{resource::file("/logs/record.bin", log_),
	            resource::file("/config/settings.bin", settings_)};
};
} // namespace

std::unique_ptr<Device> makeDevice()
{
	return std::make_unique<Served>();
}

void serving(Device* device) noexcept
{
	served = device;
}
} // namespace lost_answers
