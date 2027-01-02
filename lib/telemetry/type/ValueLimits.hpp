/*
 * @file ValueLimits.hpp
 * @brief Ranges, units and defaults of values: the descriptor's Range, Unit and Default attributes.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

/*
 * A struct's limits are written once, beside the struct, as a TypeReflection
 * specialisation in the branch file:
 *   template<> struct telemetry::reflection::TypeReflection<adc::Config> {
 *       static constexpr auto limits = telemetry::memberLimits(
 *           telemetry::range("rateHz", 100, 10000), telemetry::unit("rateHz", "Hz"),
 *           telemetry::defaults());
 *   };
 * range(member, low, high) and unit(member, text) apply to a member that is a
 * number or a std::array of numbers (every element); defaults() takes every
 * member's value in T{} - the initialisers are the defaults - and
 * defaults("a", "b") only the members named. For a struct without initialisers
 * that cannot be given any, as one of generated code, the values stand beside
 * the limits: static constexpr T initial{...}; defaults() reads that instead of
 * T{}. It reads no other: what a struct has for a member that is a struct stands
 * in its own initial, whatever that member's type gives. (initial may still
 * change.) Member names are checked against the struct's own; a bound must fit
 * the member's type exactly; a default outside its range, a range on a bool or
 * an enum, and a unit longer than 32 bytes are build errors. A Field of a number
 * type takes the same as options:
 * field(...).range(low, high).unit("V").defaultValue(1.5f).step(0.5f).
 * step(member, value) and .step(value) give the increment a client's editor
 * moves a number by (VL-2): positive, exactly a value of the type; advisory,
 * any value inside the range is still accepted.
 * decimals(member, 1) and .decimals(1) say how many digits behind the point are
 * shown of a float or a double, or of each in an array: a word to whoever shows
 * the value, which stays whole everywhere else. (May still change.)
 *
 * Writing a limit is the opt-in: nothing is invented. The encoders here make
 * the attribute bytes the descriptor carries (WireV3 "Value limits"); with
 * TELEMETRY_VALUE_LIMITS 0 no limit reaches an image.
 */

#ifndef TELEMETRY_TYPE_VALUE_LIMITS_HPP
#define TELEMETRY_TYPE_VALUE_LIMITS_HPP
#pragma once

#include "Traits.hpp"
#include "../Config.hpp"
#include "../reflection/TypeName.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <span>
#include <string_view>
#include <type_traits>

namespace telemetry {
namespace limits_detail {

// The SDK advisory tags of a value (WireV3, attribute area).
inline constexpr std::uint8_t rangeTag = 0x01;
inline constexpr std::uint8_t unitTag = 0x02;
inline constexpr std::uint8_t defaultTag = 0x03;
inline constexpr std::uint8_t stepTag = 0x04;
inline constexpr std::uint8_t decimalsTag = 0x06;
inline constexpr std::size_t maxUnitBytes = 32;
inline constexpr int maxDecimals = 9;
inline constexpr std::size_t attributeHeaderBytes = 5;

// Each of these stops a build at the limit written wrong; the compiler names
// the function in its error.
[[noreturn]] inline void
limitNamesNoMember() noexcept // range/unit/defaults: no member has this name
{
	std::abort();
}

[[noreturn]] inline void
limitOnNonNumber() noexcept // range/unit: the member is not a number or an array of numbers
{
	std::abort();
}

[[noreturn]] inline void
boundDoesNotFitType() noexcept // range: a bound is not exactly a value of the member's type
{
	std::abort();
}

[[noreturn]] inline void rangeLowAboveHigh() noexcept // range: low is greater than high
{
	std::abort();
}

[[noreturn]] inline void
unitNotValid() noexcept // unit: 1 to 32 bytes of UTF-8 without control characters
{
	std::abort();
}

[[noreturn]] inline void defaultOutsideRange() noexcept // the default value is outside its range
{
	std::abort();
}

[[noreturn]] inline void limitWrittenTwice() noexcept // the same kind of limit for one member twice
{
	std::abort();
}

[[noreturn]] inline void stepNotPositive() noexcept // step: the step is zero or negative
{
	std::abort();
}

[[noreturn]] inline void decimalsNotValid() noexcept // decimals: 0 to 9
{
	std::abort();
}

[[noreturn]] inline void
decimalsOnNonFloat() noexcept // decimals: the member is not a float, a double or an array of them
{
	std::abort();
}

// A default holds an enum code that is no entry of the enum E's dictionary (a
// host refuses the whole descriptor for it). Give the member an initializer
// that is an enumerator, or add the code to the dictionary (enumEntries).
template<class E>
[[noreturn]] void enumDefaultNotInDictionary() noexcept
{
	std::abort();
}

// A bound as written: an integer or a floating value, converted exactly to
// the member's type when the attribute is made.
struct Bound {
	enum class Kind : std::uint8_t {
		Signed,
		Unsigned,
		Floating
	};
	Kind kind = Kind::Signed;
	std::int64_t signedValue = 0;
	std::uint64_t unsignedValue = 0;
	double floating = 0;

