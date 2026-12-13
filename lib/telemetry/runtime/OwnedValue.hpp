/*
 * @file OwnedValue.hpp
 * @brief A value kept after the callback it came in: its bytes inline, read with its schema.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * A DynamicValueView borrows the reply it reads, so it is gone when the
 * callback returns. OwnedValue copies the bytes of a view - a whole value or a
 * part of one - into storage of its own, up to Bytes, with the schema and type
 * it reads with, and gives a view over that copy later:
 *
 *   telemetry::runtime::OwnedValue<64> kept;
 *   ... in the callback:  (void)kept.assign(result.value);
 *   ... later:            if (const auto view = kept.view()) use(view.value);
 *
 * No heap: the bytes live in the object, so it copies with them. A view of it
 * borrows it, and is Stale once the schema it came with is replaced, as any
 * view of that schema is.
 */
#ifndef TELEMETRY_RUNTIME_OWNED_VALUE_HPP
#define TELEMETRY_RUNTIME_OWNED_VALUE_HPP
#pragma once

#include "DynamicValueView.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace telemetry::runtime {

// Public methods: assign, of, clear, empty, typeId, bytes, view.
template<std::size_t Bytes = 512>
class OwnedValue {
public:
	OwnedValue() noexcept = default;

	// Copies view's bytes, its schema and its type. Not Ok - and empty - when
	// the view is stale or invalid (its own status), or its bytes do not fit
	// (Capacity).
	[[nodiscard]] Status assign(const DynamicValueView& view) noexcept
	{
		clear();
		const auto bytes = view.bytes();
		if (!bytes)
			return bytes.status;
		if (bytes.value.size() > Bytes)
			return Status::Capacity;
		std::copy(bytes.value.begin(), bytes.value.end(), bytes_.begin());
		size_ = bytes.value.size();
		schema_ = view.schema();
		type_ = view.typeId();
		return Status::Ok;
	}

	[[nodiscard]] static Result<OwnedValue> of(const DynamicValueView& view) noexcept
	{
		OwnedValue kept;
		const auto status = kept.assign(view);
		return {status, status == Status::Ok ? kept : OwnedValue{}};
	}

	void clear() noexcept
	{
		schema_ = {};
		size_ = 0;
		type_ = 0;
	}

	[[nodiscard]] bool empty() const noexcept
	{
		return size_ == 0 && type_ == 0;
	}

	[[nodiscard]] TypeId typeId() const noexcept
	{
		return type_;
	}

	// The copied bytes, canonical as the wire carried them.
	[[nodiscard]] Input bytes() const noexcept
	{
		return Input{bytes_}.first(size_);
	}

	// A view over the copy, checked again; Stale once its schema is replaced,
	// TypeNotFound while nothing is kept. It borrows this object.
	[[nodiscard]] Result<DynamicValueView> view() const noexcept
	{
		if (empty())
			return {Status::TypeNotFound, {}};
		return DynamicValueView::create(schema_, type_, bytes());
	}

private:
	RuntimeSchema schema_{};
	std::array<std::byte, Bytes> bytes_{};
	std::size_t size_ = 0;
	TypeId type_ = 0;
};

} // namespace telemetry::runtime

#endif // TELEMETRY_RUNTIME_OWNED_VALUE_HPP
