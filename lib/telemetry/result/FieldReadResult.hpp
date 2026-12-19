/*
 * @file FieldReadResult.hpp
 * @brief Native Field read status and an explicitly owned value on success.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

/*
 * Reports lookup, type, availability and conversion failures separately.
 *
 * An inactive union avoids constructing T for a failed read. successFrom
 * constructs the requested owning value directly in final storage, including
 * large native structures. These statuses describe native convenience access;
 * they are independent of endpoint and encoded dispatch status codes.
 */

#ifndef TELEMETRY_RESULT_FIELD_READ_RESULT_HPP
#define TELEMETRY_RESULT_FIELD_READ_RESULT_HPP
#pragma once

#include <cstdint>
#include <cstdlib>
#include <functional>
#include <type_traits>
#include <utility>

#include "EngagedResult.hpp"

namespace telemetry {

enum class FieldReadStatus : std::uint8_t {
	Ok,
	NotFound,
	TypeMismatch,
	Unavailable,
	ConversionFailed
};

// Engaged exactly when status() is Ok. Failed reads never construct T;
// successful reads explicitly own T and do not extend any lifetime T borrows.
// Dereferencing requires hasValue(); lvalue valueOrNull() is safe on either state.
// Pointer access borrows this result's storage and requires an lvalue owner.
// Rvalue value()/operator*() retain explicit payload extraction without copying.
// Public methods:
// - successFrom(): Construct requested owning value.
// - failure(): Store native read failure.
// - FieldReadResult(): Preserve result state (EngagedResult).
// - operator=(): Replace result state (EngagedResult).
// - ~FieldReadResult(): Destroy active value (EngagedResult).
// - status(): Read native status.
// - hasValue(): Check owned value lifetime.
// - operator bool(): Check owned value lifetime.
// - value(): Access active value.
// - valueOrNull(): Borrow lvalue pointer.
// - operator*(): Access active value.
// - operator->(): Borrow lvalue pointer.
template<class T>
class FieldReadResult
    : public result_detail::EngagedResult<T, FieldReadStatus, FieldReadStatus::Ok, false> {
	using Base = result_detail::EngagedResult<T, FieldReadStatus, FieldReadStatus::Ok, false>;
	using SuccessTag = result_detail::SuccessTag;

	static_assert(std::is_object_v<T> && std::is_same_v<T, std::remove_cvref_t<T>>,
	              "FieldReadResult requires an unqualified object type");
	static_assert(std::is_nothrow_destructible_v<T>,
	              "FieldReadResult value destructor must be noexcept");

public:
	using value_type = T;

	template<class Factory>
	[[nodiscard]] static FieldReadResult successFrom(Factory&& factory)
	{
		static_assert(std::is_same_v<std::invoke_result_t<Factory&&>, T>,
		              "FieldReadResult factory must return the exact value type");
		return FieldReadResult{SuccessTag{}, std::forward<Factory>(factory)};
	}

	[[nodiscard]] static FieldReadResult failure(FieldReadStatus status) noexcept
	{
		if (status == FieldReadStatus::Ok ||
		    static_cast<std::uint8_t>(status) >
		        static_cast<std::uint8_t>(FieldReadStatus::ConversionFailed))
			std::abort();
		return FieldReadResult{status};
	}

	[[nodiscard]] explicit operator bool() const noexcept
	{
		return this->hasValue();
	}

	[[nodiscard]] T& operator*() & noexcept
	{
		return this->value();
	}

	[[nodiscard]] const T& operator*() const& noexcept
	{
		return this->value();
	}

	[[nodiscard]] T&& operator*() && noexcept
	{
		return std::move(*this).value();
	}

	[[nodiscard]] T* operator->() & noexcept
	{
		return this->valueOrNull();
	}

	[[nodiscard]] const T* operator->() const& noexcept
	{
		return this->valueOrNull();
	}

	// C++ cannot distinguish temporary->member from extracting its pointer
	// with temporary.operator->(). Use a named result or value().member.
	T* operator->() && noexcept = delete;
	const T* operator->() const&& noexcept = delete;

private:
private:
	explicit FieldReadResult(FieldReadStatus status) noexcept : Base(status)
	{}

	template<class Factory>
	FieldReadResult(SuccessTag tag, Factory&& factory) : Base(tag, std::forward<Factory>(factory))
	{}
};

} // namespace telemetry

#endif
