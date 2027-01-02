/*
 * @file Field.hpp
 * @brief Exact native values and optional setters for structured fields.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

/*
 * Declares a named native value with an optional exact-type setter.
 *
 * A getter either returns an owning value or borrows a const lvalue; read()
 * preserves that distinction. A setter answers with a WriteResult; one that
 * returns nothing is Applied always. readAs explicitly requests an owning
 * value and permits checked numeric conversion. Definitions borrow names and
 * bindings, and applications provide synchronization and validation of their state.
 *
 * A Field can also be bound straight to a variable or a struct member,
 * field(name, variable): read through a const reference, written by
 * assignment, read-only when the variable is const or passed as std::cref,
 * with an optional check before the assignment and notification after it;
 * guarded(variable, guard) copies and assigns under the application's guard.
 */

#ifndef TELEMETRY_FIELD_FIELD_HPP
#define TELEMETRY_FIELD_FIELD_HPP
#pragma once

#include "../detail/Binding.hpp"
#include "../detail/FieldAccess.hpp"
#include "../detail/Name.hpp"
#include "../detail/VariableBinding.hpp"
#include "../type/ValueLimits.hpp"
#include <telemetry/result/EndpointStatus.hpp>
#include "../result/BorrowedValue.hpp"
#include <cstddef>
#include <cstdlib>
#include <optional>

namespace telemetry {

template<class... Definitions>
class FieldTable;

namespace field_detail {
// Empty marker for an absent declared Field setter capability.
struct NoSetter {};

// Empty marker for a Field without a range, a unit or a default.
struct NoLimits {};

// A named constraint keeps invalid writes absent from requires expressions
// while the compiler diagnostic points callers to explicit conversion.
template<class Argument, class Value>
concept ExactFieldWriteArgumentUse_writeAs_for_conversion =
    std::is_same_v<std::remove_cvref_t<Argument>, Value> &&
    !std::is_volatile_v<std::remove_reference_t<Argument>>;

// Validates a Field getter and preserves owning/borrowed result shape.
template<class Binding>
struct GetterShape
    : reflection::EndpointTraits<reflection::EndpointKind::Field, typename Binding::Signature> {
	using Base =
	    reflection::EndpointTraits<reflection::EndpointKind::Field, typename Binding::Signature>;
	using Facts = reflection::Function<typename Binding::Signature>;
	using RawResult = typename Facts::Result;
	using Value = std::remove_cvref_t<RawResult>;
	static_assert(Facts::arity == 0, "Field getter must take no arguments: bind a function or "
	                                 "lambda that calls it with them");
	static_assert(!std::is_void_v<Value> &&
	                  (std::is_same_v<RawResult, Value> || Base::borrowsResult),
	              "Field getter must return an unqualified native value or an exact const lvalue "
	              "reference: bind a function or lambda that returns the value");
	static_assert(Type<Value>::kind != TypeKind::Void, "Field value cannot be void");
};

template<class Binding, class Value>
consteval bool checkSetter()
{
	if constexpr (!std::is_same_v<Binding, NoSetter>) {
		using Shape = reflection::EndpointTraits<reflection::EndpointKind::Field,
		                                         typename Binding::Signature>;
		static_assert(
		    std::is_same_v<typename Shape::Result, telemetry::WriteResult> ||
		        std::is_void_v<typename Shape::Result>,
		    "Field setter must return telemetry::WriteResult, or void for always Applied: "
		    "bind a function or lambda that turns any other answer into one of them");
		static_assert(Shape::Callable::arity == 1 && std::is_same_v<typename Shape::Request, Value>,
		              "Field setter must accept the exact getter type by value or const reference: "
		              "bind a function or lambda that takes it and converts");
	}
	return true;
}

// Calls the selected setter. One that returns nothing has no way to refuse,
// so its write is Applied, as a void Command is Executed.
template<class Setter, class Target, class Argument>
[[nodiscard]] TELEMETRY_FORCE_INLINE telemetry::WriteResult callSetter(Target selected,
                                                                       Argument&& value) noexcept
{
	using Answer = decltype(Setter::invoke(selected, std::forward<Argument>(value)));
	if constexpr (std::is_void_v<Answer>) {
		Setter::invoke(selected, std::forward<Argument>(value));
		return telemetry::WriteResult::Applied;
	} else {
		return Setter::invoke(selected, std::forward<Argument>(value));
	}
}

// What a variable Field's setter holds, to replace one hook of it.
template<class Setter>
struct VariableSetterParts {
	static constexpr bool variable = false;
};

template<class T, class Guard, class Check, class Applied>
struct VariableSetterParts<detail::VariableSetter<T, Guard, Check, Applied>> {
	static constexpr bool variable = true;
	using Value = T;
	using GuardType = Guard;
	using CheckType = Check;
	using AppliedType = Applied;
};

template<class>
inline constexpr bool notAVariableField = false;

// What setting() checks a written value with: both bounds included, every
// element of an array. The bounds are converted as range() converts them, so
// the device takes exactly the numbers a client is shown - 0.1 for a float is
// 0.1f in both.
template<class T, auto Low, auto High>
[[nodiscard]] telemetry::WriteResult insideRange(const T& value) noexcept
{
	using Element = typename limits_detail::Element<T>::type;
	constexpr Element low = limits_detail::convert<Element>(limits_detail::Bound{Low});
	constexpr Element high = limits_detail::convert<Element>(limits_detail::Bound{High});
	// Asked this way round a NaN, which compares with nothing, is outside.
	const auto inside = [](Element number) {
		return number >= low && number <= high;
	};
	bool all = true;
	if constexpr (std::is_same_v<T, Element>)
		all = inside(value);
	else
		for (const Element number : value)
			all = all && inside(number);
	return all ? telemetry::WriteResult::Applied : telemetry::WriteResult::InvalidValue;
}

template<class T, auto Low, auto High>
struct RangeCheck : detail::StaticFunction<&insideRange<T, Low, High>> {};

// A setter of the application's behind the same check: a value outside the
// range is refused before the setter is called, whatever the setter returns.
// Public methods:
// - snapshot(): Select the setter's target.
// - available(): Whether the setter is there.
// - invoke(): Check the range, then call the setter.
template<class T, class Inner, auto Low, auto High>
struct RangeSetter {
	using Signature = telemetry::WriteResult(const T&) noexcept;
	[[no_unique_address]] Inner setter;

