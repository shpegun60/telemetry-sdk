/*
 * @file Map.hpp
 * @brief A Modbus map of a Model, decided at compile time: one run of addresses per Field.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 *
 * Declared in its own header beside the composition file; the branch files and
 * the Model are never touched (doc/ModbusMap.md):
 *
 *   namespace mb = telemetry::modbus;
 *   inline constexpr auto modbusMap = mb::map<model>(); // everything, automatic addresses
 *   inline constexpr auto pinned = mb::map<model>(
 *       mb::only("power/metrology"),                     // scope; the default is everything
 *       mb::pin("power/metrology/Voltage", 0x3000),      // a whole Field keeps this address
 *       mb::scaled("power/metrology/Current", 0.01, mb::UInt16), // registers carry round(value / 0.01)
 *       mb::wordOrder(mb::LowWordFirst), mb::unit(1));
 *
 * A writable Field lands in holding registers, a read-only one in input
 * registers; a bool Field (a scalar bool, not one inside a struct or an array)
 * in coils or discrete inputs. A struct or an array is one contiguous block in
 * its Field's table: its values one after another, members in declaration
 * order, nested structs depth-first, a bool inside it one register. A u8 to
 * u16 (and s8 to s16, a bool, an enum of that width) takes one register, a
 * 32-bit value two, a 64-bit value four. Pins come first; every other Field
 * follows in the Model's order (groups depth-first, Fields in declaration
 * order), each table counting up after its highest pinned address. The result
 * is a sorted constant table of runs in flash - one per Field - found by a
 * binary search, with no RAM and no heap. Nothing here is in the descriptor.
 *
 * Refused at compile time: a path that names nothing, a pin or a scale on a
 * member rather than a whole Field, pins that overlap, a map past address
 * 65535, a scale on a value that is not a number, an option written twice.
 *
 * The optional lock (doc/ModbusMap.md, "The lock"): a project that keeps
 * telemetry_modbus_lock.hpp on its include path, as it keeps
 * telemetry_config.hpp, freezes its layout. A Field the lock names in the
 * same table with the same width keeps the lock's address; every line of the
 * lock, matched or not, retired or not, keeps its addresses from the
 * automatic layout, so new values go after the last one and a removed path
 * leaves a hole. Pins win over the lock. mb::lock(entries) gives a map its
 * own lock, mb::noLock() none; tools/modbus_map/modbus_map.py records it.
 */
#ifndef TELEMETRY_MODBUS_MAP_HPP
#define TELEMETRY_MODBUS_MAP_HPP
#pragma once

#include <telemetry/Config.hpp>
#include <telemetry/core/Id.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <telemetry/model/Model.hpp>
#include <telemetry/model/TreePath.hpp>
#include <telemetry/type/Descriptor.hpp>
#include <telemetry/type/WireTypes.hpp>
#include <algorithm>
#include <bit>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <type_traits>

namespace telemetry::modbus {

// TELEMETRY_MODBUS (Config.hpp): 0 makes every map empty, the Server a stub
// and DeviceServer list no modbus.bin; an application skips port 502.
inline constexpr bool enabled = TELEMETRY_MODBUS != 0;

// The four tables of the Modbus data model, numbered as modbus.bin numbers them.
enum class Table : std::uint8_t {
	Coil = 1,
	DiscreteInput = 2,
	Input = 3,
	Holding = 4
};

// The order of the 16-bit words of a 32- or 64-bit value in its registers.
enum class WordOrder : std::uint8_t {
	HighWordFirst = 0,
	LowWordFirst = 1
};
inline constexpr WordOrder HighWordFirst = WordOrder::HighWordFirst;
inline constexpr WordOrder LowWordFirst = WordOrder::LowWordFirst;

// What the registers of a scaled value carry: round(value / scale) in this type.
enum class Served : std::uint8_t {
	Int16 = static_cast<std::uint8_t>(ScalarCode::S16),
	UInt16 = static_cast<std::uint8_t>(ScalarCode::U16),
	Int32 = static_cast<std::uint8_t>(ScalarCode::S32),
	UInt32 = static_cast<std::uint8_t>(ScalarCode::U32)
};
inline constexpr Served Int16 = Served::Int16;
inline constexpr Served UInt16 = Served::UInt16;
inline constexpr Served Int32 = Served::Int32;
inline constexpr Served UInt32 = Served::UInt32;

// Where a run's address came from.
enum class Origin : std::uint8_t {
	Automatic = 0,
	Lock = 1,
	Pin = 2
};

// One line of the lock, telemetry_modbus_lock.hpp: where a Field's values were
// served when modbus_map.py recorded the build, its first address and its
// width in registers (in bits in a coil or discrete-input table). A retired
// line names a path no longer served; its addresses stay a hole.
struct LockEntry {
	std::string_view path{};
	Table table = Table::Holding;
	std::uint32_t address = 0;
	std::uint32_t count = 0;
	bool retired = false;
};

// The names a lock is written in: {"adc/Gain", mb::Holding, 0x0010, 2, mb::retired}.
inline constexpr Table Coil = Table::Coil;
inline constexpr Table DiscreteInput = Table::DiscreteInput;
inline constexpr Table Input = Table::Input;
inline constexpr Table Holding = Table::Holding;
inline constexpr bool retired = true;
} // namespace telemetry::modbus

