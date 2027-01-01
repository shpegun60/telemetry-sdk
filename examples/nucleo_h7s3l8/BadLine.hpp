/**
 * @file BadLine.hpp
 * @brief A line that damages its own bytes, for trying what a client does about it.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Build.ps1 -DamageOneIn 100000: one byte in so many, each way, becomes another
 * one. What goes out is changed before the UART has it, what came in before the
 * COBS endpoint does, so both ends drop the frames as they do on a bad cable.
 * Without the option main.cpp does not include this.
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_BAD_LINE_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_BAD_LINE_HPP
#pragma once
#include "tiny_delegate.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace nucleo_demo {
// How many bytes were changed since the start, both ways; line/DamagedBytes shows it.
inline std::uint32_t damagedBytes = 0;

// Bytes for one way, each way with a start of its own.
template<std::uint32_t oneIn>
class Damage {
	static_assert(oneIn >= 100, "One byte in less than a hundred leaves no frame whole");

public:
	explicit constexpr Damage(std::uint32_t start) noexcept : state_(start)
	{}

	void apply(std::span<std::uint8_t> bytes) noexcept
	{
		for (auto& byte : bytes) {
			const auto random = next();
			if (random >= UINT32_MAX / oneIn)
				continue;
			byte = static_cast<std::uint8_t>(byte ^ (1 + next() % 255));
			damagedBytes = damagedBytes + 1;
		}
	}

private:
	std::uint32_t next() noexcept // xorshift32
	{
		state_ ^= state_ << 13;
		state_ ^= state_ >> 17;
		state_ ^= state_ << 5;
		return state_;
	}

	std::uint32_t state_;
};

// In the place of cobs::UartAdapter, between the UART driver and the COBS endpoint: what
// goes out and what came in passes through here. bind() and proceed() are its own.
template<class Serial, class Link, std::uint32_t oneIn>
class DamagingAdapter {
public:
	DamagingAdapter(Serial& serial, Link& link) noexcept : serial_(serial), link_(link)
	{}

	[[nodiscard]] bool bind() noexcept
	{
		if (!link_.bind(typename Link::Sender{tiny::bind<&DamagingAdapter::send>(*this)},
		                typename Link::BusyQuery{tiny::bind<&Serial::tx_busy>(serial_)}))
			return false;
		serial_.setRxHandler(
		    typename Serial::RxHandler{tiny::bind<&DamagingAdapter::received>(*this)});
		serial_.setRxGapHandler(
		    typename Serial::GapHandler{tiny::bind<&DamagingAdapter::gap>(*this)});
		return true;
	}

	void proceed(std::uint32_t now) noexcept
	{
		serial_.proceed(now);
		link_.poll(now);
	}

private:
	// The frame is the endpoint's own block, which nobody reads again.
	bool send(std::span<const std::uint8_t> frame) noexcept
	{
		out_.apply({const_cast<std::uint8_t*>(frame.data()), frame.size()});
		return serial_.send(frame);
	}

	void received(std::span<const std::uint8_t> bytes) noexcept
	{
		std::array<std::uint8_t, 64> changed;
		while (!bytes.empty()) {
			const auto count = std::min(bytes.size(), changed.size());
			std::copy_n(bytes.begin(), count, changed.begin());
			in_.apply(std::span{changed}.first(count));
			link_.consume(std::span{changed}.first(count));
			bytes = bytes.subspan(count);
		}
	}

	void gap() noexcept
	{
		link_.notify_gap();
	}

	Serial& serial_;
	Link& link_;
	Damage<oneIn> in_{0x5a17c3e9}, out_{0x1f123bb5};
};
} // namespace nucleo_demo
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_BAD_LINE_HPP