	template<class A>
	    requires(std::is_arithmetic_v<A> && !std::is_same_v<A, bool>)
	constexpr Bound(A value) noexcept // NOLINT: a bound is written as a literal
	{
		if constexpr (std::is_floating_point_v<A>) {
			kind = Kind::Floating;
			floating = static_cast<double>(value);
		} else if constexpr (std::is_signed_v<A>) {
			kind = Kind::Signed;
			signedValue = value;
		} else {
			kind = Kind::Unsigned;
			unsignedValue = value;
		}
	}
};

enum class ItemKind : std::uint8_t {
	Range,
	Unit,
	Defaults,
	Step,
	Decimals
};

// One written limit; an empty member on Defaults means every member.
struct Item {
	ItemKind kind = ItemKind::Range;
	std::string_view member{};
	Bound low{0};
	Bound high{0};
	std::string_view unit{};
};

template<std::size_t N>
struct Items {
	std::array<Item, N> items{};
};

template<class T>
inline constexpr std::size_t itemCount = 1;

template<std::size_t N>
inline constexpr std::size_t itemCount<Items<N>> = N;

template<std::size_t N>
constexpr void append(std::array<Item, N>& out, std::size_t& at, const Item& item) noexcept
{
	out[at++] = item;
}

template<std::size_t N, std::size_t M>
constexpr void append(std::array<Item, N>& out, std::size_t& at, const Items<M>& list) noexcept
{
	for (const auto& item : list.items)
		out[at++] = item;
}

// A number: a scalar other than bool.
template<class T>
inline constexpr bool number = detail::scalar<T> && !std::is_same_v<T, bool>;

template<class T>
struct Element {
	using type = T;
	static constexpr std::size_t count = 1;
};

template<class E, std::size_t N>
struct Element<std::array<E, N>> {
	using type = E;
	static constexpr std::size_t count = N;
};

// What range(), unit() and step() apply to: a number, or a std::array of numbers.
template<class T>
inline constexpr bool limitable = number<typename Element<T>::type>;

// What decimals() applies to: a float or a double, or a std::array of them.
template<class T>
inline constexpr bool fractional =
    limitable<T> && std::is_floating_point_v<typename Element<T>::type>;

// The exact value of a bound in type S, or a build error.
template<class S>
constexpr S convert(const Bound& bound) noexcept
{
	if constexpr (std::is_floating_point_v<S>) {
		if (bound.kind == Bound::Kind::Floating) {
			const double value = bound.floating;
			if (!(value == value) || value > std::numeric_limits<double>::max() ||
			    value < -std::numeric_limits<double>::max())
				boundDoesNotFitType();
			if constexpr (std::is_same_v<S, float>)
				if (value > std::numeric_limits<float>::max() ||
				    value < -std::numeric_limits<float>::max())
					boundDoesNotFitType();
			return static_cast<S>(value);
		}
		if (bound.kind == Bound::Kind::Signed) {
			const auto result = static_cast<S>(bound.signedValue);
			if (result >= static_cast<S>(9223372036854775808.0) ||
			    static_cast<std::int64_t>(result) != bound.signedValue)
				boundDoesNotFitType();
			return result;
		}
		const auto result = static_cast<S>(bound.unsignedValue);
		if (result >= static_cast<S>(18446744073709551616.0) ||
		    static_cast<std::uint64_t>(result) != bound.unsignedValue)
			boundDoesNotFitType();
		return result;
	} else {
		if (bound.kind == Bound::Kind::Floating) {
			const double value = bound.floating;
			// The exclusive power-of-two upper bound, exact in a double: for a 64-bit
			// type max() rounds up to 2^63 or 2^64, which is not a value of the type
			// and whose cast is undefined (as in NumberConversion.hpp).
			constexpr double upper =
			    static_cast<double>(std::numeric_limits<S>::max() / 2 + 1) * 2.0;
			if (!(value == value) ||
			    value < static_cast<double>(std::numeric_limits<S>::lowest()) || value >= upper)
				boundDoesNotFitType();
			const auto result = static_cast<S>(value);
			if (static_cast<double>(result) != value)
				boundDoesNotFitType();
			return result;
		}
		if (bound.kind == Bound::Kind::Signed) {
			const auto value = bound.signedValue;
			if constexpr (std::is_signed_v<S>) {
				if (value < static_cast<std::int64_t>(std::numeric_limits<S>::lowest()) ||
				    value > static_cast<std::int64_t>(std::numeric_limits<S>::max()))
					boundDoesNotFitType();
			} else {
				if (value < 0 || static_cast<std::uint64_t>(value) > std::numeric_limits<S>::max())
					boundDoesNotFitType();
			}
			return static_cast<S>(value);
		}
		const auto value = bound.unsignedValue;
		if (value > static_cast<std::uint64_t>(std::numeric_limits<S>::max()))
			boundDoesNotFitType();
		return static_cast<S>(value);
	}
}

// UTF-8 without a control character.
constexpr bool plainText(std::string_view text) noexcept
{
	std::size_t i = 0;
	while (i < text.size()) {
		const auto c = static_cast<unsigned char>(text[i]);
		if (c < 0x20 || c == 0x7f)
			return false;
		const std::size_t extra = c < 0x80             ? 0
		                          : (c & 0xe0) == 0xc0 ? 1
		                          : (c & 0xf0) == 0xe0 ? 2
		                          : (c & 0xf8) == 0xf0 ? 3
		                                               : 9;
		if (extra == 9 || (extra == 1 && c < 0xc2) || i + extra >= text.size())
			return false;
		std::uint32_t code = extra == 0 ? c : c & (0x3fu >> extra);
		for (std::size_t k = 1; k <= extra; ++k) {
			const auto next = static_cast<unsigned char>(text[i + k]);
			if ((next & 0xc0) != 0x80)
				return false;
			code = (code << 6) | (next & 0x3fu);
		}
		if ((extra == 2 && (code < 0x800 || (code >= 0xd800 && code <= 0xdfff))) ||
		    (extra == 3 && (code < 0x10000 || code > 0x10ffff)))
			return false;
		i += extra + 1;
	}
	return true;
}

// 1..32 bytes of UTF-8, no control character.
constexpr bool unitValid(std::string_view text) noexcept
{
	return !text.empty() && text.size() <= maxUnitBytes && plainText(text);
}

// Little-endian wire bytes, written at compile time.
template<std::size_t N>
struct Bytes {
	std::array<std::byte, N> data{};
	std::conditional_t<(N <= 0xff), std::uint8_t,
	                   std::conditional_t<(N <= 0xffff), std::uint16_t, std::uint32_t>>
	    size = 0;