// The project's lock, when it keeps one beside telemetry_config.hpp:
// `inline constexpr telemetry::modbus::LockEntry telemetryModbusLock[] = {...};`.
#if __has_include(<telemetry_modbus_lock.hpp>)
#include <telemetry_modbus_lock.hpp>
#define TELEMETRY_MODBUS_PROJECT_LOCK 1
#endif

namespace telemetry::modbus {
namespace detail {
#if defined(TELEMETRY_MODBUS_PROJECT_LOCK)
inline constexpr std::span<const LockEntry> projectLock{::telemetryModbusLock};
#else
inline constexpr std::span<const LockEntry> projectLock{};
#endif
} // namespace detail

// One Field's values in one table at consecutive addresses, 24 bytes. count
// is in registers, or in bits in a coil or discrete-input table. served is
// the scalar the registers carry for a scaled Field, and 0 for one that is
// not: then every value is served in its own scalar. The Field's type is the
// Model's (ModelView::fieldTypeId(id)).
struct Run {
	double scale = 1.0;
	std::uint32_t count = 0;
	PackedId id = 0;
	std::uint16_t address = 0;
	Table table = Table::Holding;
	std::uint8_t access = 1; // 1 read, 3 read and write
	Origin origin = Origin::Automatic;
	std::uint8_t served = 0;

	[[nodiscard]] constexpr bool writable() const noexcept
	{
		return access == 3;
	}

	[[nodiscard]] constexpr std::uint32_t end() const noexcept
	{
		return std::uint32_t{address} + count;
	}

	[[nodiscard]] constexpr bool scaled() const noexcept
	{
		return served != 0;
	}
};

static_assert(sizeof(Run) <= 24, "A run stays 24 bytes in flash");

// Registers one served scalar takes: 1, 2 or 4.
[[nodiscard]] constexpr std::uint32_t scalarRegisters(ScalarCode code) noexcept
{
	switch (code) {
		case ScalarCode::U32:
		case ScalarCode::S32:
		case ScalarCode::F32:
			return 2;
		case ScalarCode::U64:
		case ScalarCode::S64:
		case ScalarCode::F64:
			return 4;
		default:
			return 1;
	}
}

// Registers a value of a type takes when laid out for Modbus, a bool one
// register (inside a struct or an array); 0 for an unknown type or Void.
[[nodiscard]] constexpr std::uint64_t typeRegisters(TypeRegistryView types, TypeId id,
                                                    unsigned depth = 0) noexcept
{
	// By index, never find(): GCC's null-check modes cannot fold a comparison
	// of the registry's static storage with nullptr.
	if (id >= types.count || depth > 64)
		return 0;
	const auto& type = types.data[id];
	switch (type.kind) {
		case TypeKind::Scalar:
			return scalarRegisters(type.scalarCode);
		case TypeKind::Enum:
			return typeRegisters(types, type.relatedTypeId, depth + 1);
		case TypeKind::Array:
			return std::uint64_t{type.elementCount} *
			       typeRegisters(types, type.relatedTypeId, depth + 1);
		case TypeKind::Struct: {
			std::uint64_t sum = 0;
			for (std::uint32_t i = 0; i < type.memberCount; ++i)
				sum += typeRegisters(types, type.memberData[i].typeId, depth + 1);
			return sum;
		}
		default:
			return 0;
	}
}

// Values a value of a type holds when laid out for Modbus: one per scalar or
// enum; 0 for an unknown type or Void.
[[nodiscard]] constexpr std::uint64_t typeValues(TypeRegistryView types, TypeId id,
                                                 unsigned depth = 0) noexcept
{
	if (id >= types.count || depth > 64)
		return 0;
	const auto& type = types.data[id];
	switch (type.kind) {
		case TypeKind::Scalar:
			return 1;
		case TypeKind::Enum:
			return typeValues(types, type.relatedTypeId, depth + 1);
		case TypeKind::Array:
			return std::uint64_t{type.elementCount} *
			       typeValues(types, type.relatedTypeId, depth + 1);
		case TypeKind::Struct: {
			std::uint64_t sum = 0;
			for (std::uint32_t i = 0; i < type.memberCount; ++i)
				sum += typeValues(types, type.memberData[i].typeId, depth + 1);
			return sum;
		}
		default:
			return 0;
	}
}

namespace detail {
inline constexpr TypeId noEnum = 0xffffffffu;

// One value inside a Field's canonical wire value: where its bytes start, its
// scalar (an enum's underlying one), and its registers within the Field's run.
struct Leaf {
	std::uint32_t byteOffset = 0;
	std::uint32_t firstRegister = 0;
	ScalarCode code = ScalarCode::U16;
	std::uint32_t registers = 1;
	TypeId enumType = noEnum; // the enum whose code this is
	// The innermost struct member holding the value, whose range (VL-1)
	// applies to it; noEnum when the value is the Field's own.
	TypeId owner = noEnum;
	std::uint32_t member = 0;
};

// A range the device declares (VL-1), as the server holds a written value to
// it: a struct member's (owner, member) or a Field's own (field), its bounds'
// bits in the value's scalar.
struct RangeEntry {
	std::uint64_t low = 0, high = 0;
	PackedId field = 0;
	TypeId owner = noEnum;
	std::uint32_t member = 0;
	ScalarCode code = ScalarCode::U8;
};

constexpr std::uint32_t scalarSize(ScalarCode code) noexcept
{
	switch (code) {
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
		default:
			return 1;
	}
}

constexpr std::uint64_t areaBits(std::span<const std::byte> area, std::size_t at,
                                 std::uint32_t size) noexcept
{
	std::uint64_t bits = 0;
	for (std::uint32_t i = 0; i < size && at + i < area.size(); ++i)
		bits |= std::uint64_t(std::to_integer<std::uint8_t>(area[at + i])) << (8 * i);
	return bits;
}

// The value of the Range attribute in an attribute area, or an empty span.
constexpr std::span<const std::byte> rangeValue(std::span<const std::byte> area) noexcept
{
	for (std::size_t at = 0; at + 5 <= area.size();) {
		const auto tag = std::to_integer<std::uint8_t>(area[at]);
		const auto length = static_cast<std::size_t>(areaBits(area, at + 1, 4));
		if (at + 5 + length > area.size())
			return {};
		if (tag == telemetry::descriptor::rangeTag)
			return area.subspan(at + 5, length);
		at += 5 + length;
	}
	return {};
}

// The scalar a value of a type is held in: a number's own, an array's element's.
constexpr ScalarCode numberOf(TypeRegistryView types, TypeId id) noexcept
{
	if (id >= types.count)
		return ScalarCode::U8;
	const auto& type = types.data[id];
	if (type.kind == TypeKind::Array && type.relatedTypeId < types.count)
		return types.data[type.relatedTypeId].scalarCode;
	return type.scalarCode;
}

// Every range a Model declares, members' and Fields', at compile time.
template<const auto& model>
struct Ranges {
	using M = std::remove_cvref_t<decltype(model)>;

