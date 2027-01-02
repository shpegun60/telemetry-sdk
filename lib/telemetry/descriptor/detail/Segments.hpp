/*
 * @file Segments.hpp
 * @brief Shared canonical emission for indexed streaming and constexpr packing.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Use one canonical emitter for fingerprinting, streaming and packing so
 * those paths cannot choose different byte layouts. Sinks own their progress;
 * segments carry offsets and IDs while ModelView keeps borrowed metadata.
 */
#ifndef TELEMETRY_DESCRIPTOR_DETAIL_SEGMENTS_HPP
#define TELEMETRY_DESCRIPTOR_DETAIL_SEGMENTS_HPP
#pragma once

#include "../Format.hpp"
#include <telemetry/model/Model.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace telemetry::descriptor::detail {
namespace ts = ::telemetry;

enum class SegmentKind : std::uint8_t {
	Header,
	Type,
	Member,
	EnumEntry,
	FieldCatalog,
	CommandCatalog,
	ServiceCatalog,
	Field,
	Command,
	Service,
	GroupCatalog,
	Attributes // a record's attribute area: a type's, a Command's that asks, a Service's
};

// Twelve bytes per segment on every supported ABI. Metadata addresses remain
// in ModelView; offsets permit binary-search resume inside a long string.
// The low nibble is kind, bit 4 is Field writable, upper bits are a member/
// enum index, a catalog's first endpoint ordinal, or how many bytes of attributes
// stand behind a Command's or a Service's name. No pointer is serialized.
// Public methods:
// - kind(): Decode segment category.
// - index(): Decode segment ordinal.
struct Segment {
	std::uint32_t offset;
	std::uint32_t key;
	std::uint32_t detail;

	[[nodiscard]] constexpr SegmentKind kind() const noexcept
	{
		return static_cast<SegmentKind>(detail & 15);
	}

	[[nodiscard]] constexpr std::uint32_t index() const noexcept
	{
		return detail >> 5;
	}
};

static_assert(sizeof(Segment) == 12);

// typeNames borrows the registry's static names indexed by TypeId. It is
// empty when the descriptor emits no names. groupDepths borrows the tree
// Model's static outline and is empty for a flat model.
struct Header {
	std::uint32_t totalBytes = 0;
	std::uint64_t fingerprint = 0;
	std::uint32_t typeCount = 0;
	std::array<std::uint32_t, 3> catalogCount{};
	std::array<std::uint32_t, 3> endpointCount{};
	std::uint32_t catalogsOffset = 0;
	std::uint32_t endpointsOffset = 0;
	std::span<const std::string_view> typeNames{};
	// By TypeId, and behind the types the areas of the Commands and Services that ask
	// before they run: those a segment names, so that emit() has no more to do for them.
	std::span<const std::span<const std::byte>> typeAttributes{};
	// Each Field record's attribute area in Field ordinal order; empty when no
	// Field has limits. Borrows the owning Descriptor's table, which re-points
	// it whenever the Descriptor is copied.
	std::span<const std::span<const std::byte>> fieldAreas{};
	std::span<const std::uint16_t> groupDepths{};
	std::uint16_t flags = 0; // HeaderFlag::GroupTree when groupDepths is the tree's
};

// The emitted name of one type record: empty for an unnamed type and for
// every type when the descriptor strips names.
[[nodiscard]] constexpr std::string_view typeName(const Header& header, std::uint32_t id) noexcept
{
	return id < header.typeNames.size() ? header.typeNames[id] : std::string_view{};
}

[[nodiscard]] constexpr std::span<const std::byte> fieldArea(const Header& header,
                                                             std::uint32_t ordinal) noexcept
{
	return ordinal < header.fieldAreas.size() ? header.fieldAreas[ordinal]
	                                          : std::span<const std::byte>{};
}

// The emitted attribute area of one type record: empty without limits.
[[nodiscard]] constexpr std::span<const std::byte> typeAttributes(const Header& header,
                                                                  std::uint32_t id) noexcept
{
	return id < header.typeAttributes.size() ? header.typeAttributes[id]
	                                         : std::span<const std::byte>{};
}