	constexpr void byte(std::uint8_t value) noexcept
	{
		data[size++] = static_cast<std::byte>(value);
	}

	constexpr void integer(std::uint64_t value, std::size_t width) noexcept
	{
		for (std::size_t i = 0; i < width; ++i)
			byte(static_cast<std::uint8_t>(value >> (8 * i)));
	}

	constexpr void text(std::string_view value) noexcept
	{
		integer(value.size(), 4);
		for (const char c : value)
			byte(static_cast<std::uint8_t>(static_cast<unsigned char>(c)));
	}

	// Moves what stands from one place on to another.
	constexpr void move(std::size_t from, std::size_t to) noexcept
	{
		const auto begin = data.begin(), end = begin + size;
		if (from < to)
			std::copy_backward(begin + from, end, end + (to - from));
		else if (to < from)
			std::fill(std::copy(begin + from, end, begin + to), end, std::byte{});
	}

	[[nodiscard]] constexpr std::uint64_t integerAt(std::size_t at,
	                                                std::size_t width) const noexcept
	{
		std::uint64_t value = 0;
		for (std::size_t i = 0; i < width; ++i)
			value |= std::to_integer<std::uint64_t>(data[at + i]) << (8 * i);
		return value;
	}
};

template<class S>
constexpr std::uint64_t scalarBits(S value) noexcept
{
	if constexpr (std::is_same_v<S, bool>)
		return value ? 1u : 0u;
	else if constexpr (std::is_same_v<S, float>)
		return std::bit_cast<std::uint32_t>(value);
	else if constexpr (std::is_same_v<S, double>)
		return std::bit_cast<std::uint64_t>(value);
	else if constexpr (std::is_enum_v<S>)
		return static_cast<std::uint64_t>(static_cast<std::underlying_type_t<S>>(value));
	else
		return static_cast<std::uint64_t>(value);
}

// The number whose scalarBits() these are.
template<class S>
constexpr S scalarOf(std::uint64_t bits) noexcept
{
	if constexpr (std::is_same_v<S, float>)
		return std::bit_cast<float>(static_cast<std::uint32_t>(bits));
	else if constexpr (std::is_same_v<S, double>)
		return std::bit_cast<double>(bits);
	else
		return static_cast<S>(bits);
}

template<class T, class Sink>
constexpr void encodeValue(const T& value, Sink& sink) noexcept;

template<class T, class Sink, std::size_t... I>
constexpr void encodeMembers(const T& value, Sink& sink, std::index_sequence<I...>) noexcept
{
	(encodeValue(reflection::get<I>(value), sink), ...);
}

// A value's canonical wire bytes (WireV3 "Value encoding"), at compile time.
template<class T, class Sink>
constexpr void encodeValue(const T& value, Sink& sink) noexcept
{
	if constexpr (Type<T>::kind == TypeKind::Enum) {
		using Raw = typename Type<T>::Underlying;
		using Unsigned = std::make_unsigned_t<Raw>;
		bool known = false;
		[&]<std::size_t... I>(std::index_sequence<I...>) {
			((known = known || static_cast<Unsigned>(static_cast<Raw>(value)) ==
			                       static_cast<Unsigned>(static_cast<Raw>(
			                           reflection::Enum<T>::template entryValue<I>()))),
			 ...);
		}(std::make_index_sequence<reflection::Enum<T>::entryCount>{});
		if (!known)
			enumDefaultNotInDictionary<T>();
		sink.integer(scalarBits(value), wireSize<T>);
	} else if constexpr (Type<T>::kind == TypeKind::Scalar) {
		sink.integer(scalarBits(value), wireSize<T>);
	} else if constexpr (Type<T>::kind == TypeKind::Array) {
		for (const auto& element : value)
			encodeValue(element, sink);
	} else {
		encodeMembers(value, sink, std::make_index_sequence<Type<T>::memberCount>{});
	}
}

template<class S>
constexpr void requireRangeOrder(S low, S high) noexcept
{
	if (high < low)
		rangeLowAboveHigh();
}

template<class S>
constexpr void requirePositive(S step) noexcept
{
	if (!(S{} < step))
		stepNotPositive();
}

template<class T, class S>
constexpr void requireInside(const T& value, S low, S high) noexcept
{
	if constexpr (Type<T>::kind == TypeKind::Array) {
		for (const auto& element : value)
			if (element < low || high < element)
				defaultOutsideRange();
	} else if (value < low || high < value) {
		defaultOutsideRange();
	}
}

// The members' limits of T, from TypeReflection<T>::limits.
template<class T>
consteval bool writesLimits() noexcept
{
	if constexpr (TELEMETRY_VALUE_LIMITS == 0 || Type<T>::kind != TypeKind::Struct)
		return false;
	else
		return requires { reflection::TypeReflection<T>::limits; };
}

// What defaults() reads: TypeReflection<T>::initial where that is written, else T{}.
template<class T>
consteval T initialValue() noexcept
{
	if constexpr (requires { reflection::TypeReflection<T>::initial; })
		return reflection::TypeReflection<T>::initial;
	else
		return T{};
}

template<class T>
inline constexpr std::size_t memberCountOf = Type<T>::memberCount;

template<class T, std::size_t I>
using MemberOf = typename Type<T>::template Member<I>::Native;

// Upper bound of T's attribute bytes: five areas, each a bitmap and every
// member's widest item.
template<class T, std::size_t... I>
consteval std::size_t maxStructAttributeBytes(std::index_sequence<I...>) noexcept
{
	constexpr std::size_t bitmap = (sizeof...(I) + 7) / 8;
	return 5 * (attributeHeaderBytes + bitmap) + (std::size_t{0} + ... +
	                                              (3 * sizeof(std::uint64_t) + 4 + maxUnitBytes +
	                                               1 + std::size_t{wireSize<MemberOf<T, I>>}));
}

// One member's part of one tag: whether it has an item and the item's bytes.
template<class T, std::size_t I>
struct MemberItems {
	using Member = MemberOf<T, I>;
	static constexpr std::string_view name = Type<T>::template Member<I>::name;

