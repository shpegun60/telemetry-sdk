/*
 * @file VariableBinding.hpp
 * @brief A Field bound straight to a variable: read by const reference, written by assignment.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

/*
 * The bindings behind field(name, variable): the Field reads the variable
 * itself through a const reference and, when the variable can be written,
 * assigns a written value to it. Constness decides as C++ reads it - a const
 * variable, or one passed as std::cref, makes a read-only Field. An optional
 * check runs before the assignment and may refuse it; an optional
 * notification runs after it. guarded(variable, guard) takes a copy under the
 * application's guard (guard.lock() and guard.unlock()) for every read, and
 * assigns under it, for a value an interrupt or a DMA changes. Every binding
 * borrows the variable and the guard: both must outlive the Field, and a
 * variable is never volatile.
 */

#ifndef TELEMETRY_DETAIL_VARIABLE_BINDING_HPP
#define TELEMETRY_DETAIL_VARIABLE_BINDING_HPP
#pragma once

#include "Binding.hpp"
#include "../type/Traits.hpp"
#include <telemetry/result/EndpointStatus.hpp>
#include <functional>
#include <memory>
#include <type_traits>

namespace telemetry {
namespace detail {

// A type a Field can hold as a variable: a scalar, enum, std::array or
// aggregate struct. A callable object, a slot or a pointer stays a binding of
// its own kind; whether a struct is a supported aggregate the type's own
// checks say, with their own messages.
template<class T>
consteval bool variableValueType() noexcept
{
	using V = std::remove_cv_t<T>;
	// Functions, pointers and callables first: classify() measures a type.
	if constexpr (std::is_function_v<V> || std::is_pointer_v<V> || std::is_member_pointer_v<V> ||
	              std::is_reference_v<V> || std::is_array_v<V> || std::is_void_v<V>)
		return false;
	else if constexpr (callable<V&> || isOwnerSlot<V> || isCallableSlot<V>)
		return false;
	else
		return classify<V>() != TypeClass::Unsupported;
}

template<class T>
inline constexpr bool variableValue = variableValueType<T>();

// The application's guard for a guarded variable: lock() before the copy or
// the assignment, unlock() after it. A critical section, a mutex or a spin
// lock - the Field never decides which.
template<class Guard>
concept VariableGuard = requires(Guard& guard) {
	guard.lock();
	guard.unlock();
};

template<class Guard>
concept NoexceptGuard = requires(Guard& guard) {
	{ guard.lock() } noexcept;
	{ guard.unlock() } noexcept;
};

// No guard: the variable is read and written as it is.
struct NoGuard {};

// The variable a Field is bound to and its guard. T is const for a
// read-only Field; Guard is NoGuard when there is none.
template<class T, class Guard = NoGuard>
struct VariableStorage {
	static_assert(!std::is_volatile_v<T>, "A Field cannot bind a volatile variable");
	T* variable;
	[[no_unique_address]] std::conditional_t<std::is_same_v<Guard, NoGuard>, NoGuard, Guard*> guard;
};

// What guarded() returns: accepted by field() as a storage of its own.
template<class T, class Guard>
struct GuardedVariable {
	T* variable;
	Guard* guard;
};

template<class T>
struct IsGuardedVariable : std::false_type {};

template<class T, class Guard>
struct IsGuardedVariable<GuardedVariable<T, Guard>> : std::true_type {};

template<class T>
struct WrappedVariable {
	static constexpr bool value = false;
};

template<class T>
struct WrappedVariable<std::reference_wrapper<T>> {
	static constexpr bool value = variableValue<T> && !std::is_volatile_v<T>;
};

// An argument field() binds as a variable: a non-volatile lvalue of a
// variable type, std::ref or std::cref of one, or guarded(...).
template<class Argument>
concept VariableArgument =
    (std::is_lvalue_reference_v<Argument> && variableValue<std::remove_reference_t<Argument>> &&
     !std::is_volatile_v<std::remove_reference_t<Argument>>) ||
    WrappedVariable<std::remove_cvref_t<Argument>>::value ||
    IsGuardedVariable<std::remove_cvref_t<Argument>>::value;

// A value field() refuses to bind, so the reason can be said: a temporary,
// which would not outlive the Field, or a volatile variable, which cannot be
// read through a const reference nor copied as a whole.
template<class Argument>
concept RefusedVariable =
    !VariableArgument<Argument> && variableValue<std::remove_cvref_t<Argument>> &&
    (!std::is_lvalue_reference_v<Argument> ||
     std::is_volatile_v<std::remove_reference_t<Argument>>);

template<class Argument>
    requires VariableArgument<Argument>
[[nodiscard]] constexpr auto variableStorage(Argument&& argument) noexcept
{
	using Bare = std::remove_cvref_t<Argument>;
	if constexpr (IsGuardedVariable<Bare>::value) {
		using T = std::remove_pointer_t<decltype(argument.variable)>;
		using Guard = std::remove_pointer_t<decltype(argument.guard)>;
		return VariableStorage<T, Guard>{argument.variable, argument.guard};
	} else if constexpr (WrappedVariable<Bare>::value) {
		using T = std::remove_reference_t<decltype(argument.get())>;
		return VariableStorage<T>{std::addressof(argument.get()), {}};
	} else {
		return VariableStorage<std::remove_reference_t<Argument>>{std::addressof(argument), {}};
	}
}

// Unlocks when the copy or the assignment is complete, also after a value is
// returned: the return value is made before the guard is let go.
template<class Guard>
struct VariableLock {
	Guard* guard;

