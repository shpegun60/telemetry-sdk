// A device for the checks of what its buffers take: Fields enough for a long
// watch, each counting its reads, and endpoints whose bytes add up to any
// request or reply. Served by a DeviceServer of the buffers a check asks for,
// it records what reached it. Shared by Limits.cpp (C++) and by the peer of
// tests/client_dynamic_web (JS, TS). MIT.
#ifndef TELEMETRY_TESTS_DEVICE_FILES_LIMITS_DEVICE_HPP
#define TELEMETRY_TESTS_DEVICE_FILES_LIMITS_DEVICE_HPP
#pragma once
#include <integration/tcp/DeviceServer.hpp>
#include <resource/File.hpp>
#include <telemetry/Telemetry.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>

namespace limits_device {
namespace ts = telemetry;
namespace tcp = telemetry::integration::tcp;

template<class T>
struct Watched {
	T value{};
	unsigned reads = 0;

	T read() noexcept
	{
		++reads;
		return value;
	}
};

// Arguments of 4, 8, 6 and 7 bytes on the wire: requests of 12, 16, 14 and 15
// bytes in a Batch.
struct Step {
	std::uint32_t number;
};

struct Large {
	std::uint64_t number;
};

struct Six {
	std::uint32_t number;
	std::uint16_t half;
};

struct Seven {
	std::uint32_t number;
	std::uint16_t half;
	std::uint8_t byte;
};

// Values of 10 and 11 bytes: replies of 22 and 23 bytes in a Batch.
struct Ten {
	std::uint64_t number;
	std::uint16_t half;
};

struct Eleven {
	std::uint64_t number;
	std::uint16_t half;
	std::uint8_t byte;
};

inline constexpr std::size_t wordCount = 32, flagCount = 24, halfCount = 3;
inline std::array<Watched<std::uint64_t>, wordCount> words{};
inline std::array<Watched<std::uint8_t>, flagCount> flags{};
inline std::array<Watched<std::uint16_t>, halfCount> halves{};
inline Watched<std::uint32_t> whole{};
inline Ten ten{1, 2};
inline Eleven eleven{1, 2, 3};
inline std::array<std::uint8_t, 100> block{};

// Every step carried out, in order.
struct Steps {
	std::array<std::uint32_t, 512> number{};
	std::size_t count = 0;

	void add(std::uint32_t value) noexcept
	{
		if (count < number.size())
			number[count] = value;
		++count;
	}

	ts::CommandResult go() noexcept
	{
		add(0);
		return ts::CommandResult::Executed;
	}

	ts::CommandResult step(const Step& value) noexcept
	{
		add(value.number);
		return ts::CommandResult::Executed;
	}

	ts::CommandResult large(const Large& value) noexcept
	{
		add(static_cast<std::uint32_t>(value.number));
		return ts::CommandResult::Executed;
	}

	ts::CommandResult six(const Six& value) noexcept
	{
		add(value.number);
		return ts::CommandResult::Executed;
	}