	template<class Visit>
	static consteval void each(Visit&& visit)
	{
		if constexpr (TELEMETRY_VALUE_LIMITS != 0) {
			constexpr ModelView view = model.view();
			const auto areas = M::Registry::typeAttributes();
			for (TypeId t = 0; t < view.types.count && t < areas.size(); ++t) {
				const auto& type = view.types.data[t];
				const auto value = rangeValue(areas[t]);
				if (type.kind != TypeKind::Struct || value.empty())
					continue;
				const std::size_t bitmap = (type.memberCount + 7) / 8;
				std::size_t at = bitmap;
				for (std::uint32_t i = 0; i < type.memberCount; ++i) {
					if (((std::to_integer<unsigned>(value[i / 8]) >> (i % 8)) & 1u) == 0)
						continue;
					const auto code = numberOf(view.types, type.memberData[i].typeId);
					const auto size = scalarSize(code);
					visit(RangeEntry{areaBits(value, at, size), areaBits(value, at + size, size), 0,
					                 t, i, code});
					at += 2 * size;
				}
			}
			std::uint32_t ordinal = 0;
			model.fields().forEach([&](std::string_view, const auto& definition) {
				// The view made here, not captured: GCC checks a captured
				// constant's initializer against the Model's private members.
				const ModelView view = model.view();
				std::uint32_t group = 0, entry = ordinal;
				while (group < view.fields.count() && entry >= view.fields.catalogs()[group].count)
					entry -= view.fields.catalogs()[group++].count;
				++ordinal;
				const auto value = rangeValue(definition.limitArea());
				if (value.empty() || group >= view.fields.count())
					return;
				const auto code = numberOf(view.types, view.fieldTypes[group].entries[entry]);
				const auto size = scalarSize(code);
				visit(RangeEntry{areaBits(value, 0, size), areaBits(value, size, size),
				                 telemetry::detail::makeId(static_cast<GroupId>(group),
				                                           static_cast<EntryOffset>(entry)),
				                 noEnum, 0, code});
			});
		}
	}

	static consteval std::size_t count()
	{
		std::size_t total = 0;
		each([&](const RangeEntry&) {
			++total;
		});
		return total;
	}

	static constexpr std::size_t size = count();

	static consteval std::array<RangeEntry, size == 0 ? 1 : size> build()
	{
		std::array<RangeEntry, size == 0 ? 1 : size> out{};
		std::size_t at = 0;
		each([&](const RangeEntry& range) {
			out[at++] = range;
		});
		return out;
	}

