/*
 * @file Service.hpp
 * @brief Native service bindings with inferred request and response types.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

/*
 * Declares a named native request/response operation with exact signature rules.
 *
 * Services accept zero or one aggregate request and return an aggregate, void,
 * or an owning/borrowed status wrapper. The definition normalizes those forms
 * without adding transport behavior. It borrows names and bindings, resolves
 * a late-bound target once and preserves application status on native calls.
 */

#ifndef TELEMETRY_SERVICE_SERVICE_HPP
#define TELEMETRY_SERVICE_SERVICE_HPP
#pragma once

#include "../reflection/Callable.hpp"
#include "../detail/Ask.hpp"
#include "../detail/Binding.hpp"
#include "../detail/Name.hpp"
#include "../result/ServiceResult.hpp"
#include "../result/BorrowedServiceResult.hpp"
#include "../type/Traits.hpp"

#include <common/Owner.hpp>
#include <common/Target.hpp>
#include <common/ContextFunctionSlot.hpp>
#include <common/DelegateRefSlot.hpp>
#include <common/DelegateSlot.hpp>
#include <common/FunctionSlot.hpp>
#include <common/OwnerSlot.hpp>

#include <cstddef>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace telemetry {
template<class... Definitions>
class ServiceTable;

namespace service_detail {

// Validates exact Service request/response forms before binding.
template<class Signature>
struct Shape : reflection::EndpointTraits<reflection::EndpointKind::Service, Signature> {
	using Base = reflection::EndpointTraits<reflection::EndpointKind::Service, Signature>;
	using Request = typename Base::Request;
	using Response = typename Base::Response;
	using Result = typename Base::Result;
	using WrappedResult =
	    std::conditional_t<Base::wrapsBorrowedServiceResult, BorrowedServiceResult<Response>,
	                       ServiceResult<Response>>;

	// A result wrapper can occur as an incomplete return type in a declaration.
	// Validate its payload here, rather than waiting for wrapper construction.
	static_assert(std::is_same_v<Response, std::remove_cvref_t<Response>>,
	              "Service response payload must be an unqualified native type");
	static_assert(!Base::wrapsBorrowedServiceResult || !std::is_void_v<Response>,
	              "Borrowed Service response must be a non-void aggregate");
	static_assert(std::is_void_v<Request> || Type<Request>::kind == TypeKind::Struct,
	              "Service request must be an aggregate struct or void: put a single value in a "
	              "struct of its own");
	static_assert(std::is_void_v<Response> || Type<Response>::kind == TypeKind::Struct,
	              "Service response must be an aggregate struct or void: put a single value in a "
	              "struct of its own");
	static_assert(
	    Base::wrapsServiceResult ? std::is_same_v<Result, WrappedResult>
	    : Base::borrowsResponse
	        ? std::is_same_v<Result, std::add_lvalue_reference_t<std::add_const_t<Response>>>
	        : std::is_same_v<Result, Response>,
	    "Service must return Response, void or the exact ServiceResult<Response>, BorrowedServiceResult<Response>, or const Response&");
};

} // namespace service_detail

// A named typed request/response declaration with borrowed binding state.
// call() normalizes a plain callback return into ServiceResult or a borrowed
// view while preserving an explicitly returned application status. Borrowed
// responses must remain alive for the caller's use; no transport owns them here.
// Public methods:
// - ServiceDefinition(): Bind named operation.
// - name(): Borrow endpoint name.
// - ask(): Say that a person is to be asked before a client calls it.
// - askArea(): Borrow the descriptor attribute of that.
// - call(): Invoke native service.
template<class Binding, class Asked = detail::NoAsk>
class ServiceDefinition {
	using Shape = service_detail::Shape<typename Binding::Signature>;

public:
	using Request = typename Shape::Request;
	using Response = typename Shape::Response;
	static constexpr bool borrowsResponse = Shape::borrowsResponse;
	using Result = std::conditional_t<borrowsResponse, BorrowedServiceResult<Response>,
	                                  ServiceResult<Response>>;

	static constexpr bool asks = Asked::written;

	constexpr ServiceDefinition(detail::Name name, Binding binding, Asked ask = {}) noexcept
	    : name_(name), binding_(binding), ask_(ask)
	{} // detail::Name already validated the borrowed metadata.

	[[nodiscard]] constexpr const char* name() const noexcept
	{
		return name_;
	}

	// It is no lock: a call that comes is carried out, whoever sends it, and a Modbus
	// master is not asked. Where the device must refuse, its own code does. ask() says in the
	// description that a person is to be asked before a client calls this, with the sentence
	// given, at most 120 bytes of UTF-8, or without one, and the window that shows the device
	// asks. It guards against a slip of the hand. May still change.
	[[nodiscard]] constexpr auto ask() const noexcept
	{
		return ask("");
	}

	template<std::size_t Size>
	[[nodiscard]] constexpr auto ask(const char (&text)[Size]) const noexcept
	{
		using Asking = decltype(detail::askOf(text));
		return ServiceDefinition<Binding, Asking>{detail::Name{name_}, binding_,
		                                          detail::askOf(text)};
	}

	// The attribute area of the endpoint's record; empty without ask().
	[[nodiscard]] constexpr std::span<const std::byte> askArea() const noexcept
	{
		return ask_.area();
	}

	[[nodiscard]] Result call() const noexcept
	    requires std::is_void_v<Request>
	{
		return callResolved();
	}

	template<class Argument>
	    requires(!std::is_void_v<Request> &&
	             std::is_same_v<std::remove_cvref_t<Argument>, Request> &&
	             !std::is_volatile_v<std::remove_reference_t<Argument>>)
	[[nodiscard]] Result call(Argument&& request) const noexcept
	{
		return callResolved(std::forward<Argument>(request));
	}

private:
	template<class... Definitions>
	friend class ServiceTable;