	explicit VariableLock(Guard* selected) noexcept : guard(selected)
	{
		guard->lock();
	}

	~VariableLock()
	{
		guard->unlock();
	}

	VariableLock(const VariableLock&) = delete;
	VariableLock& operator=(const VariableLock&) = delete;
};

// The getter of a variable Field. Without a guard it borrows: read() gives a
// BorrowedValue of the variable itself, no copy and no snapshot - a value
// changed while it is encoded is sent part old, part new. With a guard it
// copies under the guard: read() gives an owning value, one coherent snapshot.
// Public methods:
// - snapshot(): Select the variable.
// - available(): Always true; the variable is bound for the Field's life.
// - invoke(): Borrow or copy the value.
template<class T, class Guard = NoGuard>
struct VariableGetter {
	using Value = std::remove_const_t<T>;
	static constexpr bool guarded = !std::is_same_v<Guard, NoGuard>;
	using Signature = std::conditional_t<guarded, Value() noexcept, const Value&() noexcept>;
	VariableStorage<T, Guard> storage;

	[[nodiscard]] constexpr auto snapshot() const noexcept
	{
		if constexpr (guarded)
			return this;
		else
			return static_cast<const Value*>(storage.variable);
	}

	template<class Target>
	[[nodiscard]] static constexpr bool available(Target) noexcept
	{
		return true;
	}

	[[nodiscard]] static constexpr const Value& invoke(const Value* selected) noexcept
	    requires(!guarded)
	{
		return *selected;
	}

	[[nodiscard]] static Value invoke(const VariableGetter* selected) noexcept
	    requires guarded
	{
		const VariableLock<Guard> lock{selected->storage.guard};
		return *selected->storage.variable;
	}
};

// Empty markers for an absent check and an absent notification: two types,
// so that both fit in no storage at all in the same binding.
struct NoCheck {};

struct NoNotification {};

// The setter of a writable variable Field: the check, when there is one,
// sees the value first and anything but Applied leaves the variable as it
// was; then the value is assigned (under the guard, when there is one); then
// the notification, when there is one, sees the value now held. The hooks
// run outside the guard.
// Public methods:
// - snapshot(): Select the variable, or this binding when it has hooks or a guard.
// - available(): Always true; the variable is bound for the Field's life.
// - invoke(): Check, assign and notify.
template<class T, class Guard = NoGuard, class Check = NoCheck, class Applied = NoNotification>
struct VariableSetter {
	static_assert(!std::is_const_v<T>, "A read-only variable has no setter");
	using Signature = telemetry::WriteResult(const T&) noexcept;
	static constexpr bool checked = !std::is_same_v<Check, NoCheck>;
	static constexpr bool notifies = !std::is_same_v<Applied, NoNotification>;
	static constexpr bool plain = !checked && !notifies && std::is_same_v<Guard, NoGuard>;
	VariableStorage<T, Guard> storage;
	[[no_unique_address]] Check check;
	[[no_unique_address]] Applied applied;

	[[nodiscard]] constexpr auto snapshot() const noexcept
	{
		if constexpr (plain)
			return storage.variable;
		else
			return this;
	}

	template<class Target>
	[[nodiscard]] static constexpr bool available(Target) noexcept
	{
		return true;
	}

	static telemetry::WriteResult invoke(T* selected, const T& value) noexcept
	    requires plain
	{
		*selected = value;
		return telemetry::WriteResult::Applied;
	}

	static telemetry::WriteResult invoke(const VariableSetter* selected, const T& value) noexcept
	    requires(!plain)
	{
		return selected->assign(value);
	}

private:
	telemetry::WriteResult assign(const T& value) const noexcept
	{
		if constexpr (checked) {
			auto target = check.snapshot();
			if (!Check::available(target))
				return telemetry::WriteResult::Unavailable;
			const telemetry::WriteResult verdict = Check::invoke(target, value);
			if (verdict != telemetry::WriteResult::Applied)
				return verdict;
		}
		if constexpr (std::is_same_v<Guard, NoGuard>) {
			*storage.variable = value;
		} else {
			const VariableLock<Guard> lock{storage.guard};
			*storage.variable = value;
		}
		if constexpr (notifies) {
			auto target = applied.snapshot();
			if (Applied::available(target))
				Applied::invoke(target, value);
		}
		return telemetry::WriteResult::Applied;
	}
};

// A runtime entry keeps the variable's address when that is all a binding
// needs; with a guard or hooks it keeps the binding's own.
// Public methods:
// - context(): Borrow minimal context.
// - snapshot(): Select typed target.
template<class T>
struct ErasedBinding<VariableGetter<T, NoGuard>> {
	[[nodiscard]] static constexpr const void*
	context(const VariableGetter<T, NoGuard>& binding) noexcept
	{
		return eraseBindingObject(binding.storage.variable);
	}