// Hash the same bytes that SliceSink emits; the caller controls when the
// fingerprint field changes from zero to its completed value.
// Public methods:
// - byte(): Hash one byte.
// - integer(): Hash ordered integer.
// - text(): Hash UTF8 bytes.
struct HashSink {
	std::uint64_t value = fingerprintBasis;

	constexpr void byte(std::uint8_t next) noexcept
	{
		value = (value ^ next) * fingerprintPrime;
	}

	constexpr void integer(std::uint64_t next, unsigned count) noexcept
	{
		for (unsigned i = 0; i < count; ++i) {
			byte(static_cast<std::uint8_t>(next >> (i * 8)));
		}
	}

	constexpr void text(std::string_view next) noexcept
	{
		for (unsigned char c : next) {
			byte(c);
		}
	}
};

// Skipping a borrowed string is constant work. Only emitted bytes are read;
// small fixed numeric prefixes cost bounded work per visited segment.
// Public methods:
// - byte(): Emit fitting byte.
// - integer(): Emit ordered integer.
// - text(): Emit borrowed string.
struct SliceSink {
	std::span<std::byte> output;
	std::uint32_t skip;
	std::uint32_t written = 0;

	constexpr void byte(std::uint8_t next) noexcept
	{
		if (skip != 0) {
			--skip;
		} else if (written < output.size()) {
			output[written++] = static_cast<std::byte>(next);
		}
	}

	constexpr void integer(std::uint64_t next, unsigned count) noexcept
	{
		for (unsigned i = 0; i < count; ++i) {
			byte(static_cast<std::uint8_t>(next >> (i * 8)));
		}
	}

	constexpr void text(std::string_view next) noexcept
	{
		if (skip >= next.size()) {
			skip -= static_cast<std::uint32_t>(next.size());
			return;
		}
		next.remove_prefix(skip);
		skip = 0;
		const auto available = output.size() - written;
		const auto count = next.size() < available ? next.size() : available;
		for (std::size_t i = 0; i < count; ++i) {
			output[written++] = static_cast<std::byte>(static_cast<unsigned char>(next[i]));
		}
	}
};

// A record's header; area: whether an attribute area closes the record, counted in bytes.
template<class Sink>
constexpr void record(Sink& sink, RecordKind kind, std::uint32_t bytes, bool area = false) noexcept
{
	sink.integer(static_cast<unsigned>(kind), 1);
	sink.integer(recordVersion, 1);
	sink.integer(area ? static_cast<unsigned>(RecordFlag::Attributes) : 0u, 2);
	sink.integer(bytes - recordHeaderBytes, 4);
}

template<class Sink>
constexpr void string(Sink& sink, std::string_view text) noexcept
{
	sink.integer(text.size(), 4);
	sink.text(text);
}

// During construction offset temporarily holds segment length. The final
// offset pass happens after name checks, so sorting cannot invalidate lengths.
[[nodiscard]] constexpr std::string_view segmentName(const Segment& part, std::uint32_t bytes,
                                                     const ts::ModelView& model) noexcept
{
	const auto group = part.key >> 16;
	const auto entry = part.key & 0xffff;
	switch (part.kind()) {
		case SegmentKind::FieldCatalog:
			return {model.fields.catalogs()[part.key].name, bytes - 28};
		case SegmentKind::CommandCatalog:
			return {model.commands.catalogs()[part.key].name, bytes - 28};
		case SegmentKind::ServiceCatalog:
			return {model.services.catalogs()[part.key].name, bytes - 28};
		case SegmentKind::Field:
			return {model.fields.catalogs()[group].entries[entry].name, bytes - 24};
		case SegmentKind::Command:
			return {model.commands.catalogs()[group].entries[entry].name, bytes - 20};
		case SegmentKind::Service:
			return {model.services.catalogs()[group].entries[entry].name, bytes - 24};
		default:
			return {};
	}
}

