/*
 * @file WireTypes.hpp
 * @brief Structural wire kinds and fixed format limits without native reflection.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_TYPE_WIRE_TYPES_HPP
#define TELEMETRY_TYPE_WIRE_TYPES_HPP
#pragma once

#include <cstdint>
#include <type_traits>

namespace telemetry {

using TypeId = std::uint32_t;

// A missing request/response has no object and consumes no wire bytes.
using Void = void;

enum class TypeKind : std::uint8_t {
	Void = 0,
	Scalar = 1,
	Enum = 2,
	Struct = 3,
	Array = 4
};

enum class ScalarCode : std::uint8_t {
	Bool = 1,
	U8,
	S8,
	U16,
	S16,
	U32,
	S32,
	U64,
	S64,
	F32,
	F64
};

// Bytes one scalar takes on the wire; 0 for a value that is no ScalarCode.
// What an invalid code means is each caller's own rule, so each states it.
[[nodiscard]] constexpr std::uint32_t scalarBytes(ScalarCode code) noexcept
{
	switch (code) {
		case ScalarCode::Bool:
		case ScalarCode::U8:
		case ScalarCode::S8:
			return 1;
		case ScalarCode::U16:
		case ScalarCode::S16:
			return 2;
		case ScalarCode::U32:
		case ScalarCode::S32:
		case ScalarCode::F32:
			return 4;
		case ScalarCode::U64:
		case ScalarCode::S64:
		case ScalarCode::F64:
			return 8;
	}
	return 0;
}

// True for the signed integers; false for everything else, an invalid code too.
[[nodiscard]] constexpr bool isSigned(ScalarCode code) noexcept
{
	return code == ScalarCode::S8 || code == ScalarCode::S16 || code == ScalarCode::S32 ||
	       code == ScalarCode::S64;
}

// Calls f(std::type_identity<T>{}) with the C++ type of a valid code (bool,
// the sized integers, float, double) and returns its result; an invalid code
// returns onInvalid(). The two must agree on a return type.
template<class F, class Invalid>
constexpr decltype(auto) visitScalar(ScalarCode code, F&& f, Invalid&& onInvalid)
{
	switch (code) {
		case ScalarCode::Bool:
			return f(std::type_identity<bool>{});
		case ScalarCode::U8:
			return f(std::type_identity<std::uint8_t>{});
		case ScalarCode::S8:
			return f(std::type_identity<std::int8_t>{});
		case ScalarCode::U16:
			return f(std::type_identity<std::uint16_t>{});
		case ScalarCode::S16:
			return f(std::type_identity<std::int16_t>{});
		case ScalarCode::U32:
			return f(std::type_identity<std::uint32_t>{});
		case ScalarCode::S32:
			return f(std::type_identity<std::int32_t>{});
		case ScalarCode::U64:
			return f(std::type_identity<std::uint64_t>{});
		case ScalarCode::S64:
			return f(std::type_identity<std::int64_t>{});
		case ScalarCode::F32:
			return f(std::type_identity<float>{});
		case ScalarCode::F64:
			return f(std::type_identity<double>{});
	}
	return onInvalid();
}

// Fixed structural ceilings bound compile-time metadata and expanded value
// traversal. They are format/library limits, not application parameter ranges
// or a promise about the total runtime stack of user callbacks.
struct Limits {
	static constexpr std::uint32_t maxTypeDepth = 32;
	static constexpr std::uint32_t maxTypeCount = 4096;
	static constexpr std::uint32_t maxStructMembers = 256;
	static constexpr std::uint32_t maxArrayElements = 65536;
	static constexpr std::uint32_t maxDescriptorBytes = 4194304;
	static constexpr std::uint32_t maxStringBytes = 4096;
	static constexpr std::uint32_t maxEnumEntriesTotal = 65536;
	static constexpr std::uint32_t maxCatalogCountTotal = 65536;
	static constexpr std::uint32_t maxEndpointCountTotal = 65536;
	static constexpr std::uint32_t maxValueWireBytes = 1048576;
	static constexpr std::uint32_t maxExpandedValueNodes = 262144;
	// Group-tree ceilings (descriptor v3.1). A producer is strict so that new
	// devices stay tidy; hosts read with ParseLimits' lenient 255/4096/4096.
	// maxGroupDepth counts levels: depths 0..maxGroupDepth-1. maxNameBytes
	// bounds one group, endpoint or member name in a tree and one part of a
	// type name; maxPathBytes bounds group/.../endpoint and a whole type name.
	static constexpr std::uint32_t maxGroupDepth = 8;
	static constexpr std::uint32_t maxNameBytes = 64;
	static constexpr std::uint32_t maxPathBytes = 256;
};

} // namespace telemetry
#endif // TELEMETRY_TYPE_WIRE_TYPES_HPP