	static constexpr auto table = build();
};

// The value-th value of a type, by the Modbus order, from the per-type
// register and value counts.
template<class Counts>
constexpr Leaf leafAt(TypeRegistryView types, const Counts& registersOf, const Counts& valuesOf,
                      TypeId id, std::uint32_t value, unsigned depth = 0) noexcept
{
	if (id >= types.count || depth > 64)
		return {};
	const auto& type = types.data[id];
	switch (type.kind) {
		case TypeKind::Scalar:
			return {0, 0, type.scalarCode, scalarRegisters(type.scalarCode)};
		case TypeKind::Enum: {
			auto leaf = leafAt(types, registersOf, valuesOf, type.relatedTypeId, value, depth + 1);
			leaf.enumType = id;
			return leaf;
		}
		case TypeKind::Array: {
			const auto element = type.relatedTypeId;
			const auto per = valuesOf[element];
			if (per == 0)
				return {};
			const auto index = value / per;
			auto leaf =
			    leafAt(types, registersOf, valuesOf, element, value - index * per, depth + 1);
			leaf.byteOffset += index * types.data[element].wireBytes;
			leaf.firstRegister += index * registersOf[element];
			return leaf;
		}
		case TypeKind::Struct: {
			std::uint32_t values = 0, registers = 0, bytes = 0;
			for (std::uint32_t i = 0; i < type.memberCount; ++i) {
				const auto member = type.memberData[i].typeId;
				if (value < values + valuesOf[member]) {
					auto leaf =
					    leafAt(types, registersOf, valuesOf, member, value - values, depth + 1);
					leaf.byteOffset += bytes;
					leaf.firstRegister += registers;
					if (leaf.owner == noEnum) {
						leaf.owner = id;
						leaf.member = i;
					}
					return leaf;
				}
				values += valuesOf[member];
				registers += registersOf[member];
				bytes += types.data[member].wireBytes;
			}
			return {};
		}
		default:
			return {};
	}
}

// The value-th value of a run: a bit, a scaled element, or a value of the
// Field's type.
template<class Counts>
constexpr Leaf runLeaf(TypeRegistryView types, const Counts& registersOf, const Counts& valuesOf,
                       const Run& run, TypeId field, std::uint32_t value) noexcept
{
	if (run.table == Table::Coil || run.table == Table::DiscreteInput)
		return {0, 0, ScalarCode::Bool, 1};
	if (run.scaled()) {
		const auto& type = types.data[field];
		const bool array = type.kind == TypeKind::Array;
		const auto& element = array ? types.data[type.relatedTypeId] : type;
		const auto per = scalarRegisters(static_cast<ScalarCode>(run.served));
		return {value * element.wireBytes, value * per, element.scalarCode, per};
	}
	return leafAt(types, registersOf, valuesOf, field, value);
}

// Values a run holds: one bit, the scaled elements, or its type's values.
template<class Counts>
constexpr std::uint32_t runValues(TypeRegistryView types, const Counts& valuesOf, const Run& run,
                                  TypeId field) noexcept
{
	if (run.table == Table::Coil || run.table == Table::DiscreteInput)
		return 1;
	if (run.scaled())
		return types.data[field].kind == TypeKind::Array ? types.data[field].elementCount : 1;
	return valuesOf[field];
}

// The 24 bytes of one modbus.bin entry (doc/ModbusMap.md, TMB1).
inline constexpr std::size_t entryBytes = 24;

constexpr std::array<std::uint8_t, entryBytes> entry(const Run& run, const Leaf& leaf) noexcept
{
	std::array<std::uint8_t, entryBytes> out{};
	const auto served = run.scaled() ? run.served : static_cast<std::uint8_t>(leaf.code);
	const std::uint32_t address = run.address + leaf.firstRegister;
	const auto scale = std::bit_cast<std::uint64_t>(run.scale);
	out[0] = static_cast<std::uint8_t>(run.table);
	out[1] = static_cast<std::uint8_t>(leaf.registers);
	out[2] = static_cast<std::uint8_t>(address);
	out[3] = static_cast<std::uint8_t>(address >> 8);
	for (int i = 0; i < 4; ++i) {
		out[4 + i] = static_cast<std::uint8_t>(run.id >> (8 * i));
		out[8 + i] = static_cast<std::uint8_t>(leaf.byteOffset >> (8 * i));
	}
	out[12] = static_cast<std::uint8_t>(leaf.code);
	out[13] = served;
	out[14] = run.access;
	out[15] = static_cast<std::uint8_t>(run.origin);
	for (int i = 0; i < 8; ++i)
		out[16 + i] = static_cast<std::uint8_t>(scale >> (8 * i));
	return out;
}
} // namespace detail

// A map as Server and the modbus.bin provider read it. runs[0, count) is
// sorted by table, then address, and no two runs of one table overlap.
// Public methods:
// - runs(): The runs, sorted.
// - find(): The run holding an address of a table, or nullptr.
// - next(): The first run of a table at or after an address, or nullptr.
template<std::size_t Capacity, std::size_t Types>
struct Map {
	std::array<Run, Capacity> table{};
	std::uint32_t count = 0;
	// Registers of every type of the Model's registry, by TypeId.
	std::array<std::uint32_t, Types> registersOfType{};
	WordOrder words = HighWordFirst;
	std::uint8_t unitId = 0; // 0 answers any unit id
	// The largest canonical wire value of a mapped Field, in bytes.
	std::uint32_t largestField = 0;
	// The scratch a Field's read or write may need (Model::maxFieldScratch()).
	std::uint32_t scratch = 0;
	// The Model's runtime view, for the server's reads and writes.
	ModelView (*model)() noexcept = nullptr;
	// Values of every type, by TypeId, and the first value of every run:
	// the entries of modbus.bin, one per value.
	std::array<std::uint32_t, Types> valuesOfType{};
	std::array<std::uint32_t, Capacity> firstValue{};
	std::uint32_t values = 0;
	// The ranges the Model declares (VL-1), every written value held to them.
	const detail::RangeEntry* ranges = nullptr;
	std::uint32_t rangeCount = 0;
	// The descriptor this map belongs to, and the FNV-1a-64 of every entry
	// byte but its origin.
	std::uint64_t fingerprint = 0;
	std::uint64_t hash = 0;

	[[nodiscard]] constexpr std::span<const Run> runs() const noexcept
	{
		return {table.data(), count};
	}

	[[nodiscard]] constexpr const Run* next(Table where, std::uint32_t address) const noexcept
	{
		std::uint32_t low = 0, high = count;
		while (low < high) {
			const auto middle = low + (high - low) / 2;
			const auto& run = table[middle];
			if (run.table < where || (run.table == where && run.end() <= address))
				low = middle + 1;
			else
				high = middle;
		}
		return low < count && table[low].table == where ? &table[low] : nullptr;
	}

