/*
 * @file TypedDevice.hpp
 * @brief What a generated <name>::Device is made of: its values with their types over a connection.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * `generate --qt-session` writes a class whose members are the ones below, one for
 * each value, Command and Service, and a program uses that class:
 *
 *   thermostat::Device device{session};
 *   device.room.Limit.read(this, [this](const auto& now) {
 *       if (!now)
 *           return say(now.problem());
 *       device.room.Limit.write(this, now.value() + 0.5F, [this](const auto& answer) {
 *           say(answer ? "done" : answer.problem());
 *       });
 *   });
 *
 * They ask through the session's own queue and answer as ConnectionSession::Endpoint
 * does by name (Answer.hpp). May still change.
 */
#ifndef TELEMETRY_INTEGRATION_QT_DETAIL_TYPED_DEVICE_HPP
#define TELEMETRY_INTEGRATION_QT_DETAIL_TYPED_DEVICE_HPP
#pragma once

#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/DeviceTypes.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

namespace telemetry::integration::qt::detail {
// Where one value, Command or Service of the description stands, and what may be done with it.
struct TypedPlace {
	enum class Kind : std::uint8_t {
		OnlyRead,
		ReadAndWritten,
		Command,
		Service
	};
	const char* path;
	std::uint32_t id;
	Kind kind;
	// Nothing else of the device has this path.
	bool known;
};

// A path as a template argument: device.read<"room/Limit">(...).
template<std::size_t N>
struct TypedPath {
	char text[N]{};

	consteval TypedPath(const char (&value)[N]) noexcept
	{
		for (std::size_t i = 0; i < N; ++i)
			text[i] = value[i];
	}
};

// The place at a path, or the number of places when the device has none there.
template<std::size_t Places, std::size_t N>
[[nodiscard]] consteval std::size_t placeOf(const TypedPlace (&places)[Places],
                                            const TypedPath<N>& path) noexcept
{
	const std::string_view wanted{path.text, N - 1};
	for (std::size_t i = 0; i < Places; ++i)
		if (places[i].known && places[i].path == wanted)
			return i;
	return Places;
}

// Not constexpr: named by the compiler when a number in the program is one its Field cannot hold.
template<class T>
void thisFieldCannotHoldThatNumber();

template<class T>
inline constexpr bool isNumber = std::is_arithmetic_v<T> && !std::same_as<T, bool>;

// A number on its way into a Field that holds T. What could spoil it does not
// compile: one with a fraction for a whole number, a type wider than the Field's
// for a value that is known only when the program runs. One that stands in the
// program is looked at by the compiler: 5 goes into a u8 and 25.0 into a float,
// 300 and 1e300 do not. A type as wide as the Field's with the other sign, and
// an int for a float, compile, and the value is looked at before it is sent.
template<class T>
class Given {
	template<class V>
	static constexpr bool fraction = std::floating_point<V> && std::integral<T>;
	template<class V>
	static constexpr bool narrow =
	    std::floating_point<V> == std::floating_point<T> ? sizeof(V) <= sizeof(T) : sizeof(V) <= 4;

public:
	template<class V>
	    requires(isNumber<V> && !fraction<V> && narrow<V>)
	constexpr Given(V value) noexcept : value_(static_cast<T>(value))
	{
		if constexpr (std::integral<V>) {
			given_ = static_cast<std::uint64_t>(value);
			negative_ = value < V{};
			fits_ = same(value);
		}
	}

	template<class V>
	    requires(isNumber<V> && !fraction<V> && !narrow<V>)
	consteval Given(V value) : value_(static_cast<T>(value))
	{
		if (std::floating_point<V> ? !(value <= std::numeric_limits<T>::max() &&
		                               value >= std::numeric_limits<T>::lowest())
		                           : !same(value))
			thisFieldCannotHoldThatNumber<T>();
	}

	template<class V>
	    requires(isNumber<V> && fraction<V>)
	Given(V)
	{
		static_assert(std::same_as<V, void>,
		              "This Field holds whole numbers, and the value given may have a fraction. "
		              "Round it first: qRound(value)");
	}

	[[nodiscard]] constexpr const T& value() const noexcept
	{
		return value_;
	}

	// Why it cannot be sent; empty when it can.
	[[nodiscard]] QString misfit() const
	{
		return fits_ ? QString{}
		             : QStringLiteral("%1 does not fit this Field")
		                   .arg(negative_ ? QString::number(static_cast<std::int64_t>(given_))
		                                  : QString::number(given_));
	}

private:
	// Whether a whole number is itself as a T. A float that rounds it holds another one.
	template<class V>
	static constexpr bool same(V value) noexcept
	{
		const auto kept = static_cast<T>(value);
		if constexpr (std::floating_point<T>) {
			// The first number past the integer's own; what is there cannot be turned back.
			constexpr auto end = T(std::numeric_limits<V>::max() / 2 + 1) * 2;
			return kept < end && static_cast<V>(kept) == value;
		} else {
			return static_cast<V>(kept) == value && (kept < T{}) == (value < V{});
		}
	}

	T value_;
	// The whole number as it was given, for the words.
	std::uint64_t given_ = 0;
	bool negative_ = false, fits_ = true;
};

template<>
class Given<bool> {
public:
	template<std::same_as<bool> V>
	constexpr Given(V value) noexcept : value_(value)
	{}

	[[nodiscard]] constexpr const bool& value() const noexcept
	{
		return value_;
	}

