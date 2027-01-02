/*
 * @file Loop.hpp
 * @brief The example's own loop with a clock beside it, and Modbus RTU on the same line for a while.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 *
 * Telemetry goes through ../ServerLoop.hpp as in every image of the example. Each pass says what
 * it did, and its cycles go to the meter of that. Modbus RTU has the SDK's server behind it and only its
 * framing here: a frame is what came between two silences.
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MEASURE_LOOP_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MEASURE_LOOP_HPP
#pragma once
#include "../ServerLoop.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <span>

#if defined(TELEMETRY_NUCLEO_BAUD) && TELEMETRY_NUCLEO_BAUD != 115200
#error                                                                                             \
    "measure: this image is looked for at 115,200 baud and comes back to it. Build it without -Baud; line/Talk changes the rate."
#endif

namespace measure {
// Serial is the UART's driver: tx_busy(), send(), setBaudRate(), rx_progress(). Clock gives the
// processor's cycles, now() and hz(). Everything is called from one loop but silent().
//
// Public methods:
// - bytes(): What came over the line, as the driver hands it over.
// - gap(): Something of it was lost.
// - silent(): From the UART's interrupt: no byte for the time of one.
// - pass(): One turn. Call the driver and Endpoint::poll() before it.
// - speech()/baud(): What the line speaks now.
template<class Serial, class Endpoint, class Clock>
class Loop {
	using Speech = my_device::Speech;

public:
	Loop(Serial& serial, Endpoint& endpoint, Clock& clock) noexcept
	    : serial_(serial), endpoint_(endpoint), clock_(clock), server_(serial, endpoint)
	{}

	void bytes(std::span<const std::uint8_t> came) noexcept
	{
		const auto start = clock_.now();
		changed_ = false;
		if (speech_ == Speech::Telemetry) {
			const bool waited = endpoint_.has_packet();
			endpoint_.consume(came);
			taking_ += clock_.now() - start;
			if (!waited && endpoint_.has_packet()) {
				count(meters.take, taking_);
				taking_ = 0;
			}
			return;
		}
		// More than a frame can have is none.
		for (const auto byte : came)
			if (inBytes_ < in_.size())
				in_[inBytes_++] = static_cast<std::byte>(byte);
			else
				tooLong_ = true;
		taking_ += clock_.now() - start;
	}

	void gap() noexcept
	{
		forgetFrame();
		endpoint_.notify_gap();
		// After a gap the first frame is given up, for its beginning may be missing. Right after a
		// change of the rate nothing is on its way, so an empty one is given in its place.
		if (changed_)
			endpoint_.consume(std::array<std::uint8_t, 1>{0});
	}

	void silent() noexcept
	{
		silentAt_.store(clock_.now(), std::memory_order_relaxed);
	}

	nucleo_demo::Action pass(std::uint32_t nowMs) noexcept
	{
		const auto start = clock_.now();
		if (turns_)
			count(meters.turn, start - turnAt_);
		turnAt_ = start;
		turns_ = true;
		const auto did = speech_ == Speech::Telemetry ? telemetry(nowMs, start) : modbus();
		change(nowMs);
		return did;
	}

	[[nodiscard]] Speech speech() const noexcept
	{
		return speech_;
	}

	[[nodiscard]] std::uint32_t baud() const noexcept
	{
		return baud_;
	}

private:
	static constexpr std::uint32_t ownBaud = 115200;

	nucleo_demo::Action telemetry(std::uint32_t nowMs, std::uint32_t start) noexcept
	{
		const auto did = server_.step(nowMs);
		const auto took = clock_.now() - start;
		if (did == nucleo_demo::Action::Dispatched) {
			count(meters.answer, took);
			answering_ = true;
		} else if (did == nucleo_demo::Action::Pushed) {
			count(meters.push, took);
		} else if (did == nucleo_demo::Action::Sent) {
			count(meters.send, took);
			if (answering_)
				turnedAround();
			answering_ = false;
		} else if (did == nucleo_demo::Action::TxFailed) {
			answering_ = false; // given up, and nobody waits for the end of it
		}
		return did;
	}

	nucleo_demo::Action modbus() noexcept
	{
#if TELEMETRY_NUCLEO_MEASURE_BLOCKS
		if (serial_.tx_busy())
			return nucleo_demo::Action::Busy;
		// The interrupt comes one character after the last byte; the rest of the silence is waited here.
		// It is none when more has come meanwhile, which the driver hands over only behind the next
		// interrupt.
		const auto silence = cyclesOf(::telemetry::modbus::rtuFrameSilenceMicroseconds(baud_));
		if (inBytes_ == 0 || serial_.rx_progress() != 0 || clock_.now() - lastByteAt() < silence)
			return nucleo_demo::Action::Idle;
		if (!tooLong_)
			count(meters.take, taking_);
		const auto serving = clock_.now();
		const auto answer =
		    tooLong_ ? resource::Input{}
		             : my_device::modbus.serveRtu(resource::Input{in_}.first(inBytes_), out_);
		const auto served = clock_.now();
		forgetFrame();
		if (answer.empty())
			return nucleo_demo::Action::Refused;
		count(meters.answer, served - serving);
		if (!serial_.send({reinterpret_cast<const std::uint8_t*>(answer.data()), answer.size()}))
			return nucleo_demo::Action::TxFailed;
		count(meters.send, clock_.now() - served);
		turnedAround();
		return nucleo_demo::Action::Sent;
#else
		return nucleo_demo::Action::Idle;
#endif
	}

	static void count(Meter& meter, std::uint32_t took) noexcept
	{
		if (meters.counting)
			meter.add(took);
	}

	// What was asked for with line/Talk begins when its answer is out, and ends by itself.
	void change(std::uint32_t nowMs) noexcept
	{
		if (my_device::talkWanted) {
			if (answering_ || serial_.tx_busy() || endpoint_.tx_active())
				return;
			my_device::talkWanted = false;
			speak(my_device::wanted.Which, my_device::wanted.Baud);
			until_ = nowMs + my_device::wanted.Seconds * 1000u;
			limited_ = true;
		} else if (limited_ && static_cast<std::int32_t>(nowMs - until_) >= 0 && !answering_ &&
		           !serial_.tx_busy() && !endpoint_.tx_active()) {
			limited_ = false;
			speak(Speech::Telemetry, ownBaud);
		}
	}

	void speak(Speech which, std::uint32_t baud) noexcept
	{
		// Where the driver says no it may have changed all the same, and goes on trying by itself.
		// So this is taken for done, and the way back sets the rate again.
		if (baud != baud_)
			(void)serial_.setBaudRate(baud);
		baud_ = baud;
		// Modbus has the meters for itself: they begin and end with it.
		if (which == Speech::ModbusRtu)
			countAnew();
		else if (speech_ == Speech::ModbusRtu)
			meters.counting = false;
		speech_ = which;
		changed_ = true;
		gap();
	}

	void forgetFrame() noexcept
	{
		inBytes_ = 0;
		taking_ = 0;
		tooLong_ = false;
	}

	void turnedAround() noexcept
	{
		count(meters.turnaround, clock_.now() - lastByteAt());
	}

	// The UART says that the line is silent when it was so for the ten bits of one byte.
	[[nodiscard]] std::uint32_t lastByteAt() const noexcept
	{
		return silentAt_.load(std::memory_order_relaxed) - 10 * (clock_.hz() / baud_);
	}

	[[nodiscard]] std::uint32_t cyclesOf(std::uint32_t microseconds) const noexcept
	{
		return clock_.hz() / 1'000'000 * microseconds;
	}

	Serial& serial_;
	Endpoint& endpoint_;
	Clock& clock_;
	nucleo_demo::ServerLoop<Serial, Endpoint> server_;
	std::atomic<std::uint32_t> silentAt_{0};
	std::uint32_t taking_ = 0, turnAt_ = 0, until_ = 0, baud_ = ownBaud;
	Speech speech_ = Speech::Telemetry;
	bool turns_ = false, answering_ = false, limited_ = false, tooLong_ = false, changed_ = false;
	std::size_t inBytes_ = 0;
	std::array<std::byte, ::telemetry::modbus::maxRtuBytes> in_{};
	alignas(32) std::array<std::byte, ::telemetry::modbus::maxRtuBytes> out_{};
};
} // namespace measure
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_MEASURE_LOOP_HPP
