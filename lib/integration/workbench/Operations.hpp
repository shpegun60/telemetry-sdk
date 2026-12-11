/*
 * @file Operations.hpp
 * @brief One FieldWrite, Command or Service on the Workbench's own FIFO, beside its editors.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A host that knows the bytes it wants to write - a Field's whole value, a
 * Command's or a Service's request - submits them here instead of through the
 * Workbench's draft and request editors. Each is a mutation as a Mixed Batch
 * with a write is: refused while the Workbench writes, refreshes or executes,
 * it retires the published snapshot and drafts when accepted, and the
 * Workbench is Executing until its completion runs. The editors' own flows
 * are unchanged.
 */
#ifndef TELEMETRY_INTEGRATION_WORKBENCH_OPERATIONS_HPP
#define TELEMETRY_INTEGRATION_WORKBENCH_OPERATIONS_HPP
#pragma once

#include <integration/workbench/WorkbenchModel.hpp>

#include <optional>
#include <type_traits>
#include <utility>

namespace telemetry::integration::workbench {
namespace detail {
struct OperationAccess {
private:
	template<class W>
	[[nodiscard]] static client::Status gate(const W& owner) noexcept
	{
		const auto status = owner.readOnlyGate();
		if (status != client::Status::Ok)
			return status;
		if (owner.publishing_ || owner.completionActive_ || owner.phase_ == Phase::Writing ||
		    owner.phase_ == Phase::Refreshing || owner.phase_ == Phase::Executing)
			return client::Status::Busy;
		return client::Status::Ok;
	}

	template<class W, class F>
	struct Completion {
		W* owner;
		std::optional<F> callable;

		template<class G>
		Completion(W& value, G&& callback) noexcept : owner(&value)
		{
			static_assert(std::is_nothrow_constructible_v<F, G&&> &&
			              std::is_nothrow_move_constructible_v<F> &&
			              std::is_nothrow_destructible_v<F>);
			typename W::Publication publication{*owner};
			callable.emplace(std::forward<G>(callback));
		}

		Completion(Completion&& other) noexcept : owner(other.owner)
		{
			typename W::Publication publication{*owner};
			callable.emplace(std::move(*other.callable));
		}

		Completion(const Completion&) = delete;
		Completion& operator=(const Completion&) = delete;
		Completion& operator=(Completion&&) = delete;

		~Completion()
		{
			typename W::Publication publication{*owner};
			callable.reset();
		}

		void operator()(const dynamic::DynamicResult& result) noexcept
		{
			if (owner->phase_ == Phase::Executing)
				owner->phase_ = Phase::Idle;
			dynamic::detail::CallbackScope completion{owner->completionActive_};
			(*callable)(result);
		}
	};

public:
	template<class W>
	[[nodiscard]] static dynamic::EndpointResult bind(W& owner, client::Operation operation,
	                                                  std::uint32_t id) noexcept
	{
		const auto status = gate(owner);
		if (status != client::Status::Ok)
			return {status, {}};
		return owner.readOnlyClient().bind(operation, id);
	}

	template<class W, class F>
	[[nodiscard]] static client::Submission
	submit(W& owner, const dynamic::EndpointBinding& binding, client::Input payload, F&& callback,
	       std::uint32_t timeout) noexcept
	{
		static_assert(
		    std::is_nothrow_invocable_v<std::decay_t<F>&, const dynamic::DynamicResult&>,
		    "The callback must be noexcept: [&](const DynamicResult& result) noexcept { ... }");
		const auto status = gate(owner);
		if (status != client::Status::Ok)
			return {status, {}};
		auto& client = owner.readOnlyClient();
		if (!client.isCurrent(binding))
			return {client::Status::NotAdmitted, {}};
		const auto operation = binding.operation();
		if (operation == client::Operation::FieldRead || !timeout || timeout > client::maxTimeoutMs)
			return {client::Status::InvalidArgument, {}};
		if constexpr (std::is_pointer_v<std::remove_reference_t<F>>)
			if (!callback)
				return {client::Status::InvalidArgument, {}};
		typename W::Publication publication{owner};
		Completion<W, std::decay_t<F>> completion{owner, std::forward<F>(callback)};
		const auto submitted =
		    operation == client::Operation::FieldWrite
		        ? client.writeField(binding, payload, std::move(completion), timeout)
		    : operation == client::Operation::Command
		        ? client.command(binding, payload, std::move(completion), timeout)
		        : client.service(binding, payload, std::move(completion), timeout);
		if (submitted) {
			// Invalidate before releasing publication: a callable destructor cannot
			// observe an accepted mutation beside an editable old snapshot.
			owner.invalidateData();
			owner.phase_ = Phase::Executing;
		}
		return submitted;
	}
};
} // namespace detail

// A binding for one FieldWrite, Command or Service by its id, while the
// Workbench takes one (Busy while it writes, refreshes or executes).
template<std::size_t N, std::size_t P, std::size_t S, std::size_t C>
[[nodiscard]] dynamic::EndpointResult bindOperation(WorkbenchModel<N, P, S, C>& owner,
                                                    client::Operation operation,
                                                    std::uint32_t id) noexcept
{
	return detail::OperationAccess::bind(owner, operation, id);
}

// Submits the binding's operation with payload - a Field's whole value, or a
// Command's or a Service's request - on the Workbench's FIFO. The payload is
// copied before this returns; the result borrows only during the callback.
//   workbench::submitOperation(owner, binding, bytes, [](const DynamicResult& r) noexcept { ... });
template<std::size_t N, std::size_t P, std::size_t S, std::size_t C, class F>
[[nodiscard]] client::Submission
submitOperation(WorkbenchModel<N, P, S, C>& owner, const dynamic::EndpointBinding& binding,
                client::Input payload, F&& callback, std::uint32_t timeoutMs = 30000) noexcept
{
	return detail::OperationAccess::submit(owner, binding, payload, std::forward<F>(callback),
	                                       timeoutMs);
}
} // namespace telemetry::integration::workbench

#endif // TELEMETRY_INTEGRATION_WORKBENCH_OPERATIONS_HPP