	template<class Sink>
	static consteval bool range(Sink* sink) noexcept
	{
		constexpr const auto& written = reflection::TypeReflection<T>::limits.items;
		bool found = false;
		for (const auto& item : written) {
			if (item.kind != ItemKind::Range || item.member != name)
				continue;
			if (found)
				limitWrittenTwice();
			found = true;
			if constexpr (!limitable<Member>) {
				limitOnNonNumber();
			} else {
				using S = typename Element<Member>::type;
				const S low = convert<S>(item.low);
				const S high = convert<S>(item.high);
				requireRangeOrder(low, high);
				if (sink) {
					sink->integer(scalarBits(low), sizeof(S));
					sink->integer(scalarBits(high), sizeof(S));
				}
			}
		}
		return found;
	}

	template<class Sink>
	static consteval bool step(Sink* sink) noexcept
	{
		constexpr const auto& written = reflection::TypeReflection<T>::limits.items;
		bool found = false;
		for (const auto& item : written) {
			if (item.kind != ItemKind::Step || item.member != name)
				continue;
			if (found)
				limitWrittenTwice();
			found = true;
			if constexpr (!limitable<Member>) {
				limitOnNonNumber();
			} else {
				using S = typename Element<Member>::type;
				const S value = convert<S>(item.low);
				requirePositive(value);
				if (sink)
					sink->integer(scalarBits(value), sizeof(S));
			}
		}
		return found;
	}

