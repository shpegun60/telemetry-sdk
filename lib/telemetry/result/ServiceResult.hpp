/*
 * @file ServiceResult.hpp
 * @brief Status and optional service payload with explicit object lifetime.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

/*
 * Owns a Service payload only for a successful application status.
 *
 * An inactive union avoids constructing a response on failure; status controls
 * the payload's lifetime. successFrom constructs directly in final storage for
 * large responses. Copy/move operations preserve engaged state and the void
 * specialization carries only status, with no response object.
 */

#ifndef TELEMETRY_RESULT_SERVICE_RESULT_HPP
#define TELEMETRY_RESULT_SERVICE_RESULT_HPP
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <type_traits>
#include <utility>

#include "EngagedResult.hpp"

namespace telemetry {

inline constexpr std::size_t maxConvenientServiceResponseBytes = 256;

enum class ServiceStatus : std::uint8_t {
	Ok = 0,
	InvalidArgument = 1,
	Unavailable = 2,
	Busy = 3,
	Failed = 4
};

namespace result_detail {

inline void requireFailure(ServiceStatus status) noexcept
{
	if (status == ServiceStatus::Ok ||
	    static_cast<std::uint8_t>(status) > static_cast<std::uint8_t>(ServiceStatus::Failed))
		std::abort();
}

} // namespace result_detail

// Engaged exactly when status_ is Ok; then payload_.value is the active union
// member. Failure objects never construct T. value() requires engagement,
// whereas lvalue valueOrNull() is safe for either state. Pointers borrow this
// result's storage; the pointer accessor requires an lvalue owner. This wrapper
// owns T but does not own objects that T itself merely references.
// Public methods:
// - successFrom(): Construct final response.
// - success(): Store small response.
// - failure(): Store failure status.
// - ServiceResult(): Preserve result state (EngagedResult).
// - operator=(): Replace result state (EngagedResult).
// - ~ServiceResult(): Destroy active response (EngagedResult).
// - status(): Read application status.
// - hasValue(), operator bool(): Check response lifetime.
// - value(): Access active response.
// - valueOrNull(): Borrow lvalue pointer.
template<class T>
class ServiceResult
    : public result_detail::EngagedResult<T, ServiceStatus, ServiceStatus::Ok, false> {
	using Base = result_detail::EngagedResult<T, ServiceStatus, ServiceStatus::Ok, false>;
	using SuccessTag = result_detail::SuccessTag;

	static_assert(!std::is_void_v<T> && !std::is_reference_v<T> && !std::is_const_v<T> &&
	                  !std::is_volatile_v<T>,
	              "ServiceResult payload must be a mutable object; use the void specialization");
	static_assert(std::is_nothrow_destructible_v<T>,
	              "ServiceResult payload destructor must be noexcept");

public:
	using value_type = T;

	// This factory preserves prvalue construction into the result's final
	// storage. It is the bounded-stack form for large response objects.
	template<class Factory>
	[[nodiscard]] static ServiceResult successFrom(Factory&& factory)
	{
		static_assert(std::is_same_v<std::invoke_result_t<Factory&&>, T>,
		              "ServiceResult factory must return the exact response type");
		return ServiceResult{SuccessTag{}, std::forward<Factory>(factory)};
	}

	// Convenient for small responses. Supplying an already materialized large
	// T may cost a temporary; successFrom() keeps that choice explicit.
	[[nodiscard]] static ServiceResult success(T value)
	{
		static_assert(
		    sizeof(T) <= maxConvenientServiceResponseBytes,
		    "Large service response must use successFrom(factory) to avoid a hidden stack copy");
		return successFrom([&value]() -> T {
			return std::move(value);
		});
	}

	[[nodiscard]] static ServiceResult failure(ServiceStatus status) noexcept
	{
		result_detail::requireFailure(status);
		return ServiceResult{status};
	}

	// if (result), as every other handle result reads.
	[[nodiscard]] explicit operator bool() const noexcept
	{
		return this->hasValue();
	}

private:
	explicit ServiceResult(ServiceStatus status) noexcept : Base(status)
	{}

	template<class Factory>
	ServiceResult(SuccessTag tag, Factory&& factory) : Base(tag, std::forward<Factory>(factory))
	{}
};

// Status-only Service outcome. hasValue() means success here; it never implies
// a response object or consumes response payload storage/wire bytes.
// Status-only Service result with no response object.
// Public methods:
// - success(): Report operation success.
// - failure(): Store failure status.
// - status(): Read application status.
// - hasValue(), operator bool(): Check operation success.
template<>
class ServiceResult<void> {
public:
	using value_type = void;

	[[nodiscard]] static constexpr ServiceResult success() noexcept
	{
		return ServiceResult{ServiceStatus::Ok};
	}

	[[nodiscard]] static ServiceResult failure(ServiceStatus status) noexcept
	{
		result_detail::requireFailure(status);
		return ServiceResult{status};
	}

	[[nodiscard]] constexpr ServiceStatus status() const noexcept
	{
		return status_;
	}

	[[nodiscard]] constexpr bool hasValue() const noexcept
	{
		return status_ == ServiceStatus::Ok;
	}

	[[nodiscard]] constexpr explicit operator bool() const noexcept
	{
		return this->hasValue();
	}

private:
	explicit constexpr ServiceResult(ServiceStatus status) noexcept : status_(status)
	{}

	ServiceStatus status_;
};

} // namespace telemetry

#endif