// One group record of a tree, outside emit() so that its loads do not widen
// the streaming emitter's ARM frame. Four arguments stay in registers (AAPCS);
// the record length is recomputed from the name instead of passed.
template<class Sink>
#if defined(__GNUC__)
__attribute__((noinline))
#endif
constexpr void groupRecord(const Segment& part, const ts::ModelView& model, const Header& header,
                           Sink& sink) noexcept
{
	const char* name = model.fields.catalogs()[part.key].name;
	std::uint32_t size = 0;
	while (name[size] != '\0')
		++size;
	record(sink, RecordKind::Catalog, 28 + size);
	sink.integer(groupCategory, 1);
	sink.integer(0, 1);
	sink.integer(header.groupDepths[part.key], 2);
	sink.integer(model.fields.catalogs()[part.key].count, 4);
	sink.integer(model.commands.catalogs()[part.key].count, 4);
	sink.integer(model.services.catalogs()[part.key].count, 4);
	string(sink, {name, size});
}

// An attribute area's bytes, out of line like groupRecord so that the loop
// does not widen the streaming emitter's ARM frame.
template<class Sink>
#if defined(__GNUC__)
__attribute__((noinline))
#endif
constexpr void attributeBytes(std::span<const std::byte> area, Sink& sink) noexcept
{
	for (const auto value : area)
		sink.byte(static_cast<std::uint8_t>(value));
}

// One Field record, out of line like groupRecord: four arguments stay in
// registers, the name's length is recounted rather than passed, and the
// Field's limits close the record after its name. The segment index is the
// Field's ordinal.
template<class Sink>
#if defined(__GNUC__)
__attribute__((noinline))
#endif
constexpr void fieldRecord(const Segment& part, const ts::ModelView& model, const Header& header,
                           Sink& sink) noexcept
{
	const auto group = part.key >> 16;
	const auto entry = part.key & 0xffff;
	const char* name = model.fields.catalogs()[group].entries[entry].name;
	std::uint32_t size = 0;
	while (name[size] != '\0')
		++size;
	const auto area = fieldArea(header, part.index());
	const auto bytes = 24 + size + static_cast<std::uint32_t>(area.size());
	record(sink, RecordKind::Field, bytes, !area.empty());
	sink.integer(part.key, 4);
	sink.integer(model.fieldTypes[group].entries[entry], 4);
	sink.integer((part.detail & 16) != 0 ? 3 : 1, 1);
	sink.integer(0, 3);
	string(sink, {name, size});
	if (!area.empty())
		attributeBytes(area, sink);
}

// The header of a Type record in a descriptor that carries limits, out of
// line so that a descriptor without them keeps the emitter's frame: flagged
// and with the area counted when the type has one.
template<class Sink>
#if defined(__GNUC__)
__attribute__((noinline))
#endif
constexpr void typeRecordHeader(const ts::TypeDescriptor& type, const Header& header,
                                std::uint32_t id, Sink& sink) noexcept
{
	const auto name = typeName(header, id);
	const auto named = name.empty() ? 0u : 4u + static_cast<std::uint32_t>(name.size());
	const auto area = static_cast<std::uint32_t>(typeAttributes(header, id).size());
	record(sink, RecordKind::Type, type.recordBytes + named + area, area != 0);
}

