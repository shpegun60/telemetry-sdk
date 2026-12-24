/*
 * @file Binding.hpp
 * @brief Shared native target storage, lifetime rules and single-snapshot invocation.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

/*
 * Shared target representations for native Fields, Commands and Services.
 *
 * Known functions live in template arguments; method owners, callables and
 * slots are borrowed by stable address. Snapshot, availability and invocation
 * use one selected target per call. Erased entries retain the smallest valid
 * context without converting a function pointer into an object pointer.
 */

#ifndef TELEMETRY_DETAIL_BINDING_HPP
#define TELEMETRY_DETAIL_BINDING_HPP
#pragma once

#include "../reflection/Callable.hpp"
#include <common/Owner.hpp>
#include <common/Target.hpp>
#include <common/ContextFunctionSlot.hpp>
#include <common/DelegateRefSlot.hpp>
#include <common/DelegateSlot.hpp>
#include <common/FunctionSlot.hpp>
#include <common/OwnerSlot.hpp>
#include <functional>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace telemetry::detail {

template<class T>
inline constexpr bool functionPointer =
    std::is_pointer_v<T> && std::is_function_v<std::remove_pointer_t<T>>;

template<class T>
concept DirectFunction = requires(T value) {
	requires functionPointer<std::remove_cvref_t<T>> || (std::is_class_v<std::remove_cvref_t<T>> &&
	                                                     std::is_empty_v<std::remove_cvref_t<T>>);
	+value;
	requires functionPointer<decltype(+value)>;
	requires std::is_convertible_v<T, decltype(+value)>;
};

// Recognizes an explicit borrowed std::reference_wrapper.
template<class T>
struct ReferenceWrapper : std::false_type {};

// Recognizes an explicit borrowed std::reference_wrapper.
template<class T>
struct ReferenceWrapper<std::reference_wrapper<T>> : std::true_type {};

// Exposes the actual owner type behind a direct owner or OwnerSlot.
template<class Owner, bool Slot = telemetry::detail::isOwnerSlot<Owner>>
struct OwnerObject {
	using type = Owner;
};

// Exposes the actual owner type behind a direct owner or OwnerSlot.
template<class Owner>
struct OwnerObject<Owner, true> {
	using type = typename Owner::Owner;
};

template<class Function, class Object, class Arguments>
struct MemberInvocable;

// Whether the method can be called on the borrowed owner type at all, and
// whether that call has the noexcept this build asks for.
template<class Function, class Object, class... Args>
struct MemberInvocable<Function, Object, std::tuple<Args...>> {
	static constexpr bool callable = std::is_invocable_v<Function, Object&, Args...>;
	static constexpr bool accepted = !callable || !TELEMETRY_REQUIRE_NOEXCEPT ||
	                                 std::is_nothrow_invocable_v<Function, Object&, Args...>;
};

template<class Function, class Arguments>
struct CallableInvocable;

// The same two facts of the borrowed callable lvalue.
template<class Function, class... Args>
struct CallableInvocable<Function, std::tuple<Args...>> {
	static constexpr bool callable = std::is_invocable_v<Function&, Args...>;
	static constexpr bool accepted =
	    !callable || !TELEMETRY_REQUIRE_NOEXCEPT || std::is_nothrow_invocable_v<Function&, Args...>;
};

// No target pointer is stored: the template argument remains visible to native
// calls. A weak function may nevertheless be absent after linking, so presence
// is checked separately before invoke(), whose precondition is availability.
// Public methods:
// - snapshot(): Select known target.
// - available(): Check linked presence.
// - invoke(): Invoke selected target.
template<auto Target>
struct StaticFunction {
	using Signature = decltype(Target);
	static_assert(telemetry::detail::nonNullTarget<Target>, "Endpoint target cannot be nullptr");
	static_assert(functionPointer<Signature>, "Endpoint target must be a function");

	[[nodiscard]] constexpr bool snapshot() const noexcept
	{
		return true;
	}

	[[nodiscard]] static bool available(bool) noexcept
	{
		return telemetry::detail::targetAvailable<Target>();
	}