	template<class Sink>
	static consteval bool decimals(Sink* sink) noexcept
	{
		constexpr const auto& written = reflection::TypeReflection<T>::limits.items;
		bool found = false;
		for (const auto& item : written) {
			if (item.kind != ItemKind::Decimals || item.member != name)
				continue;
			if (found)
				limitWrittenTwice();
			found = true;
			if constexpr (!fractional<Member>)
				decimalsOnNonFloat();
			if (sink)
				sink->byte(static_cast<std::uint8_t>(item.low.signedValue));
		}
		return found;
	}

	template<class Sink>
	static consteval bool unit(Sink* sink) noexcept
	{
		constexpr const auto& written = reflection::TypeReflection<T>::limits.items;
		bool found = false;
		for (const auto& item : written) {
			if (item.kind != ItemKind::Unit || item.member != name)
				continue;
			if (found)
				limitWrittenTwice();
			found = true;
			if constexpr (!limitable<Member>)
				limitOnNonNumber();
			if (!unitValid(item.unit))
				unitNotValid();
			if (sink)
				sink->text(item.unit);
		}
		return found;
	}

	template<class Sink>
	static consteval bool defaultValue(Sink* sink) noexcept
	{
		constexpr const auto& written = reflection::TypeReflection<T>::limits.items;
		bool found = false;
		for (const auto& item : written)
			if (item.kind == ItemKind::Defaults && (item.member.empty() || item.member == name))
				found = true;
		if (!found)
			return false;
		constexpr T initialised = initialValue<T>();
		const auto& value = reflection::get<I>(initialised);
		if constexpr (limitable<Member>) {
			for (const auto& item : written) {
				if (item.kind == ItemKind::Range && item.member == name) {
					using S = typename Element<Member>::type;
					requireInside(value, convert<S>(item.low), convert<S>(item.high));
				}
			}
		}
		if (sink)
			encodeValue(value, *sink);
		return true;
	}
};

// Every range, unit, step, decimals and defaults() name must be a member of T.
template<class T, std::size_t... I>
consteval void requireMemberNames(std::index_sequence<I...>) noexcept
{
	constexpr std::array<std::string_view, sizeof...(I)> names{
	    Type<T>::template Member<I>::name...};
	for (const auto& item : reflection::TypeReflection<T>::limits.items) {
		if (item.kind == ItemKind::Defaults && item.member.empty())
			continue;
		bool known = false;
		for (const auto name : names)
			known = known || name == item.member;
		if (!known)
			limitNamesNoMember();
	}
}

template<class T, std::size_t Tag, class Sink, std::size_t... I>
consteval void structArea(Sink& sink, std::index_sequence<I...>) noexcept
{
	constexpr std::size_t bitmapBytes = (sizeof...(I) + 7) / 8;
	std::array<std::uint8_t, bitmapBytes == 0 ? 1 : bitmapBytes> bitmap{};
	const auto present = [&](auto index, bool has) {
		if (has)
			bitmap[index / 8] = static_cast<std::uint8_t>(bitmap[index / 8] | (1u << (index % 8)));
	};
	Sink* none = nullptr;
	if constexpr (Tag == rangeTag)
		(present(I, MemberItems<T, I>::range(none)), ...);
	else if constexpr (Tag == unitTag)
		(present(I, MemberItems<T, I>::unit(none)), ...);
	else if constexpr (Tag == stepTag)
		(present(I, MemberItems<T, I>::step(none)), ...);
	else if constexpr (Tag == decimalsTag)
		(present(I, MemberItems<T, I>::decimals(none)), ...);
	else
		(present(I, MemberItems<T, I>::defaultValue(none)), ...);
	bool any = false;
	for (std::size_t i = 0; i < bitmapBytes; ++i)
		any = any || bitmap[i] != 0;
	if (!any)
		return;
	Sink items{};
	if constexpr (Tag == rangeTag)
		(MemberItems<T, I>::range(&items), ...);
	else if constexpr (Tag == unitTag)
		(MemberItems<T, I>::unit(&items), ...);
	else if constexpr (Tag == stepTag)
		(MemberItems<T, I>::step(&items), ...);
	else if constexpr (Tag == decimalsTag)
		(MemberItems<T, I>::decimals(&items), ...);
	else
		(MemberItems<T, I>::defaultValue(&items), ...);
	sink.byte(static_cast<std::uint8_t>(Tag));
	sink.integer(bitmapBytes + items.size, 4);
	for (std::size_t i = 0; i < bitmapBytes; ++i)
		sink.byte(bitmap[i]);
	for (std::size_t i = 0; i < items.size; ++i)
		sink.byte(static_cast<std::uint8_t>(items.data[i]));
}

template<class T>
consteval auto encodeStructAttributes() noexcept
{
	constexpr auto members = std::make_index_sequence<memberCountOf<T>>{};
	constexpr std::size_t bound = maxStructAttributeBytes<T>(members);
	requireMemberNames<T>(members);
	Bytes<bound> sink{};
	structArea<T, rangeTag, Bytes<bound>>(sink, members);
	structArea<T, unitTag, Bytes<bound>>(sink, members);
	structArea<T, defaultTag, Bytes<bound>>(sink, members);
	structArea<T, stepTag, Bytes<bound>>(sink, members);
	structArea<T, decimalsTag, Bytes<bound>>(sink, members);
	return sink;
}

template<class T>
struct StructAttributes {
	static constexpr auto encoded = encodeStructAttributes<T>();
	static constexpr auto bytes = [] {
		std::array<std::byte, encoded.size> result{};
		for (std::size_t i = 0; i < encoded.size; ++i)
			result[i] = encoded.data[i];
		return result;
	}();
};

// [[noreturn]] marker: defaultValue() on a struct Field.
[[noreturn]] inline void
structDefaultIsTypes() noexcept // a struct Field's defaults are its type's: TypeReflection<T>::limits with telemetry::defaults()
{
	std::abort();
}

// What a Field's type says of decimals(). The compiler's words show these names where a
// Field with them and one without are put into one array, which takes one type.
struct WithDecimals {};

struct WithoutDecimals {};

// The limits of one Field, written as options: field(...).range(0, 10)
// .unit("V").defaultValue(1.5f).step(0.5f). It is the attribute area of the Field's
// endpoint record (no bitmap: each value is the item) and nothing beside it, since a
// Model keeps it in flash: what one option is checked against is read from the
// bytes of the others. There is room for every option, whichever are written: the
// type of a Field does not say which it has, so Fields with other options can
// stand in one array or be returned from one function. Only decimals() is said in the
// type: room for it in every Field would cost each that does not use it.
template<class Value, class Shown = WithoutDecimals>
struct FieldLimits {
	using ElementType = typename Element<Value>::type;
	static constexpr bool numbers = limitable<Value>;
	static constexpr std::size_t bound =
	    attributeHeaderBytes + std::size_t{wireSize<Value>} + // the default
	    (numbers ? 3 * (attributeHeaderBytes + sizeof(ElementType)) + 4 + maxUnitBytes : 0) +
	    (std::is_same_v<Shown, WithDecimals> ? attributeHeaderBytes + 1 : 0);