	[[nodiscard]] static auto snapshot(const void* context) noexcept
	{
		return static_cast<const std::remove_const_t<T>*>(context);
	}
};

// Minimal erased context and typed target selection for a binding.
// Public methods:
// - context(): Borrow minimal context.
// - snapshot(): Select typed target.
template<class T>
struct ErasedBinding<VariableSetter<T, NoGuard, NoCheck, NoNotification>> {
	[[nodiscard]] static constexpr const void*
	context(const VariableSetter<T, NoGuard, NoCheck, NoNotification>& binding) noexcept
	{
		return eraseBindingObject(binding.storage.variable);
	}

	[[nodiscard]] static auto snapshot(const void* context) noexcept
	{
		return restoreBindingObject<T>(context);
	}
};

// A check takes the exact value by value or const reference and returns
// telemetry::WriteResult: one that returned nothing could refuse nothing.
template<class Binding, class Value>
consteval bool checkHook()
{
	if constexpr (!std::is_same_v<Binding, NoCheck>) {
		using Shape = reflection::EndpointTraits<reflection::EndpointKind::Field,
		                                         typename Binding::Signature>;
		static_assert(std::is_same_v<typename Shape::Result, telemetry::WriteResult>,
		              "A variable Field's check must return telemetry::WriteResult: Applied lets "
		              "the write go on, any other value refuses it; a function that only follows "
		              "the value goes to onWrite()");
		static_assert(Shape::Callable::arity == 1 && std::is_same_v<typename Shape::Request, Value>,
		              "A variable Field's check must accept the variable's type by value or const "
		              "reference: bind a function or lambda that takes it and converts");
	}
	return true;
}

// A notification takes the value now held and returns nothing.
template<class Binding, class Value>
consteval bool appliedHook()
{
	if constexpr (!std::is_same_v<Binding, NoNotification>) {
		using Shape = reflection::EndpointTraits<reflection::EndpointKind::Command,
		                                         typename Binding::Signature>;
		static_assert(std::is_void_v<typename Shape::Result>,
		              "A variable Field's notification must return void: bind a function or lambda "
		              "that drops the answer, or refuse a value in check()");
		static_assert(
		    Shape::Callable::arity == 1 && std::is_same_v<typename Shape::Request, Value>,
		    "A variable Field's notification must accept the variable's type by value or const "
		    "reference: bind a function or lambda that takes it and converts");
	}
	return true;
}

} // namespace detail

// A variable read and written under the application's guard - a critical
// section, a mutex - for a value an interrupt or a DMA changes: every read is
// a copy taken under the guard, every write an assignment under it. Pass the
// result to field(); std::cref(variable) makes the Field read-only. Both are
// borrowed and must outlive the Field.
template<class Variable, class Guard>
    requires(std::is_lvalue_reference_v<Variable> ||
             detail::WrappedVariable<std::remove_cvref_t<Variable>>::value)
[[nodiscard]] constexpr auto guarded(Variable&& variable, Guard& guard) noexcept
{
	static_assert(
	    detail::VariableGuard<Guard>,
	    "A guard needs lock() and unlock(): put a guard with other names in a small struct "
	    "that has them");
	static_assert(!TELEMETRY_REQUIRE_NOEXCEPT || !detail::VariableGuard<Guard> ||
	                  detail::NoexceptGuard<Guard>,
	              "A guard needs lock() and unlock(), both noexcept: write noexcept after their "
	              "parameters, or set TELEMETRY_REQUIRE_NOEXCEPT to 0");
	if constexpr (detail::WrappedVariable<std::remove_cvref_t<Variable>>::value) {
		using T = std::remove_reference_t<decltype(variable.get())>;
		return detail::GuardedVariable<T, Guard>{std::addressof(variable.get()),
		                                         std::addressof(guard)};
	} else {
		using T = std::remove_reference_t<Variable>;
		static_assert(detail::variableValue<T> && !std::is_volatile_v<T>,
		              "guarded() takes a non-volatile variable a Field can hold");
		return detail::GuardedVariable<T, Guard>{std::addressof(variable), std::addressof(guard)};
	}
}

} // namespace telemetry

#endif