	template<class... Args>
	static decltype(auto) invoke(bool, Args&&... args) noexcept
	{
		return Target(std::forward<Args>(args)...);
	}
};

// Stores a borrowed owner or OwnerSlot address. Direct owners are valid by
// construction and receive no null-owner branch; an OwnerSlot snapshots its
// current pointer and checks it. Target presence is separate from owner presence.
// Public methods:
// - snapshot(): Select borrowed owner.
// - available(): Check target presence.
// - invoke(): Invoke selected method.
template<auto Target, class Owner>
struct StaticMethod {
	using Signature = decltype(Target);
	using Object = typename OwnerObject<Owner>::type;
	static_assert(telemetry::detail::nonNullTarget<Target>, "Endpoint target cannot be nullptr");
	static_assert(std::is_member_function_pointer_v<Signature>, "Endpoint target must be a method");
	static_assert(telemetry::detail::isDirectMemberOwner<Signature, Object>,
	              "Endpoint method requires a direct owner or OwnerSlot of that owner");
	using Facts = reflection::Function<Signature>;
	using Invocable = MemberInvocable<Signature, Object, typename Facts::Arguments>;
	// An rvalue-qualified method is refused for that, by the endpoint's shape.
	static_assert(Invocable::callable || Facts::refQualifier == reflection::RefQualifier::RValue,
	              "Endpoint method cannot be called on this owner: a const owner takes const "
	              "methods only");
	static_assert(Invocable::accepted,
	              "Endpoint method must be noexcept-invocable on this owner: write noexcept after "
	              "its parameters, or set TELEMETRY_REQUIRE_NOEXCEPT to 0");

	Owner* owner;

	[[nodiscard]] constexpr auto snapshot() const noexcept
	{
		if constexpr (telemetry::detail::isOwnerSlot<Owner>)
			return owner->get();
		else
			return owner;
	}

	template<class Pointer>
	[[nodiscard]] static bool available(Pointer selected) noexcept
	{
		if constexpr (telemetry::detail::isOwnerSlot<Owner>) {
			if (selected == nullptr)
				return false;
		}
		return telemetry::detail::targetAvailable<Target>();
	}

	template<class Pointer, class... Args>
	static decltype(auto) invoke(Pointer selected, Args&&... args) noexcept
	{
		// Convert a derived owner to the declaring base subobject first.
		// GCC otherwise warns about a member-pointer access through the
		// derived pointer under strict aliasing. For an exact owner this cast
		// is a no-op, preserving the direct-call codegen at -Os.
		using Declaring = typename reflection::Function<Signature>::Owner;
		using MaybeConst = std::conditional_t<std::is_const_v<Object>, const Declaring, Declaring>;
		using Base =
		    std::conditional_t<std::is_volatile_v<Object>, volatile MaybeConst, MaybeConst>;
		auto* base = static_cast<Base*>(selected);
		return (base->*Target)(std::forward<Args>(args)...);
	}
};

// Copies the exact native function pointer. Erased contexts point to this
// binding's table-owned storage; there is no function-pointer-to-void* conversion.
// Public methods:
// - snapshot(): Select function pointer.
// - available(): Check pointer presence.
// - invoke(): Invoke selected function.
template<class Function>
struct RuntimeFunction {
	using Signature = Function;
	static_assert(functionPointer<Function>, "Endpoint callback must be a function pointer");

	Function function;

	[[nodiscard]] constexpr Function snapshot() const noexcept
	{
		return function;
	}

	[[nodiscard]] static bool available(Function selected) noexcept
	{
		return telemetry::detail::pointerPresent(selected);
	}

	template<class... Args>
	static decltype(auto) invoke(Function selected, Args&&... args) noexcept
	{
		return selected(std::forward<Args>(args)...);
	}
};