	Bytes<bound> encoded{};

	// The same limits with these decimals, which a Field has in a type with room for them.
	[[nodiscard]] constexpr auto withDecimals(std::uint8_t value) const noexcept
	{
		FieldLimits<Value, WithDecimals> result{};
		std::copy(encoded.data.begin(), encoded.data.begin() + encoded.size,
		          result.encoded.data.begin());
		result.encoded.size = static_cast<decltype(result.encoded.size)>(encoded.size);
		result.put(decimalsTag, 1, [&](auto& sink) {
			sink.byte(value);
		});
		return result;
	}

	constexpr void range(ElementType low, ElementType high) noexcept
	{
		requireRangeOrder(low, high);
		if (const auto value = find(defaultTag); value != absent)
			for (std::size_t i = 0; i < Element<Value>::count; ++i)
				requireInside(numberAt(value + i * sizeof(ElementType)), low, high);
		put(rangeTag, 2 * sizeof(ElementType), [&](auto& sink) {
			sink.integer(scalarBits(low), sizeof(ElementType));
			sink.integer(scalarBits(high), sizeof(ElementType));
		});
	}

	constexpr void unit(std::string_view text) noexcept
	{
		put(unitTag, 4 + text.size(), [&](auto& sink) {
			sink.text(text);
		});
	}