	ts::CommandResult seven(const Seven& value) noexcept
	{
		add(value.number);
		return ts::CommandResult::Executed;
	}
} inline steps;

inline constexpr std::array<const char*, wordCount> names{
    "0",  "1",  "2",  "3",  "4",  "5",  "6",  "7",  "8",  "9",  "10", "11", "12", "13", "14", "15",
    "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31"};

// One Field for each element: "word/0", "word/1" and on.
template<auto& row, std::size_t... I>
constexpr auto watchedGroup(const char* name, std::index_sequence<I...>) noexcept
{
	using Element = std::remove_cvref_t<decltype(row[0])>;
	return ts::group(name, ts::field<&Element::read>(names[I], row[I])...);
}

inline constexpr ts::Model model{
    watchedGroup<words>("word", std::make_index_sequence<wordCount>{}),
    watchedGroup<flags>("flag", std::make_index_sequence<flagCount>{}),
    watchedGroup<halves>("half", std::make_index_sequence<halfCount>{}),
    ts::group("size", ts::field<&Watched<std::uint32_t>::read>("Whole", whole),
              ts::field("Ten", ten), ts::field("Eleven", eleven), ts::field("Block", block)),
    ts::group("run", ts::command<&Steps::go>("Go", steps), ts::command<&Steps::step>("Step", steps),
              ts::command<&Steps::large>("Large", steps), ts::command<&Steps::six>("Six", steps),
              ts::command<&Steps::seven>("Seven", steps))};
// The ids both checks name: a group's number, then the endpoint's.
static_assert(ts::idOf<model, "word/31">() == 0x0001fu && ts::idOf<model, "flag/0">() == 0x10000u &&
              ts::idOf<model, "half/0">() == 0x20000u &&
              ts::idOf<model, "size/Whole">() == 0x30000u &&
              ts::idOf<model, "size/Block">() == 0x30003u &&
              ts::idOf<model, "run/Seven">() == 0x40004u);

// A file a host writes in pieces of any size, for the largest WRITE a device takes.
struct Settings {
	std::array<std::byte, 2000> bytes{};

	resource::FileSize size() const noexcept
	{
		return static_cast<resource::FileSize>(bytes.size());
	}

	resource::WriteResult write(resource::Cursor cursor, resource::Input piece, bool final) noexcept
	{
		if (cursor > bytes.size() || piece.size() > bytes.size() - cursor)
			return {resource::Status::InvalidCursor, cursor};
		for (std::size_t i = 0; i < piece.size(); ++i)
			bytes[static_cast<std::size_t>(cursor) + i] = piece[i];
		return {resource::Status::Ok, cursor + piece.size(),
		        static_cast<std::uint32_t>(piece.size()), final};
	}
} inline settings;

// Values and counts as a check starts from them.
inline void restart() noexcept
{
	for (std::size_t i = 0; i < words.size(); ++i)
		words[i] = {UINT64_MAX - i, 0};
	for (std::size_t i = 0; i < flags.size(); ++i)
		flags[i] = {static_cast<std::uint8_t>(100 + i), 0};
	for (std::size_t i = 0; i < halves.size(); ++i)
		halves[i] = {static_cast<std::uint16_t>(1000 + i), 0};
	whole = {70000, 0};
	steps.count = 0;
	settings = {};
}

// A DeviceServer of these buffers, one per size, and what passed through it.
template<std::size_t RxBytes, std::size_t TxBytes>
struct Device {
	// The small sizes serve a part of the Model, on purpose: that part is what
	// the checks are about.
	using Server = tcp::DeviceServer<
	    model, {.rxBytes = RxBytes, .txBytes = TxBytes, .files = 1, .partOfModel = true}>;
	Server server{resource::file("/config/settings.bin", settings)};
	// Whole requests taken, the largest in bytes; the largest reply.
	unsigned requests = 0, accepted = 0;
	std::size_t largestRequest = 0, largestReply = 0;

	void accept() noexcept
	{
		server.accept();
		partial_ = 0;
		++accepted;
	}

	tcp::FeedResult receive(std::span<const std::byte> bytes) noexcept
	{
		const auto fed = server.receive(bytes);
		partial_ += fed.consumed;
		if (fed.status == tcp::Status::Ready) {
			++requests;
			if (partial_ > largestRequest)
				largestRequest = partial_;
			partial_ = 0;
		}
		return fed;
	}

	std::span<const std::byte> outgoing(std::uint32_t nowMs, bool writable) noexcept
	{
		const auto out = server.outgoing(nowMs, writable);
		if (out.size() > largestReply)
			largestReply = out.size();
		return out;
	}

	void sent() noexcept
	{
		server.sent();
	}

	void close() noexcept
	{
		server.close();
	}

	bool closed() const noexcept
	{
		return server.closed();
	}

private:
	std::size_t partial_ = 0;
};
} // namespace limits_device
#endif // TELEMETRY_TESTS_DEVICE_FILES_LIMITS_DEVICE_HPP