// Named callable objects remain borrowed, retaining their constness and
// transitive lifetimes. A wrapped function-pointer variable is also borrowed,
// but each invocation copies its nullable target once before checking it.
// Public methods:
// - snapshot(): Select borrowed callable.
// - available(): Confirm borrowed presence.
// - invoke(): Invoke borrowed callable.
template<class Callable>
struct BorrowedCallable {
	using Signature = std::remove_cv_t<Callable>;
	using Invocable =
	    CallableInvocable<Callable, typename reflection::Function<Signature>::Arguments>;
	static_assert(Invocable::callable, "Endpoint callable cannot be called as borrowed: a const "
	                                   "object takes a const call operator only");
	static_assert(Invocable::accepted,
	              "Endpoint callable must be noexcept-invocable as borrowed: write noexcept after "
	              "its parameters, or set TELEMETRY_REQUIRE_NOEXCEPT to 0");
	Callable* callable;

	[[nodiscard]] constexpr auto snapshot() const noexcept
	{
		if constexpr (functionPointer<std::remove_cv_t<Callable>>)
			return *callable;
		else
			return callable;
	}

	template<class Target>
	[[nodiscard]] static constexpr bool available(Target selected) noexcept
	{
		if constexpr (functionPointer<std::remove_cv_t<Callable>>)
			return telemetry::detail::pointerPresent(selected);
		else
			return true;
	}

	template<class Target, class... Args>
	static decltype(auto) invoke(Target selected, Args&&... args) noexcept
	{
		if constexpr (functionPointer<std::remove_cv_t<Callable>>)
			return selected(std::forward<Args>(args)...);
		else
			return (*selected)(std::forward<Args>(args)...);
	}
};

// Borrow the stable slot and take its target once per endpoint operation.
// Function/context targets are copied values; delegate targets are slot views.
// Both strategies require binding/reset to be serialized with invocation.
// Public methods:
// - snapshot(): Select slot target.
// - available(): Check selected presence.
// - invoke(): Invoke selected target.
template<class Slot>
struct BorrowedSlot {
	using Signature = typename std::remove_cv_t<Slot>::Signature;
	Slot* slot;

	[[nodiscard]] constexpr auto snapshot() const noexcept
	{
		return slot->get();
	}

	template<class Target>
	[[nodiscard]] static bool available(const Target& selected) noexcept
	{
		return static_cast<bool>(selected);
	}

	template<class Target, class... Args>
	static decltype(auto) invoke(Target selected, Args&&... args) noexcept
	{
		if constexpr (std::is_pointer_v<Target>)
			return selected(std::forward<Args>(args)...);
		else
			return selected.invoke(std::forward<Args>(args)...);
	}
};

template<class Callable>
[[nodiscard]] constexpr auto borrow(Callable& callable) noexcept
{
	if constexpr (std::is_function_v<Callable>)
		return RuntimeFunction<Callable*>{std::addressof(callable)};
	else if constexpr (telemetry::detail::isCallableSlot<Callable>)
		return BorrowedSlot<Callable>{std::addressof(callable)};
	else
		return BorrowedCallable<Callable>{std::addressof(callable)};
}

// Runtime entries store the object actually needed by a binding. Known
// methods/callables/slots need no extra pointer through their definition.
// Runtime function pointers stay in a Binding object: a function pointer is
// never converted to void*, and custom bindings retain their snapshot hook.
// Public methods:
// - context(): Borrow minimal context.
// - snapshot(): Select typed target.
template<class Binding>
struct ErasedBinding {
	[[nodiscard]] static constexpr const void* context(const Binding& binding) noexcept
	{
		return std::addressof(binding);
	}

	[[nodiscard]] static auto snapshot(const void* context) noexcept
	{
		return static_cast<const Binding*>(context)->snapshot();
	}
};

template<class Object>
[[nodiscard]] constexpr const void* eraseBindingObject(Object* object) noexcept
{
	return const_cast<const std::remove_volatile_t<Object>*>(object);
}

template<class Object>
[[nodiscard]] Object* restoreBindingObject(const void* context) noexcept
{
	// Restore the original cv-qualified type, not a writable view of const data.
	return static_cast<Object*>(const_cast<void*>(context));
}

// Minimal erased context and typed target selection for a binding.
// Public methods:
// - context(): Borrow minimal context.
// - snapshot(): Select typed target.
template<auto Target>
struct ErasedBinding<StaticFunction<Target>> {
	[[nodiscard]] static constexpr const void* context(const StaticFunction<Target>&) noexcept
	{
		return nullptr;
	}