// part/bytes must come from the validated positional index. The emitter
// performs no lookup validation and never dereferences an endpoint owner.
template<class Sink>
constexpr void emit(const Segment& part, std::uint32_t bytes, const ts::ModelView& model,
                    const Header& header, Sink& sink) noexcept
{
	const auto group = part.key >> 16;
	const auto entry = part.key & 0xffff;
	switch (part.kind()) {
		case SegmentKind::Header:
			sink.text("TDS3");
			sink.integer(binaryMajor, 2);
			sink.integer(descriptorMinor, 2);
			sink.integer(descriptorHeaderBytes, 2);
			sink.integer(header.flags, 2);
			sink.integer(header.totalBytes, 4);
			sink.integer(header.fingerprint, 8);
			sink.integer(header.typeCount, 4);
			for (unsigned i = 0; i < 3; ++i) {
				sink.integer(header.catalogCount[i], 4);
				sink.integer(header.endpointCount[i], 4);
			}
			sink.integer(descriptorHeaderBytes, 4);
			sink.integer(header.catalogsOffset, 4);
			sink.integer(header.endpointsOffset, 4);
			return;
		case SegmentKind::Type: {
			const auto& type = model.types.data[part.key];
			// A named type sets TypeFlag::Named and places its name
			// right after the 12-byte prefix; recordBytes excludes the name.
			const auto name = typeName(header, part.key);
			const auto named = name.empty() ? 0u : 4u + static_cast<std::uint32_t>(name.size());
			if (header.typeAttributes.empty())
				record(sink, RecordKind::Type, type.recordBytes + named);
			else
				typeRecordHeader(type, header, part.key, sink);
			sink.integer(type.id, 4);
			sink.integer(static_cast<unsigned>(type.kind), 1);
			sink.integer(named == 0 ? 0u : static_cast<unsigned>(TypeFlag::Named), 1);
			sink.integer(0, 2);
			sink.integer(type.wireBytes, 4);
			if (named != 0) {
				string(sink, name);
			}
			switch (type.kind) {
				case ts::TypeKind::Void:
					break;
				case ts::TypeKind::Scalar:
					sink.integer(static_cast<unsigned>(type.scalarCode), 1);
					sink.integer(0, 3);
					break;
				case ts::TypeKind::Enum:
					sink.integer(type.relatedTypeId, 4);
					sink.integer(type.enumCount, 4);
					break;
				case ts::TypeKind::Struct:
					sink.integer(type.memberCount, 4);
					break;
				case ts::TypeKind::Array:
					sink.integer(type.relatedTypeId, 4);
					sink.integer(type.elementCount, 4);
					break;
			}
			return;
		}
		case SegmentKind::Member: {
			const auto& member = model.types.data[part.key].memberData[part.index()];
			sink.integer(member.typeId, 4);
			string(sink, member.name);
			return;
		}
		case SegmentKind::EnumEntry: {
			const auto& type = model.types.data[part.key];
			const auto& value = type.enumData[part.index()];
			sink.integer(value.codeBits, type.wireBytes);
			string(sink, value.name);
			return;
		}
		case SegmentKind::FieldCatalog:
		case SegmentKind::CommandCatalog:
		case SegmentKind::ServiceCatalog: {
			const auto category = static_cast<unsigned>(part.kind()) -
			                      static_cast<unsigned>(SegmentKind::FieldCatalog);
			const auto count = category == 0   ? model.fields.catalogs()[part.key].count
			                   : category == 1 ? model.commands.catalogs()[part.key].count
			                                   : model.services.catalogs()[part.key].count;
			record(sink, RecordKind::Catalog, bytes);
			sink.integer(category + 1, 1);
			sink.integer(0, 3);
			sink.integer(part.key, 4);
			sink.integer(part.index(), 4);
			sink.integer(count, 4);
			string(sink, segmentName(part, bytes, model));
			return;
		}
		case SegmentKind::GroupCatalog:
			// One group of the shared tree: every family's row at this position.
			groupRecord(part, model, header, sink);
			return;
		case SegmentKind::Attributes:
			attributeBytes(typeAttributes(header, part.key), sink);
			return;
		case SegmentKind::Field:
			fieldRecord(part, model, header, sink);
			return;
		case SegmentKind::Command:
		case SegmentKind::Service: {
			// What the record is asked with stands behind it, in a segment of its own.
			const bool service = part.kind() == SegmentKind::Service;
			record(sink, service ? RecordKind::Service : RecordKind::Command, bytes + part.index(),
			       part.index() != 0);
			sink.integer(part.key, 4);
			if (service) {
				const auto types = model.serviceTypes[group].entries[entry];
				sink.integer(types.requestTypeId, 4);
				sink.integer(types.responseTypeId, 4);
			} else {
				sink.integer(model.commandTypes[group].entries[entry], 4);
			}
			string(sink, segmentName(part, bytes, model));
			return;
		}
	}
}

} // namespace telemetry::descriptor::detail
#endif
