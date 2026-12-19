/*
 * @file NativeCallResult.hpp
 * @brief Native routing status and a directly constructed endpoint result.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

#ifndef TELEMETRY_RESULT_NATIVE_CALL_RESULT_HPP
#define TELEMETRY_RESULT_NATIVE_CALL_RESULT_HPP
#pragma once

#include <cstdlib>
#include <cstdint>
#include <functional>
#include <type_traits>
#include <utility>

#include "EngagedResult.hpp"

namespace telemetry {

// This status describes native selection, not application success. An Ok
// selection may contain Busy, Unavailable or any other endpoint outcome.
enum class NativeCallStatus : std::uint8_t {
	Ok,
	NotFound,
	SignatureMismatch
};

// Owns the exact endpoint Result only after successful native selection.
// successFrom constructs that Result in final union storage, without an
// intermediate optional, default object or extra move of a large response.
// Borrowed result wrappers retain their original application lifetimes.
// valueOrNull() borrows the owned Result object, including when that Result
// is itself a borrowed view; the pointer accessor requires an lvalue owner.
// Public methods:
// - successFrom(): Construct selected result.
// - failure(): Report selection failure.
// - NativeCallResult(): Preserve result state (EngagedResult).
// - operator=(): Replace result state (EngagedResult).
// - ~NativeCallResult(): Destroy active result (EngagedResult).
// - status(): Read selection status.
// - hasValue(): Check endpoint delivery.
// - value(): Access endpoint result.
// - valueOrNull(): Borrow lvalue pointer.
template<class T>
class NativeCallResult
    : public result_detail::EngagedResult<T, NativeCallStatus, NativeCallStatus::Ok, true> {
	using Base = result_detail::EngagedResult<T, NativeCallStatus, NativeCallStatus::Ok, true>;
	using SuccessTag = result_detail::SuccessTag;

	static_assert(std::is_same_v<T, std::remove_cvref_t<T>> && !std::is_void_v<T>,
	              "NativeCallResult requires a non-cv object result");
	static_assert(std::is_nothrow_destructible_v<T>,
	              "NativeCallResult result destructor must be noexcept");

public:
	using value_type = T;

	template<class Factory>
	[[nodiscard]] static NativeCallResult
	successFrom(Factory&& factory) noexcept(std::is_nothrow_invocable_v<Factory&&>)
	{
		static_assert(std::is_same_v<std::invoke_result_t<Factory&&>, T>,
		              "NativeCallResult factory must return the exact result type");
		return NativeCallResult{SuccessTag{}, std::forward<Factory>(factory)};
	}

	[[nodiscard]] static NativeCallResult failure(NativeCallStatus status) noexcept
	{
		if (status != NativeCallStatus::NotFound && status != NativeCallStatus::SignatureMismatch)
			std::abort();
		return NativeCallResult{status};
	}

	[[nodiscard]] T& value() & noexcept
	{
		requireValue();
		return Base::value();
	}

	[[nodiscard]] const T& value() const& noexcept
	{
		requireValue();
		return Base::value();
	}

	[[nodiscard]] T&& value() && noexcept
	{
		requireValue();
		return std::move(Base::value());
	}

	[[nodiscard]] const T&& value() const&& noexcept
	{
		requireValue();
		return std::move(Base::value());
	}

private:
	void requireValue() const noexcept
	{
		if (!this->hasValue())
			std::abort();
	}

	explicit NativeCallResult(NativeCallStatus status) noexcept : Base(status)
	{}

	template<class Factory>
	NativeCallResult(SuccessTag tag,
	                 Factory&& factory) noexcept(std::is_nothrow_invocable_v<Factory&&>)
	    : Base(tag, std::forward<Factory>(factory))
	{}
};

} // namespace telemetry

#endif