	[[nodiscard]] static constexpr bool snapshot(const void*) noexcept
	{
		return true;
	}
};

// Minimal erased context and typed target selection for a binding.
// Public methods:
// - context(): Borrow minimal context.
// - snapshot(): Select typed target.
template<auto Target, class Owner>
struct ErasedBinding<StaticMethod<Target, Owner>> {
	[[nodiscard]] static constexpr const void*
	context(const StaticMethod<Target, Owner>& binding) noexcept
	{
		return eraseBindingObject(binding.owner);
	}

	[[nodiscard]] static auto snapshot(const void* context) noexcept
	{
		auto* owner = restoreBindingObject<Owner>(context);
		if constexpr (telemetry::detail::isOwnerSlot<Owner>)
			return owner->get();
		else
			return owner;
	}
};

// Minimal erased context and typed target selection for a binding.
// Public methods:
// - context(): Borrow minimal context.
// - snapshot(): Select typed target.
template<class Callable>
struct ErasedBinding<BorrowedCallable<Callable>> {
	[[nodiscard]] static constexpr const void*
	context(const BorrowedCallable<Callable>& binding) noexcept
	{
		return eraseBindingObject(binding.callable);
	}

	[[nodiscard]] static auto snapshot(const void* context) noexcept
	{
		return BorrowedCallable<Callable>{restoreBindingObject<Callable>(context)}.snapshot();
	}
};

// Minimal erased context and typed target selection for a binding.
// Public methods:
// - context(): Borrow minimal context.
// - snapshot(): Select typed target.
template<class Slot>
struct ErasedBinding<BorrowedSlot<Slot>> {
	[[nodiscard]] static constexpr const void* context(const BorrowedSlot<Slot>& binding) noexcept
	{
		return eraseBindingObject(binding.slot);
	}

	[[nodiscard]] static auto snapshot(const void* context) noexcept
	{
		return restoreBindingObject<Slot>(context)->get();
	}
};

// Field and Command reuse the proven target storage/snapshot/invocation
// classes. Service semantics and its public factories remain unchanged.
template<class T>
inline constexpr bool callable =
    DirectFunction<std::decay_t<T>> || telemetry::detail::isCallableSlot<std::remove_cvref_t<T>> ||
    ReferenceWrapper<std::remove_cvref_t<T>>::value ||
    requires { &std::remove_cvref_t<T>::operator(); };

// An ordinary callback parameter is either a copied function pointer or a
// stable lvalue/reference_wrapper. Capturing temporary closures cannot be
// retained by a definition and must use an explicitly owning DelegateSlot.
template<class T>
concept Bindable =
    callable<T> && (DirectFunction<std::decay_t<T>> || std::is_lvalue_reference_v<T> ||
                    ReferenceWrapper<std::remove_cvref_t<T>>::value);

template<class Callable>
    requires Bindable<Callable>
[[nodiscard]] constexpr auto binding(Callable&& value) noexcept
{
	if constexpr (DirectFunction<std::decay_t<Callable>>) {
		using Function = decltype(+value);
		static_assert(!TELEMETRY_REQUIRE_NOEXCEPT || noexcept(+value),
		              "Function-pointer conversion must be noexcept: write noexcept after it, or "
		              "set TELEMETRY_REQUIRE_NOEXCEPT to 0");
		return RuntimeFunction<Function>{+value};
	} else if constexpr (ReferenceWrapper<std::remove_cvref_t<Callable>>::value) {
		return borrow(value.get());
	} else {
		return borrow(value);
	}
}

template<class Owner>
concept StableOwner =
    std::is_lvalue_reference_v<Owner> || ReferenceWrapper<std::remove_cvref_t<Owner>>::value;

template<auto Target, class Owner>
    requires StableOwner<Owner>
[[nodiscard]] constexpr auto method(Owner&& owner) noexcept
{
	if constexpr (ReferenceWrapper<std::remove_cvref_t<Owner>>::value) {
		return method<Target>(owner.get());
	} else {
		using Object = std::remove_reference_t<Owner>;
		return StaticMethod<Target, Object>{std::addressof(owner)};
	}
}

} // namespace telemetry::detail

#endif