	constexpr void defaultValue(const Value& value) noexcept
	{
		if constexpr (numbers)
			if (const auto range = find(rangeTag); range != absent)
				requireInside(value, numberAt(range), numberAt(range + sizeof(ElementType)));
		put(defaultTag, wireSize<Value>, [&](auto& sink) {
			encodeValue(value, sink);
		});
	}

	constexpr void step(ElementType value) noexcept
	{
		requirePositive(value);
		put(stepTag, sizeof(ElementType), [&](auto& sink) {
			sink.integer(scalarBits(value), sizeof(ElementType));
		});
	}

	[[nodiscard]] constexpr std::span<const std::byte> area() const noexcept
	{
		return {encoded.data.data(), encoded.size};
	}

private:
	template<class, class>
	friend struct FieldLimits;

	static constexpr std::size_t absent = ~std::size_t{0};

	[[nodiscard]] constexpr std::uint8_t tagAt(std::size_t at) const noexcept
	{
		return std::to_integer<std::uint8_t>(encoded.data[at]);
	}

	[[nodiscard]] constexpr std::size_t itemBytes(std::size_t at) const noexcept
	{
		return attributeHeaderBytes + static_cast<std::size_t>(encoded.integerAt(at + 1, 4));
	}

	// Where an item's value begins, or absent.
	[[nodiscard]] constexpr std::size_t find(std::uint8_t tag) const noexcept
	{
		for (std::size_t at = 0; at < encoded.size; at += itemBytes(at))
			if (tagAt(at) == tag)
				return at + attributeHeaderBytes;
		return absent;
	}

	[[nodiscard]] constexpr ElementType numberAt(std::size_t at) const noexcept
	{
		return scalarOf<ElementType>(encoded.integerAt(at, sizeof(ElementType)));
	}