	[[nodiscard]] constexpr auto snapshot() const noexcept
	{
		return setter.snapshot();
	}

	template<class Target>
	[[nodiscard]] static constexpr bool available(const Target& selected) noexcept
	{
		return Inner::available(selected);
	}

	template<class Target>
	static telemetry::WriteResult invoke(Target selected, const T& value) noexcept
	{
		const telemetry::WriteResult verdict = insideRange<T, Low, High>(value);
		if (verdict != telemetry::WriteResult::Applied)
			return verdict;
		return callSetter<Inner>(selected, value);
	}
};

// Whether a Field's setter came from setting().
template<class>
inline constexpr bool keepsRange = false;

template<class T, class Guard, auto Low, auto High, class Applied>
inline constexpr bool
    keepsRange<detail::VariableSetter<T, Guard, RangeCheck<T, Low, High>, Applied>> = true;

template<class T, class Inner, auto Low, auto High>
inline constexpr bool keepsRange<RangeSetter<T, Inner, Low, High>> = true;

// Whether setting<Low, High>() takes a value of type T; explains when not.
template<class T, auto Low, auto High>
consteval bool checkSettingRange()
{
	static_assert(
	    limits_detail::limitable<T>,
	    "setting() takes a number or an array of numbers: a bool, an enum or a struct has "
	    "no range, ts::field() binds it");
	if constexpr (limits_detail::limitable<T>) {
		using Element = typename limits_detail::Element<T>::type;
		static_assert(limits_detail::convert<Element>(limits_detail::Bound{Low}) <=
		                  limits_detail::convert<Element>(limits_detail::Bound{High}),
		              "setting<low, high>(): low is greater than high");
	}
	return limits_detail::limitable<T>;
}
} // namespace field_detail

namespace detail {
// A runtime entry keeps what the application's own setter needs: the range is
// in the type.
template<class T, class Inner, auto Low, auto High>
struct ErasedBinding<field_detail::RangeSetter<T, Inner, Low, High>> {
	[[nodiscard]] static constexpr const void*
	context(const field_detail::RangeSetter<T, Inner, Low, High>& binding) noexcept
	{
		return ErasedBinding<Inner>::context(binding.setter);
	}

