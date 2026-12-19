/*
 * @file EngagedResult.hpp
 * @brief Status plus a value that exists only while the status is Ok.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

/*
 * The storage that FieldReadResult, NativeCallResult and ServiceResult share.
 * An inactive union avoids constructing T for a failure; the success tag
 * constructs T directly in its final storage, so a large value is never staged
 * on the stack. Each public result keeps its own status enum, factories and
 * diagnostics and derives from this class.
 */

#ifndef TELEMETRY_RESULT_ENGAGED_RESULT_HPP
#define TELEMETRY_RESULT_ENGAGED_RESULT_HPP
#pragma once

#include <functional>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace telemetry::result_detail {

// Selects direct value construction in final storage.
struct SuccessTag {};

// Engaged exactly when status() equals Ok. KeepTrivial lets a trivial T keep
// trivial copy, move and destruction (NativeCallResult); without it the
// special members always run the engaged-state logic.
// Public methods:
// - EngagedResult(): Preserve result state.
// - operator=(): Replace result state.
// - ~EngagedResult(): Destroy active value.
// - status(): Read the status.
// - hasValue(): Check the value's lifetime.
// - value(): Access active value without a check.
// - valueOrNull(): Borrow lvalue pointer.
template<class T, class Status, Status Ok, bool KeepTrivial>
class EngagedResult {
	static constexpr bool trivialCopy = KeepTrivial && std::is_trivially_copy_constructible_v<T>;
	static constexpr bool trivialMove = KeepTrivial && std::is_trivially_move_constructible_v<T>;
	static constexpr bool trivialCopyAssign = trivialCopy && std::is_trivially_copy_assignable_v<T>;
	static constexpr bool trivialMoveAssign = trivialMove && std::is_trivially_move_assignable_v<T>;
	static constexpr bool trivialDestroy = KeepTrivial && std::is_trivially_destructible_v<T>;

	union Storage {
		char empty;
		T value;

		constexpr Storage() noexcept : empty{}
		{}

		template<class Factory>
		explicit Storage(SuccessTag,
		                 Factory&& factory) noexcept(std::is_nothrow_invocable_v<Factory&&>)
		    : value(std::invoke(std::forward<Factory>(factory)))
		{}

		~Storage()
		    requires trivialDestroy
		= default;

		~Storage()
		    requires(!trivialDestroy)
		{}
	};

public:
	EngagedResult(const EngagedResult&)
	    requires trivialCopy
	= default;

	EngagedResult(const EngagedResult& other) noexcept(std::is_nothrow_copy_constructible_v<T>)
	    requires(std::is_copy_constructible_v<T> && !trivialCopy)
	    : status_(other.status_)
	{
		if (hasValue())
			::new (static_cast<void*>(std::addressof(storage_.value))) T(other.storage_.value);
	}

	EngagedResult(EngagedResult&&)
	    requires trivialMove
	= default;

	EngagedResult(EngagedResult&& other) noexcept(std::is_nothrow_move_constructible_v<T>)
	    requires(std::is_move_constructible_v<T> && !trivialMove)
	    : status_(other.status_)
	{
		if (hasValue())
			::new (static_cast<void*>(std::addressof(storage_.value)))
			    T(std::move(other.storage_.value));
	}

	EngagedResult& operator=(const EngagedResult&)
	    requires(trivialCopyAssign && trivialCopy)
	= default;

	EngagedResult&
	operator=(const EngagedResult& other) noexcept(std::is_nothrow_copy_constructible_v<T> &&
	                                               std::is_nothrow_copy_assignable_v<T>)
	    requires(std::is_copy_constructible_v<T> && std::is_copy_assignable_v<T> &&
	             !(trivialCopyAssign && trivialCopy))
	{
		if (this != std::addressof(other)) {
			assign(other);
			status_ = other.status_;
		}
		return *this;
	}

	EngagedResult& operator=(EngagedResult&&)
	    requires(trivialMoveAssign && trivialMove)
	= default;

	EngagedResult&
	operator=(EngagedResult&& other) noexcept(std::is_nothrow_move_constructible_v<T> &&
	                                          std::is_nothrow_move_assignable_v<T>)
	    requires(std::is_move_constructible_v<T> && std::is_move_assignable_v<T> &&
	             !(trivialMoveAssign && trivialMove))
	{
		if (this != std::addressof(other)) {
			assign(std::move(other));
			status_ = other.status_;
		}
		return *this;
	}

	~EngagedResult()
	    requires trivialDestroy
	= default;

	~EngagedResult()
	    requires(!trivialDestroy)
	{
		if (hasValue())
			std::destroy_at(std::addressof(storage_.value));
	}

	[[nodiscard]] Status status() const noexcept
	{
		return status_;
	}

	[[nodiscard]] bool hasValue() const noexcept
	{
		return status_ == Ok;
	}

	// Precondition: hasValue() is true. The pointer form is safe on failures.
	[[nodiscard]] T& value() & noexcept
	{
		return storage_.value;
	}

	[[nodiscard]] const T& value() const& noexcept
	{
		return storage_.value;
	}

	[[nodiscard]] T&& value() && noexcept
	{
		return std::move(storage_.value);
	}

	[[nodiscard]] T* valueOrNull() & noexcept
	{
		return hasValue() ? std::addressof(storage_.value) : nullptr;
	}

	[[nodiscard]] const T* valueOrNull() const& noexcept
	{
		return hasValue() ? std::addressof(storage_.value) : nullptr;
	}

	// Keep value() && for move-out. Borrowing an owned pointer needs a named
	// result, even when the caller intends to use it only in this expression.
	T* valueOrNull() && noexcept = delete;
	const T* valueOrNull() const&& noexcept = delete;

protected:
	explicit EngagedResult(Status status) noexcept : status_(status)
	{}

	template<class Factory>
	EngagedResult(SuccessTag tag,
	              Factory&& factory) noexcept(std::is_nothrow_invocable_v<Factory&&>)
	    : status_(Ok), storage_(tag, std::forward<Factory>(factory))
	{}

private:
	template<class Other>
	void assign(Other&& other)
	{
		if (hasValue() && other.hasValue())
			storage_.value = std::forward<Other>(other).storage_.value;
		else if (hasValue())
			std::destroy_at(std::addressof(storage_.value));
		else if (other.hasValue())
			::new (static_cast<void*>(std::addressof(storage_.value)))
			    T(std::forward<Other>(other).storage_.value);
	}

	Status status_;
	Storage storage_;
};

} // namespace telemetry::result_detail

#endif