	[[nodiscard]] constexpr const Run* find(Table where, std::uint32_t address) const noexcept
	{
		const auto* run = next(where, address);
		return run != nullptr && run->address <= address ? run : nullptr;
	}
};

namespace detail {
// Refusals, each named for what is wrong; the expansion trace shows the path.
[[noreturn]] inline void pathNamesNothing() noexcept // map(): a path names no Field or group
{
	while (true) {
	}
}

[[noreturn]] inline void pinNamesMember() noexcept // pin(): name a whole Field, not a member
{
	while (true) {
	}
}

[[noreturn]] inline void scaleNamesMember() noexcept // scaled(): name a whole Field, not a member
{
	while (true) {
	}
}

[[noreturn]] inline void pinsOverlap() noexcept // pin(): two Fields share an address
{
	while (true) {
	}
}

[[noreturn]] inline void mapPastLastAddress() noexcept // a table runs past address 65535
{
	while (true) {
	}
}

[[noreturn]] inline void
scaleOnNonNumber() noexcept // scaled(): the Field is no number or array of numbers
{
	while (true) {
	}
}

[[noreturn]] inline void
scaleNotPositive() noexcept // scaled(): the scale is zero, negative or not finite
{
	while (true) {
	}
}

[[noreturn]] inline void
optionWrittenTwice() noexcept // a Field pinned or scaled twice, an option repeated
{
	while (true) {
	}
}

[[noreturn]] inline void
optionOutsideScope() noexcept // pin() or scaled() on a Field only()/except() leaves out
{
	while (true) {
	}
}

[[noreturn]] inline void addressOutOfRange() noexcept // pin(): the address is past 65535
{
	while (true) {
	}
}

[[noreturn]] inline void
lockOverlaps() noexcept // the lock: two lines, or a line and a pin, share an address
{
	while (true) {
	}
}

[[noreturn]] inline void
lockLineEmpty() noexcept // the lock: a line of no width, or past address 65535
{
	while (true) {
	}
}

enum class OptionKind : std::uint8_t {
	None,
	Only,
	Except,
	ReadOnly,
	ReadOnlyAsHolding,
	Pin,
	Scaled,
	Words,
	Unit,
	Lock,
	NoLock
};

struct Option {
	OptionKind kind = OptionKind::None;
	std::string_view path{};
	std::uint32_t address = 0;
	double scale = 1.0;
	Served served = Served::Int16;
	WordOrder words = HighWordFirst;
	std::uint8_t unit = 0;
	std::span<const LockEntry> lock{};
};

template<std::size_t N>
struct Options {
	std::array<Option, N> items{};
};

constexpr std::uint32_t noParent = 0xffffffffu;

// The Model's group outline: a group-tree Model's parents, or catalogs that
// are all roots.
template<const auto& model>
struct Outline {
	using M = std::remove_cvref_t<decltype(model)>;

	using FieldCatalogs =
	    std::remove_cv_t<typename telemetry::descriptor::detail::CatalogTypes<M>::Fields>;

	// A declaration capability, as the descriptor reads it - never a test of
	// a setter's address.
	static constexpr bool writable(std::uint32_t group, std::uint32_t entry) noexcept
	{
		return telemetry::descriptor::detail::Writable<FieldCatalogs>::at(group, entry);
	}

