/*
 * @file Answer.hpp
 * @brief What became of one read, write or call by path: done, with its value, or why not, in words.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * May still change.
 *
 *   const auto limit = session.endpoint("room/Limit");
 *   limit.read<float>(this, [this, limit](const auto& now) {
 *       if (!now)
 *           return say(now.problem());
 *       limit.write(this, now.value() + 0.5F, [this](const auto& answer) {
 *           say(answer ? "done" : answer.problem());
 *       });
 *   });
 */
#ifndef TELEMETRY_INTEGRATION_QT_ANSWER_HPP
#define TELEMETRY_INTEGRATION_QT_ANSWER_HPP
#pragma once

#include <QtCore/QString>

#include <cstdint>
#include <optional>

namespace telemetry::integration::qt {
namespace detail {
struct Answering;
// Ends the program: value() of an answer that has none.
[[noreturn]] void noValue(const QString& problem);

// What an answer says, whatever it is an answer with.
class AnswerBase {
public:
	// Why it was not done, in English, in words to show; empty when it was.
	[[nodiscard]] QString problem() const
	{
		return problem_;
	}

	// Nothing was sent: another change is still on its way, or too many
	// requests wait. The same may be asked again later.
	[[nodiscard]] bool busy() const noexcept
	{
		return ending_ == Ending::Busy;
	}

	// The device answered no.
	[[nodiscard]] bool refused() const noexcept
	{
		return ending_ == Ending::Refused;
	}

	// The write or the call was sent and no answer came, so it may have been
	// done. Nothing repeats it: read the device before you do. Never so for a
	// read, which changes nothing.
	[[nodiscard]] bool unknown() const noexcept
	{
		return ending_ == Ending::Unknown;
	}

protected:
	enum class Ending : std::uint8_t {
		NotDone,
		Done,
		Busy,
		Refused,
		Unknown
	};

	AnswerBase() = default;

	QString problem_;
	Ending ending_ = Ending::NotDone;

	friend struct Answering;
};
} // namespace detail

// What ConnectionSession::Endpoint tells the asker of a read<T>(), a write()
// or a call<T>(). True when it was done, with the value here; otherwise
// problem() says why. busy(), refused() and unknown() tell apart what a
// program may want to treat differently; all three are false for the rest (no
// connection, a path the device does not have, a read that got no answer).
// May still change.
template<class T>
class Answer : public detail::AnswerBase {
public:
	[[nodiscard]] explicit operator bool() const noexcept
	{
		return value_.has_value();
	}

	// Only when the answer is true; it ends the program with problem() when not.
	[[nodiscard]] const T& value() const
	{
		if (!value_)
			detail::noValue(problem_);
		return *value_;
	}

private:
	Answer() = default;

	std::optional<T> value_;

	friend struct detail::Answering;
};

// The answer to a write, a Command, or a Service called for no value: done or
// not. A Command the device accepted and goes on with is done.
template<>
class Answer<void> : public detail::AnswerBase {
public:
	[[nodiscard]] explicit operator bool() const noexcept
	{
		return ending_ == Ending::Done;
	}

private:
	Answer() = default;

	friend struct detail::Answering;
};
} // namespace telemetry::integration::qt
#endif