	using BindingType = Binding;
	// What is called is the same with ask() and without, so its code is made once.
	using Called = ServiceDefinition<Binding>;

	template<class... Args>
	[[nodiscard]] Result callResolved(Args&&... args) const noexcept
	{
		// A slot returns one target snapshot; availability and invocation use
		// that same snapshot. Direct owners do not receive a null check.
		auto selected = binding_.snapshot();
		if (!Binding::available(selected))
			return Result::failure(ServiceStatus::Unavailable);

		return invokeSelected(selected, std::forward<Args>(args)...);
	}

	// Keep native and encoded instantiations separate. Otherwise GCC 13 -Os
	// shares this wrapper with the erased thunk and leaves an out-of-line
	// call even when the native owner/target are known. No forced inlining of
	// the callback or encoded boundary is needed; both paths have one body.
	template<bool Encoded = false, class Selected, class... Args>
	[[nodiscard]] static Result invokeSelected(Selected selected, Args&&... args) noexcept
	{
		if constexpr (Shape::wrapsServiceResult) {
			// Preserve application statuses for both owning and borrowed results.
			return Binding::invoke(selected, std::forward<Args>(args)...);
		} else if constexpr (borrowsResponse) {
			return Result::success(Binding::invoke(selected, std::forward<Args>(args)...));
		} else if constexpr (std::is_void_v<Response>) {
			Binding::invoke(selected, std::forward<Args>(args)...);
			return Result::success();
		} else {
			return Result::successFrom([&]() -> Response {
				return Binding::invoke(selected, std::forward<Args>(args)...);
			});
		}
	}

	const char* name_;
	Binding binding_;
	[[no_unique_address]] Asked ask_;
};

namespace service_detail {
template<class T>
inline constexpr bool isDefinition = false;

template<class Binding, class Asked>
inline constexpr bool isDefinition<ServiceDefinition<Binding, Asked>> = true;
} // namespace service_detail

// Template-target forms keep the exact function/method in the binding type.
template<auto Target>
    requires detail::functionPointer<decltype(Target)>
[[nodiscard]] constexpr auto service(detail::Name name) noexcept
{
	return ServiceDefinition{name, detail::StaticFunction<Target>{}};
}

template<auto Target, class Owner>
    requires std::is_member_function_pointer_v<decltype(Target)>
[[nodiscard]] constexpr auto service(detail::Name name, Owner& owner) noexcept
{
	return ServiceDefinition{name, detail::StaticMethod<Target, Owner>{std::addressof(owner)}};
}

template<auto Target, class Owner>
    requires(std::is_member_function_pointer_v<decltype(Target)> &&
             !std::is_lvalue_reference_v<Owner> &&
             !detail::ReferenceWrapper<std::remove_cvref_t<Owner>>::value)
void service(const char*, std::remove_reference_t<Owner>&&) = delete;

// Explicit Owner arguments must not let a proxy conversion hide the actual
// borrowed object. Deduce Argument separately, including its value category.
template<auto Target, class ExplicitOwner = void, class Argument>
    requires(std::is_member_function_pointer_v<decltype(Target)> &&
             !detail::ReferenceWrapper<std::remove_cvref_t<Argument>>::value &&
             !telemetry::detail::isBorrowedObjectArgument<ExplicitOwner, Argument>)
void service(const char*, Argument&&) = delete;

// A braced list otherwise bypasses Argument deduction. In particular, a
// temporary list element must never become the stored owner address.
template<auto Target, class Owner, class Argument>
    requires(std::is_member_function_pointer_v<decltype(Target)> &&
             !telemetry::detail::isBorrowedObjectArgument<Owner, Argument&>)
void service(const char*, std::initializer_list<Argument>) = delete;

template<auto Target, class Owner>
    requires std::is_member_function_pointer_v<decltype(Target)>
[[nodiscard]] constexpr auto service(detail::Name name,
                                     std::reference_wrapper<Owner> owner) noexcept
{
	return service<Target>(name, owner.get());
}

// A function pointer or stateless lambda is copied as an exact native pointer.
template<class Callable>
    requires detail::DirectFunction<Callable>
[[nodiscard]] constexpr auto service(detail::Name name, Callable callable) noexcept
{
	using Function = decltype(+callable);
	static_assert(!TELEMETRY_REQUIRE_NOEXCEPT || noexcept(+callable),
	              "Service function-pointer conversion must be noexcept: write noexcept after it, "
	              "or set TELEMETRY_REQUIRE_NOEXCEPT to 0");
	return ServiceDefinition{name, detail::RuntimeFunction<Function>{+callable}};
}

// Stateful callables and every slot family are borrowed by stable address.
template<class Callable>
    requires(std::is_class_v<Callable> && !detail::DirectFunction<Callable> &&
             !detail::ReferenceWrapper<std::remove_cv_t<Callable>>::value)
[[nodiscard]] constexpr auto service(detail::Name name, Callable& callable) noexcept
{
	return ServiceDefinition{name, detail::borrow(callable)};
}

template<class Callable>
    requires(std::is_class_v<std::remove_cvref_t<Callable>> &&
             !std::is_lvalue_reference_v<Callable> &&
             !detail::DirectFunction<std::remove_cvref_t<Callable>> &&
             !detail::ReferenceWrapper<std::remove_cvref_t<Callable>>::value)
void service(const char*, Callable&&) = delete;

template<class Callable>
[[nodiscard]] constexpr auto service(detail::Name name,
                                     std::reference_wrapper<Callable> callable) noexcept
{
	return ServiceDefinition{name, detail::borrow(callable.get())};
}

} // namespace telemetry

#endif