	[[nodiscard]] static auto snapshot(const void* context) noexcept
	{
		return ErasedBinding<Inner>::snapshot(context);
	}
};
} // namespace detail

// A named typed getter plus a declared optional setter capability. read()
// returns optional<Value> for owning getters or BorrowedValue<Value> for a
// const-reference getter. The definition borrows name and binding state;
// synchronization and coherence across different Fields belong to the owner.
// Public methods:
// - FieldDefinition(): Bind named endpoints.
// - name(): Borrow endpoint name.
// - read(): Read native value.
// - write(): Apply native value.
// - readAs(): Read owning conversion.
// - readAsResult(): Read owning conversion with native failure status.
// - writeAs(): Apply checked conversion.
template<class Getter, class Setter = field_detail::NoSetter, class Limits = field_detail::NoLimits>
class FieldDefinition {
public:
	using Value = typename field_detail::GetterShape<Getter>::Value;
	static constexpr bool borrowsValue = field_detail::GetterShape<Getter>::borrowsResult;
	using ReadResult = std::conditional_t<borrowsValue, BorrowedValue<Value>, std::optional<Value>>;
	static constexpr bool writable = !std::is_same_v<Setter, field_detail::NoSetter>;
	static constexpr bool hasLimits = !std::is_same_v<Limits, field_detail::NoLimits>;
	static_assert(field_detail::checkSetter<Setter, Value>());

	constexpr FieldDefinition(detail::Name name, Getter getter, Setter setter = {},
	                          Limits limits = {}) noexcept
	    : name_(name), getter_(getter), setter_(setter), limits_(limits)
	{} // detail::Name already validated the borrowed metadata.

	// The Field's range, both bounds included, for a number or an array of
	// numbers (every element): each bound must be exactly a value of its type.
	// Advisory: a client shows it and refuses outside it before sending; the
	// device takes whatever its setter or check takes, a void setter and a
	// variable any value, NaN too. setting<low, high>() shows the range and
	// keeps it, for a variable and for a setter.
	template<class Low, class High>
	    requires(std::is_arithmetic_v<Low> && std::is_arithmetic_v<High>)
	[[nodiscard]] constexpr auto range(Low low, High high) const noexcept
	{
		static_assert(limits_detail::limitable<Value>,
		              "range() takes a Field of a number or an array of numbers");
		static_assert(
		    !(hasLimits && field_detail::keepsRange<Setter>),
		    "A setting() has its range already, and another one would show a client other "
		    "limits than the device keeps: write the range once, setting<low, high>()");
		auto limits = startLimits();
		using Element = typename limits_detail::Element<Value>::type;
		limits.range(limits_detail::convert<Element>(limits_detail::Bound{low}),
		             limits_detail::convert<Element>(limits_detail::Bound{high}));
		return withLimits(limits);
	}

	// On a Field bound to a variable: a check, WriteResult(const T&) noexcept,
	// that sees a written value before the assignment - anything but Applied
	// is the write's result and leaves the variable as it was. The same as
	// field(name, variable, check), as an option:
	//   ts::field("Config", config).check(&checkConfig).onWrite(&recompute)
	template<class Check>
	    requires detail::Bindable<Check>
	[[nodiscard]] constexpr auto check(Check&& check) const noexcept
	{
		using Parts = field_detail::VariableSetterParts<Setter>;
		if constexpr (!Parts::variable) {
			static_assert(
			    field_detail::notAVariableField<Check>,
			    "check() takes a Field bound to a variable that can be written: "
			    "ts::field(name, variable).check(&f); a Field with a setter checks in it");
			return *this;
		} else {
			static_assert(!field_detail::keepsRange<Setter>,
			              "A setting() already has its check, the range: for one of your own write "
			              "ts::field(name, variable).range(low, high).check(&f) and refuse what is "
			              "outside the range in f too");
			static_assert(field_detail::keepsRange<Setter> ||
			                  std::is_same_v<typename Parts::CheckType, detail::NoCheck>,
			              "This Field already has a check");
			auto bound = detail::binding(std::forward<Check>(check));
			static_assert(detail::checkHook<decltype(bound), typename Parts::Value>());
			using Next = detail::VariableSetter<typename Parts::Value, typename Parts::GuardType,
			                                    decltype(bound), typename Parts::AppliedType>;
			return FieldDefinition<Getter, Next, Limits>{
			    detail::Name{name_}, getter_, Next{setter_.storage, bound, setter_.applied},
			    limits_};
		}
	}

