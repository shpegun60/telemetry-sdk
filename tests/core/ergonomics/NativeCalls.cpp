/*
 * @file NativeCalls.cpp
 * @brief Runtime native selection, endpoint statuses and direct result lifetime.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */

#include <telemetry/Telemetry.hpp>
#include <telemetry/model/Model.hpp>
#include <telemetry/result/NativeCallResult.hpp>
#include <array>
#include <cassert>
#include <cstdio>
#include <memory>
#include <type_traits>

namespace ts = telemetry;

namespace {
unsigned checks = 0;
#define CHECK(condition)                                                                           \
	do {                                                                                           \
		++checks;                                                                                  \
		assert((condition));                                                                       \
	} while (false)

struct Request {
	std::uint32_t value;
};

struct Other {
	std::uint32_t value;
};

struct Reply {
	std::uint32_t value;
};

struct Big {
	std::array<std::uint32_t, 1024> values;
};

unsigned calls = 0;
Reply borrowed{17};

ts::CommandResult configure(const Request& request) noexcept
{
	++calls;
	return request.value == 0 ? ts::CommandResult::Busy : ts::CommandResult::Executed;
}

ts::CommandResult reset() noexcept
{
	++calls;
	return ts::CommandResult::Accepted;
}

ts::ServiceResult<Reply> query(const Request& request) noexcept
{
	++calls;
	if (request.value == 0)
		return ts::ServiceResult<Reply>::failure(ts::ServiceStatus::Busy);
	return ts::ServiceResult<Reply>::success({request.value});
}

const Reply& borrow(const Request&) noexcept
{
	++calls;
	return borrowed;
}

void notify() noexcept
{
	++calls;
}

ts::ServiceResult<Big> large(const Request& request) noexcept
{
	++calls;
	return ts::ServiceResult<Big>::successFrom([&]() noexcept -> Big {
		return Big{{request.value}};
	});
}

ts::FunctionSlot<ts::CommandResult(const Request&) noexcept> commandSlot;
ts::FunctionSlot<ts::ServiceResult<Reply>(const Request&) noexcept> serviceSlot;
const ts::CommandTable commands{ts::command<&configure>("Configure"), ts::command<&reset>("Reset"),
                                ts::command("Slot", commandSlot)};
const ts::ServiceTable services{ts::service<&query>("Query"), ts::service<&borrow>("Borrow"),
                                ts::service<&notify>("Notify"), ts::service<&large>("Large"),
                                ts::service("Slot", serviceSlot)};
const ts::detail::CommandCatalogTable commandCatalog{ts::detail::tableGroup("Control", commands)};

// Commands that return nothing (API-2 (13)): one that ran answers Executed.
void clearLog() noexcept
{
	++calls;
}

void apply(const Request& request) noexcept
{
	calls += request.value;
}

struct Counters {
	unsigned resets = 0;

	void reset() noexcept
	{
		++resets;
	}
};

Counters counters;
ts::FunctionSlot<void() noexcept> voidSlot;
const ts::CommandTable voidCommands{
    ts::command<&clearLog>("ClearLog"), ts::command<&apply>("Apply"),
    ts::command<&Counters::reset>("ResetCounters", counters), ts::command("Slot", voidSlot)};
const ts::detail::ServiceCatalogTable serviceCatalog{ts::detail::tableGroup("Control", services)};

// A factory result with deleted copy/move makes guaranteed direct construction
// observable independently of optimizer choices for a trivially copyable DTO.
struct Immobile {
	static inline unsigned constructions = 0, destructions = 0;
	const Immobile* self = this;

	Immobile() noexcept
	{
		++constructions;
	}

	Immobile(const Immobile&) = delete;
	Immobile(Immobile&&) = delete;

	~Immobile() noexcept
	{
		++destructions;
	}
};
} // namespace