	// The items stand in the order of their tags, and one written again takes the place
	// of the one before. What stands behind is moved, not made anew: a default may be
	// large, and compilers count the steps they take.
	template<class Write>
	constexpr void put(std::uint8_t tag, std::size_t valueBytes, const Write& write) noexcept
	{
		std::size_t at = 0;
		while (at < encoded.size && tagAt(at) < tag)
			at += itemBytes(at);
		const auto old = at < encoded.size && tagAt(at) == tag ? itemBytes(at) : 0;
		const auto size = encoded.size - old + attributeHeaderBytes + valueBytes;
		encoded.move(at + old, at + attributeHeaderBytes + valueBytes);
		encoded.size = static_cast<decltype(encoded.size)>(at);
		encoded.byte(tag);
		encoded.integer(valueBytes, 4);
		write(encoded);
		encoded.size = static_cast<decltype(encoded.size)>(size);
	}
};

template<class T>
inline constexpr bool isFieldLimits = false;

template<class Value, class Shown>
inline constexpr bool isFieldLimits<FieldLimits<Value, Shown>> = true;

// How many digits behind the point, or a build error.
constexpr std::uint8_t decimalsOf(int count) noexcept
{
	if (count < 0 || count > maxDecimals)
		decimalsNotValid();
	return static_cast<std::uint8_t>(count);
}

} // namespace limits_detail

// A member's range, both bounds included: range("rateHz", 100, 10000). The
// member is a number or a std::array of numbers; each bound must be exactly a
// value of its type.
consteval limits_detail::Item range(std::string_view member, limits_detail::Bound low,
                                    limits_detail::Bound high) noexcept
{
	return {limits_detail::ItemKind::Range, member, low, high, {}};
}

// A member's unit, shown beside its value: unit("rateHz", "Hz"); 1 to 32
// bytes of UTF-8.
consteval limits_detail::Item unit(std::string_view member, std::string_view text) noexcept
{
	return {limits_detail::ItemKind::Unit, member, limits_detail::Bound{0}, limits_detail::Bound{0},
	        text};
}

// A member's step, the increment a client's editor moves it by: step("rateHz",
// 100). Positive and exactly a value of the member's type; advisory - a value
// between steps inside the range is still accepted.
consteval limits_detail::Item step(std::string_view member, limits_detail::Bound value) noexcept
{
	return {limits_detail::ItemKind::Step, member, value, limits_detail::Bound{0}, {}};
}

// How many digits behind the point are shown of a member: decimals("voltage", 1),
// 0 to 9, on a float, a double or a std::array of them. A word to whoever shows
// the value; what is read, sent, judged and recorded is always the whole number.
// May still change.
consteval limits_detail::Item decimals(std::string_view member, int count) noexcept
{
	return {limits_detail::ItemKind::Decimals,
	        member,
	        limits_detail::Bound{int{limits_detail::decimalsOf(count)}},
	        limits_detail::Bound{0},
	        {}};
}

// Every member's value in T{} is its default: the initialisers are the defaults.
consteval limits_detail::Item defaults() noexcept
{
	return {limits_detail::ItemKind::Defaults,
	        {},
	        limits_detail::Bound{0},
	        limits_detail::Bound{0},
	        {}};
}

// Only the members named take their value in T{} as their default.
template<class... Names>
    requires(sizeof...(Names) > 0 && (std::is_convertible_v<Names, std::string_view> && ...))
consteval auto defaults(Names... names) noexcept
{
	limits_detail::Items<sizeof...(Names)> result{};
	std::size_t at = 0;
	((result.items[at++] = limits_detail::Item{limits_detail::ItemKind::Defaults,
	                                           std::string_view{names},
	                                           limits_detail::Bound{0},
	                                           limits_detail::Bound{0},
	                                           {}}),
	 ...);
	return result;
}

// A struct's limits, for TypeReflection<T>::limits.
template<class... Written>
consteval auto memberLimits(Written... written) noexcept
{
	constexpr std::size_t count = (std::size_t{0} + ... + limits_detail::itemCount<Written>);
	limits_detail::Items<count> result{};
	std::size_t at = 0;
	(limits_detail::append(result.items, at, written), ...);
	return result;
}

} // namespace telemetry

#endif