	// On a Field bound to a variable: a notification, void(const T&) noexcept,
	// called after the assignment with the value now held - to recompute what
	// depends on it. The same as field(name, variable, check, applied), or with
	// nullptr for the check, as an option.
	template<class Applied>
	    requires detail::Bindable<Applied>
	[[nodiscard]] constexpr auto onWrite(Applied&& applied) const noexcept
	{
		using Parts = field_detail::VariableSetterParts<Setter>;
		if constexpr (!Parts::variable) {
			static_assert(
			    field_detail::notAVariableField<Applied>,
			    "onWrite() takes a Field bound to a variable that can be written: "
			    "ts::field(name, variable).onWrite(&g); a Field with a setter notifies in it");
			return *this;
		} else {
			static_assert(std::is_same_v<typename Parts::AppliedType, detail::NoNotification>,
			              "This Field already has a notification");
			auto bound = detail::binding(std::forward<Applied>(applied));
			static_assert(detail::appliedHook<decltype(bound), typename Parts::Value>());
			using Next = detail::VariableSetter<typename Parts::Value, typename Parts::GuardType,
			                                    typename Parts::CheckType, decltype(bound)>;
			return FieldDefinition<Getter, Next, Limits>{
			    detail::Name{name_}, getter_, Next{setter_.storage, setter_.check, bound}, limits_};
		}
	}

	// The Field's step, the increment a client's editor moves its value by on
	// the arrow keys, for a number or an array of numbers (every element):
	// positive and exactly a value of its type. Advisory: a value between steps
	// inside the range is still accepted.
	template<class Step>
	    requires(std::is_arithmetic_v<Step> && !std::is_same_v<Step, bool>)
	[[nodiscard]] constexpr auto step(Step value) const noexcept
	{
		static_assert(limits_detail::limitable<Value>,
		              "step() takes a Field of a number or an array of numbers");
		auto limits = startLimits();
		using Element = typename limits_detail::Element<Value>::type;
		limits.step(limits_detail::convert<Element>(limits_detail::Bound{value}));
		return withLimits(limits);
	}

	// The Field's unit, shown beside its value: 1 to 32 bytes of UTF-8; the
	// text is borrowed, so a literal.
	[[nodiscard]] constexpr auto unit(std::string_view text) const noexcept
	{
		static_assert(limits_detail::limitable<Value>,
		              "unit() takes a Field of a number or an array of numbers");
		if (!limits_detail::unitValid(text))
			limits_detail::unitNotValid();
		auto limits = startLimits();
		limits.unit(text);
		return withLimits(limits);
	}

	// How many digits behind the point are shown of the Field, 0 to 9, for a
	// float, a double or an array of them (every element). A word to whoever
	// shows it: what is read, sent, judged and recorded is the whole number.
	// Unlike the other options it makes the Field another type, so that a Field
	// without it takes no byte for it: one array does not take a Field with
	// decimals() and one without. May still change.
	[[nodiscard]] constexpr auto decimals(int count) const noexcept
	{
		static_assert(limits_detail::fractional<Value>,
		              "decimals() takes a Field of a float, a double or an array of them");
		return withLimits(startLimits().withDecimals(limits_detail::decimalsOf(count)));
	}

	// The Field's default, offered by a client as Reset to default; inside
	// the range when there is one. A number is converted exactly; an enum,
	// a bool or an array is given as the Field's own type.
	template<class Given>
	[[nodiscard]] constexpr auto defaultValue(const Given& value) const noexcept
	{
		static_assert(Type<Value>::kind != TypeKind::Struct,
		              "A struct Field's defaults are its type's: TypeReflection<T>::limits with "
		              "telemetry::defaults()");
		auto limits = startLimits();
		if constexpr (limits_detail::number<Value> && std::is_arithmetic_v<Given> &&
		              !std::is_same_v<Given, bool>) {
			limits.defaultValue(limits_detail::convert<Value>(limits_detail::Bound{value}));
		} else {
			static_assert(
			    std::is_same_v<Given, Value>,
			    "defaultValue() takes the Field's own type, or a number for a number Field");
			limits.defaultValue(value);
		}
		return withLimits(limits);
	}

