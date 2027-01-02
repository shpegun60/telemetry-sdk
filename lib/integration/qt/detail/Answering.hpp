/*
 * @file Answering.hpp
 * @brief How an Endpoint's answer is made and told: its value as T, its words, one turn of its own.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_INTEGRATION_QT_DETAIL_ANSWERING_HPP
#define TELEMETRY_INTEGRATION_QT_DETAIL_ANSWERING_HPP
#pragma once

#include <integration/dynamic/DynamicClient.hpp>
#include <integration/qt/Answer.hpp>
#include <integration/qt/Values.hpp>

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QVariantList>
#include <QtCore/QVariantMap>

#include <cmath>
#include <concepts>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>

namespace telemetry::integration::qt::detail {
// Who asks: an object whose life bounds the answer.
template<class A>
concept Asker = std::derived_from<A, QObject>;

template<class P>
concept AskerPointer = std::is_pointer_v<std::remove_cvref_t<P>> &&
                       Asker<std::remove_pointer_t<std::remove_cvref_t<P>>>;

// The callback of a request whose answer nobody takes: a failure goes to Qt's log.
struct Unheard {};

template<class F, class T>
concept Hears = std::same_as<std::remove_cvref_t<F>, Unheard> ||
                std::invocable<std::decay_t<F>&, const Answer<T>&>;

// What a T takes from the device.
enum class Shape : std::uint8_t {
	Nothing, // void: whatever comes is left
	Any,     // QVariant
	Bool,
	Whole,
	Real,
	Text,   // QString: a number's text, an enum's name
	Struct, // QVariantMap
	Array,  // QVariantList
	Unknown
};

template<class T>
[[nodiscard]] consteval Shape shapeOf()
{
	if constexpr (std::is_void_v<T>)
		return Shape::Nothing;
	else if constexpr (std::same_as<T, QVariant>)
		return Shape::Any;
	else if constexpr (std::same_as<T, bool>)
		return Shape::Bool;
	else if constexpr (std::floating_point<T>)
		return Shape::Real;
	else if constexpr (std::same_as<T, QString>)
		return Shape::Text;
	else if constexpr (std::same_as<T, QVariantMap>)
		return Shape::Struct;
	else if constexpr (std::same_as<T, QVariantList>)
		return Shape::Array;
	else if constexpr (std::signed_integral<T> || std::unsigned_integral<T>)
		return std::same_as<T, char> || std::same_as<T, wchar_t> || std::same_as<T, char8_t> ||
		               std::same_as<T, char16_t> || std::same_as<T, char32_t>
		           ? Shape::Unknown
		           : Shape::Whole;
	else
		return Shape::Unknown;
}

// The value as T, when T has the value's shape (the Endpoint has seen to it);
// false when this one does not fit it.
template<class T>
[[nodiscard]] bool take(const QVariant& from, T& to)
{
	if constexpr (std::same_as<T, QVariant>) {
		to = from;
	} else if constexpr (shapeOf<T>() == Shape::Whole) {
		if (from.typeId() == QMetaType::ULongLong) {
			const auto whole = from.toULongLong();
			if (!std::in_range<T>(whole))
				return false;
			to = static_cast<T>(whole);
		} else {
			const auto whole = from.toLongLong();
			if (!std::in_range<T>(whole))
				return false;
			to = static_cast<T>(whole);
		}
	} else if constexpr (std::floating_point<T>) {
		// A whole number comes as itself or not at all: rounded, and written back, it
		// would be another one. The ends are the first numbers past the integer's own.
		const auto kept = [&to](auto whole, T end) {
			to = static_cast<T>(whole);
			return to < end && static_cast<decltype(whole)>(to) == whole;
		};
		if (from.typeId() == QMetaType::ULongLong || from.typeId() == QMetaType::UInt)
			return kept(from.toULongLong(), T(18446744073709551616.0));
		if (from.typeId() == QMetaType::LongLong || from.typeId() == QMetaType::Int)
			return kept(from.toLongLong(), T(9223372036854775808.0));
		const auto real = from.toDouble();
		if (std::isfinite(real) && std::abs(real) > double(std::numeric_limits<T>::max()))
			return false;
		to = static_cast<T>(real);
	} else {
		to = from.value<T>();
	}
	return true;
}

// A value as the caller has it, as encodeValue() takes it. An integer goes as
// a 64-bit one, whatever the platform calls its type.
template<class V>
[[nodiscard]] QVariant given(V&& value)
{
	using D = std::remove_cvref_t<V>;
	if constexpr (std::integral<D> && !std::same_as<D, bool>) {
		if constexpr (std::is_signed_v<D>)
			return QVariant(static_cast<qlonglong>(value));
		else
			return QVariant(static_cast<qulonglong>(value));
	} else {
		static_assert(std::convertible_to<V, QVariant>,
		              "A value to write or to call with is a bool, a number, text (an enum's "
		              "name), a QVariantMap for a struct or a QVariantList for an array");
		return QVariant(std::forward<V>(value));
	}
}

// The device answered that it failed, and its own code may have run by then: for a
// write or a call that is not a refusal, which a program may send again.
[[nodiscard]] bool mayHaveRun(const client::ResultView& result) noexcept;
// A number of a device made later than this program, which has no words for it.
[[nodiscard]] QString unknownNumber(std::uint8_t number);
// Why the device, or the connection, did not do it; empty when it was done.
[[nodiscard]] QString whyNot(const client::ResultView& result);
// The same for a request that was not sent and whose refusal has no words yet.
[[nodiscard]] QString whyNotSent(client::Status status);
[[nodiscard]] QString unreadable();

// How a value asked for by name becomes a T: through the shapes of toVariant(). Otherwise why not.
struct TakenByName {
	template<class T>
	[[nodiscard]] static bool take(const dynamic::DynamicResult& result, T& to, QString& why)
	{
		const auto got = result.hasValue() ? toVariant(result.value) : QVariant{};
		if (got.isValid() && detail::take(got, to))
			return true;
		why =
		    got.isValid()
		        ? QStringLiteral("%1 does not fit the type it was asked for in").arg(got.toString())
		        : unreadable();
		return false;
	}
};

// A line in Qt's log, naming the path.
void warn(const QString& path, const QString& why);

struct Answering {
	using Ending = AnswerBase::Ending;

	template<class T>
	[[nodiscard]] static Answer<T> notSent(client::Status status, QString why)
	{
		Answer<T> answer;
		answer.ending_ = status == client::Status::Busy || status == client::Status::QueueFull ||
		                         status == client::Status::PayloadFull
		                     ? Ending::Busy
		                     : Ending::NotDone;
		answer.problem_ = why.isEmpty() ? whyNotSent(status) : std::move(why);
		return answer;
	}

	template<class T, class Taken = TakenByName>
	[[nodiscard]] static Answer<T> of(const dynamic::DynamicResult& result)
	{
		Answer<T> answer;
		const auto& operation = result.operation;
		answer.problem_ = whyNot(operation);
		if (!operation.succeeded()) {
			answer.ending_ =
			    operation.status == client::Status::OutcomeUnknown || mayHaveRun(operation)
			        ? Ending::Unknown
			    : operation.status == client::Status::Ok ? Ending::Refused
			                                             : Ending::NotDone;
			return answer;
		}
		answer.ending_ = Ending::Done;
		if constexpr (!std::is_void_v<T>) {
			T value{};
			QString why;
			const bool read = operation.operation == client::Operation::FieldRead;
			if (Taken::take(result, value, why))
				answer.value_.emplace(std::move(value));
			else
				answer.problem_ = (read ? QString{} : QStringLiteral("it was done, but ")) + why;
		}
		return answer;
	}
};

enum class Verb : std::uint8_t {
	Read,
	Write,
	Call
};

// One request on its way: what the session completes, whoever asked.
class Request {
public:
	explicit Request(QString path) : path_(std::move(path))
	{}

	virtual ~Request() = default;
	Request(const Request&) = delete;
	Request& operator=(const Request&) = delete;

	// What became of it, the connection's end included.
	virtual void complete(const dynamic::DynamicResult& result) = 0;
	// It was not sent; logged when Qt's log has the reason already.
	virtual void refuse(client::Status status, const QString& why, bool logged) = 0;

protected:
	const QString path_;
};

// The same with the asker and what to call. Exactly one of the two functions
// runs, once; the asker is told on a turn of the event loop of its own, never
// from inside the session's work, so that it may ask for the next thing at
// once - and not at all when it is gone by then.
template<class T, class F, class Taken = TakenByName>
class Asked final : public Request {
public:
	template<class G>
	Asked(const QObject* asker, G&& done, const QString& path)
	    : Request(path), asker_(asker), done_(std::make_shared<F>(std::forward<G>(done)))
	{}

	void complete(const dynamic::DynamicResult& result) override
	{
		tell(Answering::of<T, Taken>(result), false);
	}

	void refuse(client::Status status, const QString& why, bool logged) override
	{
		tell(Answering::notSent<T>(status, why), logged);
	}

private:
	void tell(Answer<T> answer, bool logged)
	{
		if constexpr (std::same_as<F, Unheard>) {
			if (!answer && !logged)
				warn(path_, answer.problem());
		} else if (asker_) {
			QMetaObject::invokeMethod(
			    const_cast<QObject*>(asker_.data()),
			    [done = done_, answer = std::move(answer)] {
				    (*done)(answer);
			    },
			    Qt::QueuedConnection);
		}
	}

	const QPointer<const QObject> asker_;
	const std::shared_ptr<F> done_;
};
} // namespace telemetry::integration::qt::detail
#endif