int main()
{
	using Owned = ts::ServiceResult<Reply>;
	using Borrowed = ts::BorrowedServiceResult<Reply>;
	static_assert(std::is_trivially_copyable_v<ts::NativeCallResult<ts::CommandResult>>);
	static_assert(sizeof(ts::NativeCallResult<ts::CommandResult>) <= 4);
	static_assert(std::same_as<decltype(commands.callRaw(0, Request{})),
	                           ts::NativeCallResult<ts::CommandResult>>);
	static_assert(
	    std::same_as<decltype(services.callRaw<Owned>(0, Request{})), ts::NativeCallResult<Owned>>);
	auto command = commands.callRaw(0, Request{1});
	CHECK(command.status() == ts::NativeCallStatus::Ok);
	CHECK(command.hasValue() && command.value() == ts::CommandResult::Executed);
	CHECK(commands.callRaw(0, Request{0}).value() == ts::CommandResult::Busy);
	CHECK(commands.callRaw(1).value() == ts::CommandResult::Accepted);
	const auto before = calls;
	CHECK(commands.callRaw(0).status() == ts::NativeCallStatus::SignatureMismatch);
	CHECK(commands.callRaw(1, Request{1}).status() == ts::NativeCallStatus::SignatureMismatch);
	CHECK(commands.callRaw(0, Other{1}).status() == ts::NativeCallStatus::SignatureMismatch);
	CHECK(commands.callRaw(-1, Request{1}).status() == ts::NativeCallStatus::NotFound);
	CHECK(commands.callRaw(std::uint64_t{1} << 32, Request{1}).status() ==
	      ts::NativeCallStatus::NotFound);
	CHECK(calls == before);
	CHECK(commandCatalog.callRaw(0, Request{3}).value() == ts::CommandResult::Executed);
	CHECK(commandCatalog.callRaw(1).value() == ts::CommandResult::Accepted);
	CHECK(commandCatalog.callRaw(0xffff, Request{}).status() == ts::NativeCallStatus::NotFound);
	CHECK(commandCatalog.callRaw(0x10000, Request{}).status() == ts::NativeCallStatus::NotFound);
	CHECK(commandCatalog.callRaw(std::uint64_t{1} << 32, Request{}).status() ==
	      ts::NativeCallStatus::NotFound);
	CHECK(commands.callRaw(2, Request{}).value() == ts::CommandResult::Unavailable);
	commandSlot.bind(&configure);
	CHECK(commands.callRaw(2, Request{1}).value() == ts::CommandResult::Executed);
	commandSlot.reset();
	CHECK(commands.callRaw(2, Request{}).value() == ts::CommandResult::Unavailable);
	// A void Command answers Executed once it ran, whatever it is bound to;
	// one with nothing bound is Unavailable and runs nothing.
	const auto beforeVoid = calls;
	CHECK(voidCommands.callRaw(0).value() == ts::CommandResult::Executed &&
	      calls == beforeVoid + 1);
	CHECK(voidCommands.callRaw(1, Request{5}).value() == ts::CommandResult::Executed &&
	      calls == beforeVoid + 6);
	CHECK(voidCommands.callRaw(2).value() == ts::CommandResult::Executed && counters.resets == 1);
	CHECK(voidCommands.callRaw(3).value() == ts::CommandResult::Unavailable &&
	      calls == beforeVoid + 6);
	voidSlot.bind(&clearLog);
	CHECK(voidCommands.callRaw(3).value() == ts::CommandResult::Executed &&
	      calls == beforeVoid + 7);
	voidSlot.reset();
	CHECK(voidCommands.callRaw(1).status() == ts::NativeCallStatus::SignatureMismatch &&
	      calls == beforeVoid + 7);
	auto reply = services.callRaw<Owned>(0, Request{29});
	CHECK(reply.status() == ts::NativeCallStatus::Ok && reply.value().hasValue());
	CHECK(reply.value().value().value == 29);
	auto refused = services.callRaw<Owned>(0, Request{});
	CHECK(refused.hasValue() && !refused.value().hasValue());
	CHECK(refused.value().status() == ts::ServiceStatus::Busy);
	const auto serviceBefore = calls;
	CHECK(services.callRaw<Owned>(0).status() == ts::NativeCallStatus::SignatureMismatch);
	CHECK(services.callRaw<Borrowed>(0, Request{1}).status() ==
	      ts::NativeCallStatus::SignatureMismatch);
	CHECK(services.callRaw<Owned>(1, Request{1}).status() ==
	      ts::NativeCallStatus::SignatureMismatch);
	CHECK(services.callRaw<Owned>(0, Other{}).status() == ts::NativeCallStatus::SignatureMismatch);
	CHECK(services.callRaw<Owned>(-1, Request{}).status() == ts::NativeCallStatus::NotFound);
	CHECK(services.callRaw<Owned>(std::uint64_t{1} << 32, Request{}).status() ==
	      ts::NativeCallStatus::NotFound);
	CHECK(calls == serviceBefore);
	auto view = serviceCatalog.callRaw<Borrowed>(1, Request{});
	CHECK(view.hasValue() && view.value().valueOrNull() == &borrowed);
	borrowed.value = 31;
	CHECK(view.value().value().value == 31);
	CHECK(services.callRaw<ts::ServiceResult<void>>(2).value().hasValue());
	auto big = serviceCatalog.callRaw<ts::ServiceResult<Big>>(3, Request{91});
	CHECK(big.hasValue() && big.value().value().values[0] == 91);
	CHECK(big.value().value().values[1023] == 0);
	CHECK(services.callRaw<Owned>(4, Request{}).value().status() == ts::ServiceStatus::Unavailable);
	serviceSlot.bind(&query);
	CHECK(serviceCatalog.callRaw<Owned>(4, Request{53}).value().value().value == 53);
	serviceSlot.reset();
	CHECK(serviceCatalog.callRaw<Owned>(4, Request{}).value().status() ==
	      ts::ServiceStatus::Unavailable);
	CHECK(serviceCatalog.callRaw<Owned>(0xffff, Request{}).status() ==
	      ts::NativeCallStatus::NotFound);
	CHECK(serviceCatalog.callRaw<Owned>(0x10000, Request{}).status() ==
	      ts::NativeCallStatus::NotFound);
	CHECK(serviceCatalog.callRaw<Owned>(std::uint64_t{1} << 32, Request{}).status() ==
	      ts::NativeCallStatus::NotFound);
	const ts::CommandTable<> emptyCommands{};
	const ts::ServiceTable<> emptyServices{};
	const ts::detail::CommandCatalogTable<> emptyCommandCatalog{};
	const ts::detail::ServiceCatalogTable<> emptyServiceCatalog{};
	CHECK(emptyCommands.callRaw(0).status() == ts::NativeCallStatus::NotFound);
	CHECK(emptyServices.callRaw<Owned>(0).status() == ts::NativeCallStatus::NotFound);
	CHECK(emptyCommandCatalog.callRaw(0).status() == ts::NativeCallStatus::NotFound);
	CHECK(emptyServiceCatalog.callRaw<Owned>(0).status() == ts::NativeCallStatus::NotFound);
	{
		auto final = ts::NativeCallResult<Immobile>::successFrom([]() noexcept {
			return Immobile{};
		});
		CHECK(final.hasValue() && final.value().self == &final.value());
		CHECK(Immobile::constructions == 1 && Immobile::destructions == 0);
	}
	CHECK(Immobile::destructions == 1);
	using Small = ts::NativeCallResult<Owned>;
	auto copy = reply;
	CHECK(copy.value().value().value == 29);
	copy = Small::failure(ts::NativeCallStatus::NotFound);
	CHECK(!copy.hasValue() && copy.valueOrNull() == nullptr);
	copy = reply;
	CHECK(copy.hasValue() && copy.value().value().value == 29);
	auto* sameCopy = &copy;
	copy = *sameCopy;
	CHECK(copy.hasValue());
	auto moved = std::move(copy);
	CHECK(moved.value().value().value == 29);
	auto* sameMoved = &moved;
	moved = std::move(*sameMoved);
	CHECK(moved.hasValue());
	std::printf("NativeCalls: %u checks passed\n", checks);
}