	// The attribute area of this Field's endpoint record; empty without limits.
	[[nodiscard]] constexpr std::span<const std::byte> limitArea() const noexcept
	{
		if constexpr (hasLimits)
			return limits_.area();
		else
			return {};
	}

	[[nodiscard]] constexpr const char* name() const noexcept
	{
		return name_;
	}

	// Keep this tiny binding adapter visible at a known call site. Runtime
	// As dispatch can otherwise make -Os outline it for unrelated callers,
	// hiding the direct owner's address and adding an optional return roundtrip.
	[[nodiscard]] TELEMETRY_FORCE_INLINE ReadResult read() const noexcept
	{
		auto selected = getter_.snapshot();
		if (!Getter::available(selected))
			return {};
		if constexpr (borrowsValue)
			return ReadResult::from(Getter::invoke(selected));
		else
			return Getter::invoke(selected);
	}

	// Exact native writes preserve the argument's value/reference category.
	// An absent declared setter is ReadOnly; an empty setter slot is Unavailable.
	template<class Argument>
	    requires field_detail::ExactFieldWriteArgumentUse_writeAs_for_conversion<Argument, Value>
	[[nodiscard]] telemetry::WriteResult write(Argument&& value) const noexcept
	{
		if constexpr (!writable) {
			return telemetry::WriteResult::ReadOnly;
		} else {
			auto selected = setter_.snapshot();
			if (!Setter::available(selected))
				return telemetry::WriteResult::Unavailable;
			return field_detail::callSetter<Setter>(selected, std::forward<Argument>(value));
		}
	}

	// Request an owning result. Only exact structural types or checked numeric
	// conversions are supported, so this opt-in never hides a generic container.
	template<class To>
	    requires std::is_same_v<To, std::remove_cvref_t<To>>
	[[nodiscard]] TELEMETRY_FORCE_INLINE std::optional<To> readAs() const noexcept
	{
		static_assert(Type<To>::kind != TypeKind::Void,
		              "Field readAs requires a native value type");
		static_assert(std::is_same_v<To, Value> ||
		                  (detail::nativeNumber<To> && detail::nativeNumber<Value>),
		              "Field readAs permits numeric conversion or the exact structural type");
		return detail::readFieldAs<To>(*this);
	}

	// An owning convenience read with explicit failure status. The getter is
	// selected once, and exact large values are constructed in final storage.
	template<class To>
	    requires std::is_same_v<To, std::remove_cvref_t<To>>
	[[nodiscard]] TELEMETRY_FORCE_INLINE FieldReadResult<To> readAsResult() const noexcept
	{
		static_assert(Type<To>::kind != TypeKind::Void,
		              "Field readAsResult requires a native value type");
		static_assert(std::is_same_v<To, Value> ||
		                  (detail::nativeNumber<To> && detail::nativeNumber<Value>),
		              "Field readAsResult permits numeric conversion or the exact structural type");
		auto selected = getter_.snapshot();
		if (!Getter::available(selected))
			return FieldReadResult<To>::failure(FieldReadStatus::Unavailable);
		if constexpr (std::is_same_v<To, Value>) {
			return FieldReadResult<To>::successFrom([&selected]() -> To {
				return Getter::invoke(selected);
			});
		} else {
			const auto converted = detail::checkedFieldNumber<To>(Getter::invoke(selected));
			if (!converted)
				return FieldReadResult<To>::failure(FieldReadStatus::ConversionFailed);
			return FieldReadResult<To>::successFrom([&converted]() -> To {
				return *converted;
			});
		}
	}

	// Complete conversion before calling the setter. Invalid numeric input
	// cannot reach application code or modify the Field through this interface.
	template<class From>
	    requires(!std::is_volatile_v<From>)
	[[nodiscard]] telemetry::WriteResult writeAs(const From& value) const noexcept
	{
		static_assert(Type<From>::kind != TypeKind::Void,
		              "Field writeAs requires a native value type");
		static_assert(std::is_same_v<From, Value> ||
		                  (detail::nativeNumber<From> && detail::nativeNumber<Value>),
		              "Field writeAs permits numeric conversion or the exact structural type");
		return detail::writeFieldAs(*this, value);
	}

private:
	template<class... Definitions>
	friend class FieldTable;
	using GetterBinding = Getter;
	using SetterBinding = Setter;
	template<class, class, class>
	friend class FieldDefinition;