	[[nodiscard]] QString misfit() const
	{
		return {};
	}

private:
	bool value_;
};

// What write() takes: a number as above, and a struct, one of a list of names or an array
// as exactly the generated type, {21, Mode::Heating} included.
template<class T>
using GivenFor = std::conditional_t<std::is_arithmetic_v<T>, Given<T>, const T&>;

// How an answer's bytes become the generated type. Types has the description's
// fingerprint and its codec.
template<class Types>
struct TakenByTypes {
	template<class T>
	[[nodiscard]] static bool take(const dynamic::DynamicResult& result, T& to, QString& why)
	{
		const auto bytes = result.value.bytes();
		if (result.hasValue() && bytes && Types::decode(bytes.value, to))
			return true;
		why = unreadable();
		return false;
	}
};

// The requests, for every description alike (ConnectionSession.cpp). Each checks that the
// session is connected to a device of that description, and tells request once.
struct TypedCalls {
	static void read(const QPointer<ConnectionSession>& session, const TypedPlace& place,
	                 std::uint64_t fingerprint, std::uint32_t timeoutMs,
	                 const std::shared_ptr<Request>& request);
	// A write, a Command or a Service with its bytes; misfit, when there is one, is why it is
	// not to be sent.
	static void change(const QPointer<ConnectionSession>& session, const TypedPlace& place,
	                   std::uint64_t fingerprint, const QByteArray& bytes, const QString& misfit,
	                   std::uint32_t timeoutMs, const std::shared_ptr<Request>& request);
};

// What the members have in common.
template<class Types>
class TypedMember {
public:
	TypedMember(ConnectionSession& session, const TypedPlace& place) noexcept
	    : session_(&session), place_(&place)
	{}

protected:
	template<class T, class F>
	[[nodiscard]] std::shared_ptr<Request> asked(const QObject* asker, F&& done) const
	{
		return std::make_shared<Asked<T, std::decay_t<F>, TakenByTypes<Types>>>(
		    asker, std::forward<F>(done), QString::fromUtf8(place_->path));
	}

	template<class Q>
	[[nodiscard]] static QByteArray bytesOf(const Q& value)
	{
		QByteArray bytes(static_cast<qsizetype>(Types::template wireSize<Q>), Qt::Uninitialized);
		return Types::encode(value, {reinterpret_cast<std::byte*>(bytes.data()),
		                             static_cast<std::size_t>(bytes.size())})
		           ? bytes
		           : QByteArray{};
	}

	template<class T, class F>
	void change(const QObject* asker, const QByteArray& bytes, const QString& misfit, F&& done,
	            std::uint32_t timeoutMs) const
	{
		TypedCalls::change(session_, *place_, Types::fingerprint, bytes, misfit, timeoutMs,
		                   asked<T>(asker, std::forward<F>(done)));
	}

	QPointer<ConnectionSession> session_;
	const TypedPlace* place_;
};

// A Field the device only lets be read: it has no write().
template<class Types, class T>
class ReadOnlyField : public TypedMember<Types> {
public:
	using Value = T;
	using TypedMember<Types>::TypedMember;

	// The value as it is on the device now. done takes a const Answer<T>&, once, on a turn of
	// its own, while asker lives.
	template<Hears<T> F>
	void read(const QObject* asker, F&& done, std::uint32_t timeoutMs = 30000) const
	{
		TypedCalls::read(this->session_, *this->place_, Types::fingerprint, timeoutMs,
		                 this->template asked<T>(asker, std::forward<F>(done)));
	}
};

template<class Types, class T>
class Field : public ReadOnlyField<Types, T> {
public:
	using ReadOnlyField<Types, T>::ReadOnlyField;

	// Writes the whole value. Without done, a write that was not done is said in Qt's log.
	template<Hears<void> F = Unheard>
	void write(const QObject* asker, GivenFor<T> value, F&& done = {},
	           std::uint32_t timeoutMs = 30000) const
	{
		if constexpr (std::is_arithmetic_v<T>)
			this->template change<void>(asker, this->bytesOf(value.value()), value.misfit(),
			                            std::forward<F>(done), timeoutMs);
		else
			this->template change<void>(asker, this->bytesOf(value), {}, std::forward<F>(done),
			                            timeoutMs);
	}
};

// A Command or a Service that takes a Q and answers an R; void where there is none.
template<class Types, class Q, class R>
class Callable : public TypedMember<Types> {
public:
	using Request = Q;
	using Response = R;
	using TypedMember<Types>::TypedMember;

	// device.system.Add.call(this, {3, 4}, [this](const auto& sum) { ... sum.value().value ... })
	template<Hears<R> F = Unheard>
	void call(const QObject* asker, const Q& request, F&& done = {},
	          std::uint32_t timeoutMs = 30000) const
	{
		this->template change<R>(asker, this->bytesOf(request), {}, std::forward<F>(done),
		                         timeoutMs);
	}
};

template<class Types, class R>
class Callable<Types, void, R> : public TypedMember<Types> {
public:
	using Request = void;
	using Response = R;
	using TypedMember<Types>::TypedMember;

	template<Hears<R> F = Unheard>
	void call(const QObject* asker, F&& done = {}, std::uint32_t timeoutMs = 30000) const
	{
		this->template change<R>(asker, {}, {}, std::forward<F>(done), timeoutMs);
	}
};
} // namespace telemetry::integration::qt::detail
#endif