	static constexpr std::uint32_t parent(std::uint32_t group) noexcept
	{
		if constexpr (telemetry::detail::groupTreeModel<M>)
			return M::groupParents[group] == M::noParent ? noParent : M::groupParents[group];
		else
			return noParent;
	}
};

template<class O>
consteval std::string_view groupName(const ModelView& view, std::uint32_t group) noexcept
{
	return telemetry::detail::pathNameView(view.fields.catalogs()[group].name);
}

// path is exactly the group's path, "power/metrology".
template<class O>
consteval bool groupPathIs(const ModelView& view, std::uint32_t group,
                           std::string_view path) noexcept
{
	const auto name = groupName<O>(view, group);
	if (path.size() < name.size() || path.substr(path.size() - name.size()) != name)
		return false;
	const auto rest = path.substr(0, path.size() - name.size());
	const auto parent = O::parent(group);
	if (parent == noParent)
		return rest.empty();
	if (rest.empty() || rest.back() != '/')
		return false;
	return groupPathIs<O>(view, parent, rest.substr(0, rest.size() - 1));
}

// path is exactly the Field's path, "power/metrology/Voltage".
template<class O>
consteval bool fieldPathIs(const ModelView& view, std::uint32_t group, std::uint32_t entry,
                           std::string_view path) noexcept
{
	const auto name =
	    telemetry::detail::pathNameView(view.fields.catalogs()[group].entries[entry].name);
	if (path.size() < name.size() + 2 || path.substr(path.size() - name.size()) != name ||
	    path[path.size() - name.size() - 1] != '/')
		return false;
	return groupPathIs<O>(view, group, path.substr(0, path.size() - name.size() - 1));
}

// path names a member or an element inside the Field: "adc/Config.gain".
template<class O>
consteval bool memberPathOf(const ModelView& view, std::uint32_t group, std::uint32_t entry,
                            std::string_view path) noexcept
{
	for (std::size_t i = 1; i < path.size(); ++i)
		if ((path[i] == '.' || path[i] == '[') &&
		    fieldPathIs<O>(view, group, entry, path.substr(0, i)))
			return true;
	return false;
}

// The Field is path, or lies in the group path or under it.
template<class O>
consteval bool within(const ModelView& view, std::uint32_t group, std::uint32_t entry,
                      std::string_view path) noexcept
{
	if (fieldPathIs<O>(view, group, entry, path))
		return true;
	for (auto g = group; g != noParent; g = O::parent(g))
		if (groupPathIs<O>(view, g, path))
			return true;
	return false;
}

template<class O>
consteval bool namesGroup(const ModelView& view, std::string_view path) noexcept
{
	for (std::uint32_t g = 0; g < view.fields.count(); ++g)
		if (groupPathIs<O>(view, g, path))
			return true;
	return false;
}

consteval std::size_t fieldTotal(const ModelView& view) noexcept
{
	std::size_t total = 0;
	for (std::uint32_t g = 0; g < view.fields.count(); ++g)
		total += view.fields.catalogs()[g].count;
	return total;
}

consteval bool finitePositive(double value) noexcept
{
	return value > 0 && value <= std::numeric_limits<double>::max();
}

consteval void append(Option* out, std::size_t& at, const Option& option) noexcept
{
	out[at++] = option;
}

template<std::size_t N>
consteval void append(Option* out, std::size_t& at, const Options<N>& options) noexcept
{
	for (const auto& option : options.items)
		out[at++] = option;
}

template<const auto& model>
constexpr ModelView viewOf() noexcept
{
	return model.view();
}

// The descriptor a DeviceServer serves for model, as one constant object: a
// temporary would point into itself while a Field's limits are read.
template<const auto& model>
struct DescriptorOf {
	static constexpr auto value = telemetry::descriptor::Descriptor{model};
};

template<class T>
inline constexpr std::size_t optionCount = 1;
template<std::size_t N>
inline constexpr std::size_t optionCount<Options<N>> = N;
} // namespace detail

// Only these groups and Fields, and what lies under them.
template<class... Paths>
    requires(sizeof...(Paths) > 0 && (std::is_convertible_v<const Paths&, std::string_view> && ...))
[[nodiscard]] consteval detail::Options<sizeof...(Paths)> only(const Paths&... paths) noexcept
{
	return {{detail::Option{detail::OptionKind::Only, std::string_view{paths}}...}};
}

// Everything but these groups and Fields.
template<class... Paths>
    requires(sizeof...(Paths) > 0 && (std::is_convertible_v<const Paths&, std::string_view> && ...))
[[nodiscard]] consteval detail::Options<sizeof...(Paths)> except(const Paths&... paths) noexcept
{
	return {{detail::Option{detail::OptionKind::Except, std::string_view{paths}}...}};
}

// Every value read-only: input registers and discrete inputs, nothing a master can write.
[[nodiscard]] consteval detail::Option readOnly() noexcept
{
	return {detail::OptionKind::ReadOnly};
}

// Read-only values in holding registers (read-only, writes refused), for tools that read only FC 03.
[[nodiscard]] consteval detail::Option readOnlyAsHolding() noexcept
{
	return {detail::OptionKind::ReadOnlyAsHolding};
}

// A whole Field at a fixed first address in its table.
[[nodiscard]] consteval detail::Option pin(std::string_view path, std::uint32_t address) noexcept
{
	if (address > 0xffffu)
		detail::addressOutOfRange();
	return {detail::OptionKind::Pin, path, address};
}

// A Field of a number, or an array of numbers, served as round(value / scale) in served.
[[nodiscard]] consteval detail::Option scaled(std::string_view path, double scale,
                                              Served served) noexcept
{
	if (!detail::finitePositive(scale))
		detail::scaleNotPositive();
	return {detail::OptionKind::Scaled, path, 0, scale, served};
}

// The order of the words of a 32- or 64-bit value; high word first by default.
[[nodiscard]] consteval detail::Option wordOrder(WordOrder words) noexcept
{
	return {detail::OptionKind::Words, {}, 0, 1.0, Served::Int16, words};
}

// The unit id the device answers to; 0 (the default) answers any.
[[nodiscard]] consteval detail::Option unit(std::uint8_t id) noexcept
{
	return {detail::OptionKind::Unit, {}, 0, 1.0, Served::Int16, HighWordFirst, id};
}

// This lock in place of the project's telemetry_modbus_lock.hpp: for a second
// map in one firmware, or a check.
[[nodiscard]] consteval detail::Option lock(std::span<const LockEntry> entries) noexcept
{
	detail::Option option{detail::OptionKind::Lock};
	option.lock = entries;
	return option;
}

// No lock, whatever the project keeps: the automatic layout alone.
[[nodiscard]] consteval detail::Option noLock() noexcept
{
	return {detail::OptionKind::NoLock};
}

// The map of model with these options; see the file comment.
template<const auto& model, class... Given>
[[nodiscard]] consteval auto map(const Given&... given) noexcept
{
	if constexpr (!enabled) {
		// TELEMETRY_MODBUS is 0: an empty map, its options never looked at.
		((void)given, ...);
		Map<1, 1> empty{};
		empty.model = &detail::viewOf<model>;
		return empty;
	} else {
		using O = detail::Outline<model>;
		constexpr ModelView view = model.view();
		constexpr std::size_t fields = detail::fieldTotal(view);
		constexpr std::size_t types = view.types.count;
		Map<fields == 0 ? 1 : fields, types == 0 ? 1 : types> result{};
		result.model = &detail::viewOf<model>;
		result.scratch = model.maxFieldScratch();
		result.ranges = detail::Ranges<model>::table.data();
		result.rangeCount = static_cast<std::uint32_t>(detail::Ranges<model>::size);

		constexpr std::size_t optionTotal = (std::size_t{0} + ... + detail::optionCount<Given>);
		std::array<detail::Option, optionTotal == 0 ? 1 : optionTotal> options{};
		std::size_t written = 0;
		(detail::append(options.data(), written, given), ...);

		bool readOnlyAll = false, readOnlyAsHolding = false, anyOnly = false;
		bool wordsSet = false, unitSet = false, lockSet = false;
		std::span<const LockEntry> lockLines = detail::projectLock;
		for (std::size_t i = 0; i < written; ++i) {
			const auto& option = options[i];
			switch (option.kind) {
				case detail::OptionKind::ReadOnly:
					if (readOnlyAll)
						detail::optionWrittenTwice();
					readOnlyAll = true;
					break;
				case detail::OptionKind::ReadOnlyAsHolding:
					if (readOnlyAsHolding)
						detail::optionWrittenTwice();
					readOnlyAsHolding = true;
					break;
				case detail::OptionKind::Words:
					if (wordsSet)
						detail::optionWrittenTwice();
					wordsSet = true;
					result.words = option.words;
					break;
				case detail::OptionKind::Unit:
					if (unitSet)
						detail::optionWrittenTwice();
					unitSet = true;
					result.unitId = option.unit;
					break;
				case detail::OptionKind::Lock:
				case detail::OptionKind::NoLock:
					if (lockSet)
						detail::optionWrittenTwice();
					lockSet = true;
					lockLines = option.kind == detail::OptionKind::Lock
					                ? option.lock
					                : std::span<const LockEntry>{};
					break;
				case detail::OptionKind::Only:
				case detail::OptionKind::Except:
					anyOnly = anyOnly || option.kind == detail::OptionKind::Only;
					if (!detail::namesGroup<O>(view, option.path)) {
						bool field = false;
						for (std::uint32_t g = 0; g < view.fields.count() && !field; ++g)
							for (std::uint32_t e = 0; e < view.fields.catalogs()[g].count && !field;
							     ++e)
								field = detail::fieldPathIs<O>(view, g, e, option.path);
						if (!field)
							detail::pathNamesNothing();
					}
					break;
				case detail::OptionKind::Pin:
				case detail::OptionKind::Scaled: {
					bool field = false, member = false;
					for (std::uint32_t g = 0; g < view.fields.count(); ++g)
						for (std::uint32_t e = 0; e < view.fields.catalogs()[g].count; ++e) {
							field = field || detail::fieldPathIs<O>(view, g, e, option.path);
							member = member || detail::memberPathOf<O>(view, g, e, option.path);
						}
					if (!field && member) {
						if (option.kind == detail::OptionKind::Pin)
							detail::pinNamesMember();
						detail::scaleNamesMember();
					}
					if (!field)
						detail::pathNamesNothing();
					for (std::size_t j = 0; j < i; ++j)
						if (options[j].kind == option.kind && options[j].path == option.path)
							detail::optionWrittenTwice();
					break;
				}
				default:
					break;
			}
		}

		for (const auto& line : lockLines)
			if (line.count == 0 || std::uint64_t{line.address} + line.count > 0x10000u ||
			    static_cast<std::uint8_t>(line.table) < 1 ||
			    static_cast<std::uint8_t>(line.table) > 4)
				detail::lockLineEmpty();
		std::array<std::uint32_t, 5> nextFree{};
		std::array<bool, fields == 0 ? 1 : fields> pinned{};
		std::array<bool, fields == 0 ? 1 : fields> locked{};
		std::size_t count = 0;
		for (std::uint32_t g = 0; g < view.fields.count(); ++g) {
			const auto& catalog = view.fields.catalogs()[g];
			for (std::uint32_t e = 0; e < catalog.count; ++e) {
				bool inScope = !anyOnly;
				for (std::size_t i = 0; i < written; ++i) {
					const auto& option = options[i];
					if (option.kind == detail::OptionKind::Only &&
					    detail::within<O>(view, g, e, option.path))
						inScope = true;
				}
				for (std::size_t i = 0; i < written; ++i) {
					const auto& option = options[i];
					if (option.kind == detail::OptionKind::Except &&
					    detail::within<O>(view, g, e, option.path))
						inScope = false;
				}
				const detail::Option* pin = nullptr;
				const detail::Option* scale = nullptr;
				for (std::size_t i = 0; i < written; ++i) {
					const auto& option = options[i];
					if (option.kind == detail::OptionKind::Pin &&
					    detail::fieldPathIs<O>(view, g, e, option.path))
						pin = &options[i];
					if (option.kind == detail::OptionKind::Scaled &&
					    detail::fieldPathIs<O>(view, g, e, option.path))
						scale = &options[i];
				}
				if (!inScope) {
					if (pin != nullptr || scale != nullptr)
						detail::optionOutsideScope();
					continue;
				}
				const auto& entry = catalog.entries[e];
				const TypeId typeId = view.fieldTypes[g].entries[e];
				if (typeId >= view.types.count)
					continue; // no type: nothing to carry
				const auto& type = view.types.data[typeId];
				const bool writable = O::writable(g, e) && !readOnlyAll;
				const bool bit =
				    type.kind == TypeKind::Scalar && type.scalarCode == ScalarCode::Bool;
				Run run{};
				run.id =
				    telemetry::detail::makeId(static_cast<GroupId>(g), static_cast<EntryOffset>(e));
				run.access = writable ? 3 : 1;
				run.table = bit ? (writable ? Table::Coil : Table::DiscreteInput)
				                : (writable || readOnlyAsHolding ? Table::Holding : Table::Input);
				std::uint64_t registers = bit ? 1 : typeRegisters(view.types, typeId);
				if (scale != nullptr) {
					std::uint64_t elements = 1;
					TypeId elementId = typeId;
					if (type.kind == TypeKind::Array) {
						elements = type.elementCount;
						elementId = type.relatedTypeId;
					}
					if (elementId >= view.types.count ||
					    view.types.data[elementId].kind != TypeKind::Scalar ||
					    view.types.data[elementId].scalarCode == ScalarCode::Bool)
						detail::scaleOnNonNumber();
					run.served = static_cast<std::uint8_t>(scale->served);
					run.scale = scale->scale;
					registers = elements * scalarRegisters(static_cast<ScalarCode>(run.served));
				}
				if (registers == 0)
					continue; // nothing Modbus can carry
				if (registers > 0x10000u)
					detail::mapPastLastAddress();
				run.count = static_cast<std::uint32_t>(registers);
				if (pin != nullptr) {
					if (pin->address + registers > 0x10000u)
						detail::mapPastLastAddress();
					run.origin = Origin::Pin;
					run.address = static_cast<std::uint16_t>(pin->address);
					pinned[count] = true;
					auto& free = nextFree[static_cast<std::size_t>(run.table)];
					if (run.end() > free)
						free = run.end();
				}
				// The lock, where no pin decides: the line of this path in this
				// table with this width. A Field that changed table or width
				// takes a new address; its old line stays a hole.
				if (pin == nullptr)
					for (const auto& line : lockLines) {
						if (line.retired || line.table != run.table || line.count != run.count ||
						    !detail::fieldPathIs<O>(view, g, e, line.path))
							continue;
						run.origin = Origin::Lock;
						run.address = static_cast<std::uint16_t>(line.address);
						locked[count] = true;
						break;
					}
				if (entry.wireBytes > result.largestField)
					result.largestField = entry.wireBytes;
				result.table[count++] = run;
			}
		}
		for (std::size_t i = 0; i < count; ++i)
			for (std::size_t j = i + 1; j < count; ++j) {
				const auto& a = result.table[i];
				const auto& b = result.table[j];
				const bool overlap =
				    a.table == b.table && a.address < b.end() && b.address < a.end();
				if (pinned[i] && pinned[j] && overlap)
					detail::pinsOverlap();
				if ((pinned[i] || locked[i]) && (pinned[j] || locked[j]) && overlap)
					detail::lockOverlaps();
			}
		// Every line of the lock keeps its addresses from the automatic layout:
		// a removed or resized Field's become a hole, never reused.
		for (std::size_t i = 0; i < lockLines.size(); ++i) {
			const auto& line = lockLines[i];
			auto& free = nextFree[static_cast<std::size_t>(line.table)];
			if (line.address + line.count > free)
				free = line.address + line.count;
			for (std::size_t j = i + 1; j < lockLines.size(); ++j) {
				const auto& other = lockLines[j];
				if (other.table == line.table && other.address < line.address + line.count &&
				    line.address < other.address + other.count)
					detail::lockOverlaps();
			}
		}
		for (std::size_t i = 0; i < count; ++i)
			if (locked[i]) {
				auto& free = nextFree[static_cast<std::size_t>(result.table[i].table)];
				if (result.table[i].end() > free)
					free = result.table[i].end();
			}
		for (std::size_t i = 0; i < count; ++i) {
			if (pinned[i] || locked[i])
				continue;
			auto& run = result.table[i];
			auto& free = nextFree[static_cast<std::size_t>(run.table)];
			if (std::uint64_t{free} + run.count > 0x10000u)
				detail::mapPastLastAddress();
			run.address = static_cast<std::uint16_t>(free);
			free += run.count;
		}
		std::sort(result.table.begin(), result.table.begin() + count,
		          [](const Run& a, const Run& b) {
			          return a.table != b.table ? a.table < b.table : a.address < b.address;
		          });
		result.count = static_cast<std::uint32_t>(count);
		for (std::uint32_t t = 0; t < types && t < view.types.count; ++t) {
			result.registersOfType[t] = static_cast<std::uint32_t>(typeRegisters(view.types, t));
			result.valuesOfType[t] = static_cast<std::uint32_t>(typeValues(view.types, t));
		}
		std::uint64_t hash = telemetry::descriptor::fingerprintBasis;
		for (std::size_t i = 0; i < count; ++i) {
			const auto& run = result.table[i];
			const TypeId field = *view.fieldTypeId(run.id);
			result.firstValue[i] = result.values;
			const auto values = detail::runValues(view.types, result.valuesOfType, run, field);
			for (std::uint32_t v = 0; v < values; ++v) {
				const auto bytes =
				    detail::entry(run, detail::runLeaf(view.types, result.registersOfType,
				                                       result.valuesOfType, run, field, v));
				for (std::size_t b = 0; b < bytes.size(); ++b) {
					if (b == 15)
						continue; // the origin: a pin and the lock agree on the map
					hash ^= bytes[b];
					hash *= telemetry::descriptor::fingerprintPrime;
				}
			}
			result.values += values;
		}
		result.hash = hash;
		result.fingerprint = detail::DescriptorOf<model>::value.fingerprint();
		return result;
	}
}

} // namespace telemetry::modbus

#endif // TELEMETRY_MODBUS_MAP_HPP