	[[nodiscard]] constexpr auto startLimits() const noexcept
	{
		if constexpr (hasLimits)
			return limits_;
		else
			return limits_detail::FieldLimits<Value>{};
	}

	// With TELEMETRY_VALUE_LIMITS 0 the options have run their checks on the
	// limits they built and keep nothing: the definition is returned as it was.
	template<class Next>
	[[nodiscard]] constexpr auto withLimits(const Next& limits) const noexcept
	{
		if constexpr (TELEMETRY_VALUE_LIMITS == 0) {
			static_cast<void>(limits);
			return *this;
		} else {
			return FieldDefinition<Getter, Setter, Next>{detail::Name{name_}, getter_, setter_,
			                                             limits};
		}
	}

	const char* name_;
	Getter getter_;
	[[no_unique_address]] Setter setter_;
	[[no_unique_address]] Limits limits_;
};

template<auto Get>
    requires detail::functionPointer<decltype(Get)>
[[nodiscard]] constexpr auto field(detail::Name name) noexcept
{
	return FieldDefinition{name, detail::StaticFunction<Get>{}};
}

template<auto Get, auto Set>
    requires(detail::functionPointer<decltype(Get)> && detail::functionPointer<decltype(Set)>)
[[nodiscard]] constexpr auto field(detail::Name name) noexcept
{
	return FieldDefinition{name, detail::StaticFunction<Get>{}, detail::StaticFunction<Set>{}};
}

// Explicit owner type arguments are deliberately not accepted: deduction
// preserves the actual object's category, including braced-temporary cases.
template<auto Get, class... Explicit, class Owner>
    requires(sizeof...(Explicit) == 0 && std::is_member_function_pointer_v<decltype(Get)> &&
             detail::StableOwner<Owner>)
[[nodiscard]] constexpr auto field(detail::Name name, Owner&& owner) noexcept
{
	return FieldDefinition{name, detail::method<Get>(std::forward<Owner>(owner))};
}

template<auto Get, auto Set, class... Explicit, class Owner>
    requires(sizeof...(Explicit) == 0 && std::is_member_function_pointer_v<decltype(Get)> &&
             std::is_member_function_pointer_v<decltype(Set)> && detail::StableOwner<Owner>)
[[nodiscard]] constexpr auto field(detail::Name name, Owner&& owner) noexcept
{
	return FieldDefinition{name, detail::method<Get>(std::forward<Owner>(owner)),
	                       detail::method<Set>(std::forward<Owner>(owner))};
}

template<class... Explicit, class Getter>
    requires(sizeof...(Explicit) == 0 && detail::Bindable<Getter> &&
             !detail::VariableArgument<Getter>)
[[nodiscard]] constexpr auto field(detail::Name name, Getter&& getter) noexcept
{
	return FieldDefinition{name, detail::binding(std::forward<Getter>(getter))};
}

template<class... Explicit, class Getter, class Setter>
    requires(sizeof...(Explicit) == 0 && detail::Bindable<Getter> && detail::Bindable<Setter> &&
             !detail::VariableArgument<Getter>)
[[nodiscard]] constexpr auto field(detail::Name name, Getter&& getter, Setter&& setter) noexcept
{
	return FieldDefinition{name, detail::binding(std::forward<Getter>(getter)),
	                       detail::binding(std::forward<Setter>(setter))};
}

namespace field_detail {
// One variable Field: a borrowing (or, guarded, copying) getter, and a
// setter only for a variable that can be written.
template<class T, class Guard, class Check, class Applied>
[[nodiscard]] constexpr auto variableField(detail::Name name,
                                           detail::VariableStorage<T, Guard> storage, Check check,
                                           Applied applied) noexcept
{
	using Getter = detail::VariableGetter<T, Guard>;
	if constexpr (std::is_const_v<T>) {
		static_assert(std::is_same_v<Check, detail::NoCheck> &&
		                  std::is_same_v<Applied, detail::NoNotification>,
		              "A check or a notification needs a variable that can be written; this one is "
		              "const or passed as std::cref, so its Field is read-only");
		return FieldDefinition{name, Getter{storage}};
	} else {
		static_assert(detail::checkHook<Check, T>());
		static_assert(detail::appliedHook<Applied, T>());
		return FieldDefinition{
		    name, Getter{storage},
		    detail::VariableSetter<T, Guard, Check, Applied>{storage, check, applied}};
	}
}
} // namespace field_detail

// A Field bound straight to a variable or a struct member that outlives it.
// It reads the variable through a const reference - no getter, no copy - and
// a write assigns to it. Constness decides: a const variable, or one passed
// as std::cref, gives a read-only Field; a non-const one a writable Field.
// guarded(variable, guard) copies and assigns under the application's guard.
template<class... Explicit, class Variable>
    requires(sizeof...(Explicit) == 0 && detail::VariableArgument<Variable>)
[[nodiscard]] constexpr auto field(detail::Name name, Variable&& variable) noexcept
{
	return field_detail::variableField(name,
	                                   detail::variableStorage(std::forward<Variable>(variable)),
	                                   detail::NoCheck{}, detail::NoNotification{});
}

// The same with a check, WriteResult(const T&) noexcept, that sees a written
// value before the assignment: anything but Applied is the write's result and
// leaves the variable as it was.
template<class... Explicit, class Variable, class Check>
    requires(sizeof...(Explicit) == 0 && detail::VariableArgument<Variable> &&
             detail::Bindable<Check>)
[[nodiscard]] constexpr auto field(detail::Name name, Variable&& variable, Check&& check) noexcept
{
	return field_detail::variableField(
	    name, detail::variableStorage(std::forward<Variable>(variable)),
	    detail::binding(std::forward<Check>(check)), detail::NoNotification{});
}

// The same with a check and a notification, void(const T&) noexcept, called
// after the assignment with the value now held - to recompute what depends on
// it. nullptr as the check notifies without checking.
template<class... Explicit, class Variable, class Check, class Applied>
    requires(sizeof...(Explicit) == 0 && detail::VariableArgument<Variable> &&
             detail::Bindable<Check> && detail::Bindable<Applied>)
[[nodiscard]] constexpr auto field(detail::Name name, Variable&& variable, Check&& check,
                                   Applied&& applied) noexcept
{
	return field_detail::variableField(name,
	                                   detail::variableStorage(std::forward<Variable>(variable)),
	                                   detail::binding(std::forward<Check>(check)),
	                                   detail::binding(std::forward<Applied>(applied)));
}

template<class... Explicit, class Variable, class Applied>
    requires(sizeof...(Explicit) == 0 && detail::VariableArgument<Variable> &&
             detail::Bindable<Applied>)
[[nodiscard]] constexpr auto field(detail::Name name, Variable&& variable, std::nullptr_t,
                                   Applied&& applied) noexcept
{
	return field_detail::variableField(
	    name, detail::variableStorage(std::forward<Variable>(variable)), detail::NoCheck{},
	    detail::binding(std::forward<Applied>(applied)));
}

// A number the client may change and the device keeps within its range:
//   ts::setting<100, 5000>("BlinkPeriod", blinkPeriodMs).unit("ms")
// The range is written once, both bounds included. The client shows it, as with
// range(); besides that a write outside it is refused - InvalidValue, NaN too -
// and the variable stays as it was. For a number or an array of numbers, every
// element; guarded(variable, guard) as with field(). A fraction as a bound
// needs Clang 18, any GCC or MSVC with C++20.
template<auto Low, auto High, class... Explicit, class Variable>
    requires(sizeof...(Explicit) == 0 && detail::VariableArgument<Variable>)
[[nodiscard]] constexpr auto setting(detail::Name name, Variable&& variable) noexcept
{
	const auto storage = detail::variableStorage(std::forward<Variable>(variable));
	using T = std::remove_pointer_t<decltype(storage.variable)>;
	using Value = std::remove_const_t<T>;
	static_assert(!std::is_const_v<T>,
	              "setting() needs a variable that can be written; this one is const or passed as "
	              "std::cref: a value the client only reads is ts::field(name, variable)");
	if constexpr (field_detail::checkSettingRange<Value, Low, High>() && !std::is_const_v<T>) {
		return field_detail::variableField(name, storage,
		                                   field_detail::RangeCheck<Value, Low, High>{},
		                                   detail::NoNotification{})
		    .range(Low, High);
	}
}

namespace field_detail {
template<auto Low, auto High, class Getter, class Setter>
[[nodiscard]] constexpr auto rangedField(detail::Name name, Getter getter, Setter setter) noexcept
{
	// The Field without the range is formed first: it says what is wrong with
	// the getter or the setter in the words of field().
	using Value = typename FieldDefinition<Getter, Setter>::Value;
	if constexpr (checkSettingRange<Value, Low, High>())
		return FieldDefinition{name, getter, RangeSetter<Value, Setter, Low, High>{setter}}.range(
		    Low, High);
}
} // namespace field_detail

// The same for a value behind a getter and a setter - methods of a class,
// functions or objects with a call operator, as field() takes them:
//   ts::setting<0, 3000, &Motor::speed, &Motor::setSpeed>("Speed", motor)
// Outside the range the setter is not called, so the class is as it was; it
// need not know of the range or return anything. Inside, its answer is the
// write's, so it may refuse for reasons of its own.
template<auto Low, auto High, auto Get, auto Set>
    requires(detail::functionPointer<decltype(Get)> && detail::functionPointer<decltype(Set)>)
[[nodiscard]] constexpr auto setting(detail::Name name) noexcept
{
	return field_detail::rangedField<Low, High>(name, detail::StaticFunction<Get>{},
	                                            detail::StaticFunction<Set>{});
}

template<auto Low, auto High, auto Get, auto Set, class... Explicit, class Owner>
    requires(sizeof...(Explicit) == 0 && std::is_member_function_pointer_v<decltype(Get)> &&
             std::is_member_function_pointer_v<decltype(Set)> && detail::StableOwner<Owner>)
[[nodiscard]] constexpr auto setting(detail::Name name, Owner&& owner) noexcept
{
	return field_detail::rangedField<Low, High>(name,
	                                            detail::method<Get>(std::forward<Owner>(owner)),
	                                            detail::method<Set>(std::forward<Owner>(owner)));
}

template<auto Low, auto High, class... Explicit, class Getter, class Setter>
    requires(sizeof...(Explicit) == 0 && detail::Bindable<Getter> && detail::Bindable<Setter> &&
             !detail::VariableArgument<Getter>)
[[nodiscard]] constexpr auto setting(detail::Name name, Getter&& getter, Setter&& setter) noexcept
{
	return field_detail::rangedField<Low, High>(name, detail::binding(std::forward<Getter>(getter)),
	                                            detail::binding(std::forward<Setter>(setter)));
}

// The range is written first in every form; this one says so.
template<auto Get, auto Set, auto Low, auto High, class... Owner>
    requires(!std::is_arithmetic_v<decltype(Get)> && std::is_arithmetic_v<decltype(Low)>)
constexpr void setting(detail::Name, Owner&&...) noexcept
{
	static_assert(std::is_arithmetic_v<decltype(Get)>,
	              "setting<low, high, getter, setter>(): the range comes first");
}

// Refuse what field() cannot bind as a variable, saying why.
template<class... Explicit, class Variable>
    requires(sizeof...(Explicit) == 0 && detail::RefusedVariable<Variable>)
constexpr void field(detail::Name, Variable&&) noexcept
{
	static_assert(
	    !std::is_volatile_v<std::remove_reference_t<Variable>>,
	    "A Field cannot bind a volatile variable: read it in a getter that copies it, under the "
	    "guard it needs");
	static_assert(std::is_lvalue_reference_v<Variable>,
	              "A Field binds a variable that outlives it, not a temporary value");
}

// setting() refuses the same, with the words of field().
template<auto Low, auto High, class... Explicit, class Variable>
    requires(sizeof...(Explicit) == 0 && detail::RefusedVariable<Variable>)
constexpr void setting(detail::Name name, Variable&& variable) noexcept
{
	field(name, std::forward<Variable>(variable));
}

// Explain legacy declaration mistakes at the factory boundary. These
// overloads store nothing and can never form a usable definition.
template<class Getter, class Setter>
    requires((!detail::callable<Getter> || !detail::callable<Setter>) &&
             !(detail::VariableArgument<Getter> && detail::callable<Setter>))
constexpr void field(const char*, Getter&&, Setter&&) noexcept
{
	static_assert(
	    detail::callable<Getter> && detail::callable<Setter>,
	    "Structured field accepts name and bindings only; a range, a unit or a default is an "
	    "option after it: ts::field(name, value).range(lo, hi).unit(\"V\").defaultValue(x)");
}

} // namespace telemetry

#endif
