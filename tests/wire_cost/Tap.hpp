// The counting part of both boards: a device with a clock that is told the time,
// and the record of what it was asked and what it sent. MIT.
#ifndef TELEMETRY_TESTS_WIRE_COST_TAP_HPP
#define TELEMETRY_TESTS_WIRE_COST_TAP_HPP
#pragma once

#include "Board.hpp"
#include <resource/protocol/Wire.hpp>
#include <algorithm>

namespace wire_cost {
class Tap {
public:
	explicit Tap(std::unique_ptr<Device> device) : device_(std::move(device))
	{}

	Device& device() noexcept
	{
		return *device_;
	}

	const Device& device() const noexcept
	{
		return *device_;
	}

	std::uint32_t now() const noexcept
	{
		return std::uint32_t(clockMs_);
	}

	void pass(double milliseconds) noexcept
	{
		clockMs_ += milliseconds;
	}

	bool takesTime() const noexcept
	{
		return byteMs_ > 0;
	}

	// The computer has asked nothing until now.
	void idled() noexcept
	{
		computerMs_ = std::max(computerMs_, clockMs_);
	}

	void passWithTheLine(double baud, double exchangeMs) noexcept
	{
		byteMs_ = baud > 0 ? 10000.0 / baud : 0;
		exchangeMs_ = exchangeMs;
		toDeviceFreeMs_ = fromDeviceFreeMs_ = computerMs_ = clockMs_;
	}

	// When the device has these bytes, which the computer sends once it has the last
	// reply. Without a line that takes its time: now.
	double arrivalMs(std::size_t bytes) noexcept
	{
		if (byteMs_ > 0)
			toDeviceFreeMs_ =
			    std::max(computerMs_ + exchangeMs_, toDeviceFreeMs_) + double(bytes) * byteMs_;
		return byteMs_ > 0 ? toDeviceFreeMs_ : clockMs_;
	}

	// Whether the device's transmitter has sent what it was given.
	bool free() const noexcept
	{
		return clockMs_ >= fromDeviceFreeMs_;
	}

	double clockMs() const noexcept
	{
		return clockMs_;
	}

	double lineMs() const noexcept
	{
		return computerMs_;
	}

	// Bytes that left the computer, whole frames or not.
	void arrived(std::size_t bytes) noexcept
	{
		count_.toDevice += bytes;
		unasked_ += bytes;
	}

	// A whole request that the device took.
	void asked(Input request)
	{
		++count_.exchanges;
		answering_ = true;
		exchanges_.push_back({kindOf(request), fileOf(request), std::exchange(unasked_, 0), 0, 0});
	}

	// A frame the device sent: the reply that is waited for, or a push.
	void sent(std::size_t bytes) noexcept
	{
		count_.fromDevice += bytes;
		fromDeviceFreeMs_ = std::max(clockMs_, fromDeviceFreeMs_) + double(bytes) * byteMs_;
		if (!std::exchange(answering_, false)) {
			++count_.pushes;
			return;
		}
		computerMs_ = fromDeviceFreeMs_;
		exchanges_.back().fromDevice = bytes;
		exchanges_.back().answeredMs = computerMs_;
	}

	bool answering() const noexcept
	{
		return answering_;
	}

	const Count& count() const noexcept
	{
		return count_;
	}

	std::vector<Exchange> exchanges()
	{
		return std::exchange(exchanges_, {});
	}

private:
	static Exchange::Kind kindOf(Input request) noexcept
	{
		using resource::protocol::Op;
		switch (request.empty() ? Op{} : Op(request[0])) {
			case Op::List:
				return Exchange::Kind::List;
			case Op::Stat:
				return Exchange::Kind::Stat;
			case Op::Read:
				return Exchange::Kind::Read;
			case Op::Write:
				return Exchange::Kind::Write;
			case Op::Save:
				return Exchange::Kind::Save;
			default:
				return Exchange::Kind::Values;
		}
	}

	static std::uint32_t fileOf(Input request) noexcept
	{
		const auto kind = kindOf(request);
		if (kind == Exchange::Kind::Values || kind == Exchange::Kind::List || request.size() < 5)
			return 0;
		std::uint32_t file = 0;
		for (unsigned i = 0; i < 4; ++i)
			file |= std::to_integer<std::uint32_t>(request[1 + i]) << (8 * i);
		return file;
	}

	std::unique_ptr<Device> device_;
	// Not zero: nothing was ever sent at the beginning of time.
	double clockMs_ = 1000, byteMs_ = 0, exchangeMs_ = 0;
	// Until when each way of the line is taken, and when the computer had the last reply.
	double toDeviceFreeMs_ = 0, fromDeviceFreeMs_ = 0, computerMs_ = 0;
	Count count_;
	std::vector<Exchange> exchanges_;
	std::uint64_t unasked_ = 0;
	bool answering_ = false;
};
} // namespace wire_cost
#endif
