/*
 * @file SettingsFile.hpp
 * @brief The showcase's settings as one text, /cfg/settings.csv: read, changed, written back.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 *
 * What comes is collected in a buffer of its own, and counts once the last piece of it is
 * there and all of it makes sense. So a write that is cut in the middle, or has one wrong
 * number, leaves every setting as it was. The first piece begins anew, and every other has
 * to begin where the one before it ended: nothing is put together of two writings. Only two
 * programs that write at the same moment, in turns and in pieces of one size, cannot be told
 * apart, for a piece does not say whose it is. MyDevice.hpp includes it after its settings.
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_SHOWCASE_SETTINGS_FILE_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_SHOWCASE_SETTINGS_FILE_HPP
#pragma once
#include <resource/Resource.hpp>
#include <array>
#include <cstring>
#include <span>
#include <string_view>

namespace my_device {
// Public methods, the ones a file of a device has:
// - size(): Always the same: a write cannot change how long a file is.
// - read(): The settings as they are at the first piece.
// - write(): Collects, and takes all of them with the last piece or none.
class SettingsFile {
public:
	[[nodiscard]] resource::FileSize size() const noexcept
	{
		return coming_.size();
	}

	resource::ReadResult read(resource::Cursor at, resource::Output into) const noexcept
	{
		if (at == 0)
			said_ = text(held());
		return resource::BytesFile(std::as_bytes(std::span(said_))).read(at, into);
	}

	resource::WriteResult write(resource::Cursor at, resource::Input piece, bool last) noexcept
	{
		if ((at != 0 && at != next_) || piece.size() > coming_.size() - at)
			return {resource::Status::InvalidCursor, at};
		std::memcpy(coming_.data() + at, piece.data(), piece.size());
		next_ = last ? 0 : at + piece.size();
		if (last && (at + piece.size() != coming_.size() || !take()))
			return {resource::Status::InvalidData, at};
		return {resource::Status::Ok, at + piece.size(), static_cast<std::uint32_t>(piece.size()),
		        last};
	}

private:
	// Each number in the same seven places, so that the text is always as long.
	static constexpr std::string_view form = "setting,value\n"
	                                         "waves/Period,0000.00\n"
	                                         "scope/Signal.Amplitude,0000.00\n"
	                                         "scope/Signal.Frequency,0000.00\n"
	                                         "scope/Signal.Noise,0000.00\n"
	                                         "scope/Harmonics.Third,0000.00\n"
	                                         "scope/Harmonics.Fifth,0000.00\n"
	                                         "scope/Harmonics.Seventh,0000.00\n"
	                                         "scope/Harmonics.Eleventh,0000.00\n"
	                                         "motor/Setpoint,0000.00\n"
	                                         "motor/Ramp,0000.00\n";
	static constexpr std::size_t digits = 7;
	using Text = std::array<char, form.size()>;
	using Numbers = std::array<float, 10>;

	// What the device holds now, in the order of the lines.
	static Numbers held() noexcept
	{
		return {wavePeriod,      signal.Amplitude, signal.Frequency,  signal.Noise,
		        harmonics.Third, harmonics.Fifth,  harmonics.Seventh, harmonics.Eleventh,
		        motor.setpoint,  motor.ramp};
	}

	// Calls each(number, its place) for the last seven characters of every line after the first.
	template<class Each>
	static void everyNumber(Each each) noexcept
	{
		std::size_t end = form.find('\n');
		for (std::size_t number = 0; number < Numbers{}.size(); ++number) {
			end = form.find('\n', end + 1);
			each(number, end - digits);
		}
	}

	static Text text(const Numbers& numbers) noexcept
	{
		Text out;
		std::memcpy(out.data(), form.data(), out.size());
		everyNumber([&](std::size_t number, std::size_t at) {
			auto hundredths = static_cast<std::uint32_t>(numbers[number] * 100 + 0.5f);
			for (std::size_t place = digits; place-- != 0;)
				if (place != digits - 3) { // the point
					out[at + place] = static_cast<char>('0' + hundredths % 10);
					hundredths /= 10;
				}
		});
		return out;
	}

	// All of them in the very words in which the device says them, each where it may be. A
	// number that comes as it would be read now stays what it is, to its last digit.
	[[nodiscard]] bool take() noexcept
	{
		Numbers numbers = held();
		const Text now = text(numbers);
		everyNumber([&](std::size_t number, std::size_t at) {
			if (std::memcmp(coming_.data() + at, now.data() + at, digits) == 0)
				return;
			std::uint32_t hundredths = 0;
			for (std::size_t place = 0; place < digits; ++place)
				if (place != digits - 3)
					hundredths =
					    hundredths * 10 + static_cast<std::uint8_t>(coming_[at + place] - '0') % 10;
			numbers[number] = static_cast<float>(hundredths) / 100;
		});
		const auto [period, amplitude, frequency, noise, third, fifth, seventh, eleventh, setpoint,
		            ramp] = numbers;
		const Signal nextSignal{amplitude, frequency, noise, signal.Form};
		const Harmonics nextHarmonics{third, fifth, seventh, eleventh};
		if (text(numbers) != coming_ || checkSignal(nextSignal) != ts::WriteResult::Applied ||
		    checkHarmonics(nextHarmonics) != ts::WriteResult::Applied || period < 1 ||
		    period > 60 || setpoint > 3000 || ramp < 10 || ramp > 5000)
			return false;
		wavePeriod = period;
		signal = nextSignal;
		harmonics = nextHarmonics;
		motor.setpoint = setpoint;
		motor.ramp = ramp;
		return true;
	}

	mutable Text said_{};
	Text coming_{};
	resource::Cursor next_ = 0; // where the next piece has to begin
};
} // namespace my_device
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_SHOWCASE_SETTINGS_FILE_HPP
