/*
 * @file LimitAreas.hpp
 * @brief Validation and lookup of the value limits, Decimals and Ask in a parsed descriptor.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * An attribute area is first checked for its shape (SchemaReader::done);
 * these functions then check the SDK's tags against the record that carries
 * them (WireV3 "Value limits" and "Ask") and find one value's items again on
 * request. Nothing allocates: the parsed types, members and enum entries and
 * the descriptor bytes are borrowed.
 */
#ifndef TELEMETRY_RUNTIME_DETAIL_LIMIT_AREAS_HPP
#define TELEMETRY_RUNTIME_DETAIL_LIMIT_AREAS_HPP
#pragma once

#include "../RuntimeSchema.hpp"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace telemetry::runtime::detail {

inline constexpr std::uint8_t rangeTag = 0x01;
inline constexpr std::uint8_t unitTag = 0x02;
inline constexpr std::uint8_t defaultTag = 0x03;
inline constexpr std::uint8_t stepTag = 0x04;
inline constexpr std::uint8_t askTag = 0x05;
inline constexpr std::uint8_t decimalsTag = 0x06;
inline constexpr std::size_t maxUnitBytes = 32;
inline constexpr std::size_t maxAskBytes = 120;
inline constexpr unsigned maxDecimals = 9;

// The tags that say something of a value, on a Field's or a struct's record.
[[nodiscard]] constexpr bool valueTag(std::uint8_t tag) noexcept
{
	return (tag >= rangeTag && tag <= stepTag) || tag == decimalsTag;
}

[[nodiscard]] inline std::uint64_t littleEndian(std::span<const std::byte> bytes) noexcept
{
	std::uint64_t value = 0;
	for (std::size_t i = 0; i < bytes.size() && i < 8; ++i)
		value |= std::uint64_t{std::to_integer<std::uint8_t>(bytes[i])} << (8 * i);
	return value;
}

[[nodiscard]] constexpr std::size_t scalarBytes(ScalarCode code) noexcept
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
		default:
			return 8;
	}
}

// A number: a scalar other than bool. Range and Unit apply to it, or to an
// array of it; returns its code, or Bool when the type takes neither.
[[nodiscard]] inline ScalarCode numberCode(const LimitTypes& tables, TypeId id) noexcept
{
	const auto* type = tables.type(id);
	if (type && type->kind == TypeKind::Array)
		type = tables.type(type->relatedTypeId);
	if (!type || type->kind != TypeKind::Scalar || type->scalarCode == ScalarCode::Bool)
		return ScalarCode::Bool;
	return type->scalarCode;
}

// A number's value, comparable: -1 below, 0 equal, 1 above; NaN never reaches here.
[[nodiscard]] inline int compareNumbers(ScalarCode code, std::span<const std::byte> a,
                                        std::span<const std::byte> b) noexcept
{
	const auto x = littleEndian(a), y = littleEndian(b);
	const auto bits = 8 * scalarBytes(code);
	switch (code) {
		case ScalarCode::F32: {
			const auto p = std::bit_cast<float>(static_cast<std::uint32_t>(x));
			const auto q = std::bit_cast<float>(static_cast<std::uint32_t>(y));
			return p < q ? -1 : q < p ? 1 : 0;
		}
		case ScalarCode::F64: {
			const auto p = std::bit_cast<double>(x), q = std::bit_cast<double>(y);
			return p < q ? -1 : q < p ? 1 : 0;
		}
		case ScalarCode::S8:
		case ScalarCode::S16:
		case ScalarCode::S32:
		case ScalarCode::S64: {
			const auto shift = 64 - bits;
			const auto p = static_cast<std::int64_t>(x << shift) >> shift;
			const auto q = static_cast<std::int64_t>(y << shift) >> shift;
			return p < q ? -1 : q < p ? 1 : 0;
		}
		default:
			return x < y ? -1 : y < x ? 1 : 0;
	}
}

[[nodiscard]] inline bool finiteNumber(ScalarCode code, std::span<const std::byte> bytes) noexcept
{
	const auto bits = littleEndian(bytes);
	if (code == ScalarCode::F32)
		return (bits & 0x7f800000u) != 0x7f800000u;
	if (code == ScalarCode::F64)
		return (bits & 0x7ff0000000000000u) != 0x7ff0000000000000u;
	return true;
}

// A value's canonical bytes are valid for its type: bool 0 or 1, an enum code
// of its dictionary, recursively through arrays and structs.
[[nodiscard]] inline bool validValue(const LimitTypes& tables, TypeId id,
                                     std::span<const std::byte> bytes, unsigned depth = 0) noexcept
{
	const auto* type = tables.type(id);
	if (!type || bytes.size() != type->wireBytes || depth > 64)
		return false;
	switch (type->kind) {
		case TypeKind::Scalar:
			return type->scalarCode != ScalarCode::Bool ||
			       std::to_integer<std::uint8_t>(bytes[0]) <= 1;
		case TypeKind::Enum: {
			const auto code = littleEndian(bytes);
			for (const auto& entry : tables.enums.subspan(type->firstEnum, type->enumCount))
				if (entry.codeBits == code)
					return true;
			return false;
		}
		case TypeKind::Array: {
			const auto* element = tables.type(type->relatedTypeId);
			if (!element)
				return false;
			for (std::uint32_t i = 0; i < type->elementCount; ++i)
				if (!validValue(tables, type->relatedTypeId,
				                bytes.subspan(i * element->wireBytes, element->wireBytes),
				                depth + 1))
					return false;
			return true;
		}
		case TypeKind::Struct: {
			for (const auto& member :
			     tables.members.subspan(type->firstMember, type->memberCount)) {
				const auto* child = tables.type(member.typeId);
				if (!child ||
				    !validValue(tables, member.typeId,
				                bytes.subspan(member.wireOffset, child->wireBytes), depth + 1))
					return false;
			}
			return true;
		}
		default:
			return false;
	}
}

// UTF-8 without a control character.
[[nodiscard]] inline bool plainText(std::string_view data) noexcept
{
	const auto size = data.size();
	for (std::size_t i = 0; i < size;) {
		const auto lead = static_cast<unsigned char>(data[i++]);
		if (lead < 0x20 || lead == 0x7f)
			return false;
		if (lead < 0x80)
			continue;
		unsigned more = 0, low = 0x80, high = 0xbf;
		if (lead >= 0xc2 && lead <= 0xdf)
			more = 1;
		else if (lead >= 0xe0 && lead <= 0xef) {
			more = 2;
			low = lead == 0xe0 ? 0xa0 : 0x80;
			high = lead == 0xed ? 0x9f : 0xbf;
		} else if (lead >= 0xf0 && lead <= 0xf4) {
			more = 3;
			low = lead == 0xf0 ? 0x90 : 0x80;
			high = lead == 0xf4 ? 0x8f : 0xbf;
		} else {
			return false;
		}
		if (more > size - i)
			return false;
		for (unsigned k = 0; k < more; ++k) {
			const auto next = static_cast<unsigned char>(data[i++]);
			if (next < (k == 0 ? low : 0x80) || next > (k == 0 ? high : 0xbf))
				return false;
		}
	}
	return true;
}

[[nodiscard]] inline std::string_view textOf(std::span<const std::byte> bytes) noexcept
{
	return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

// A Unit item: u32 length 1..32, UTF-8 without a control character. Returns
// the item's size, or 0 when it is not one.
[[nodiscard]] inline std::size_t unitItem(std::span<const std::byte> bytes,
                                          std::string_view* text = nullptr) noexcept
{
	if (bytes.size() < 4)
		return 0;
	const auto size = littleEndian(bytes.first(4));
	if (size == 0 || size > maxUnitBytes || size > bytes.size() - 4)
		return 0;
	const auto unit = textOf(bytes.subspan(4, static_cast<std::size_t>(size)));
	if (!plainText(unit))
		return 0;
	if (text)
		*text = unit;
	return 4 + unit.size();
}

// What itemSize() answers for bytes that are no item. Not 0: the default of a struct
// without members has no byte, and a range of no byte is none.
inline constexpr std::size_t noItem = ~std::size_t{0};

// The items a value of one type carries in one tag, read from the front of
// bytes: their size, or noItem when they do not parse or do not fit the type.
[[nodiscard]] inline std::size_t itemSize(const LimitTypes& tables, std::uint8_t tag, TypeId id,
                                          std::span<const std::byte> bytes) noexcept
{
	if (tag == rangeTag) {
		const auto code = numberCode(tables, id);
		const auto width = scalarBytes(code);
		if (code == ScalarCode::Bool || bytes.size() < 2 * width)
			return noItem;
		const auto low = bytes.first(width), high = bytes.subspan(width, width);
		if (!finiteNumber(code, low) || !finiteNumber(code, high) ||
		    compareNumbers(code, low, high) > 0)
			return noItem;
		return 2 * width;
	}
	if (tag == unitTag) {
		const auto size = numberCode(tables, id) == ScalarCode::Bool ? 0 : unitItem(bytes);
		return size == 0 ? noItem : size;
	}
	if (tag == stepTag) {
		// One number of the value's type, finite and above zero.
		const auto code = numberCode(tables, id);
		const auto width = scalarBytes(code);
		const std::array<std::byte, 8> zero{};
		if (code == ScalarCode::Bool || bytes.size() < width)
			return noItem;
		const auto step = bytes.first(width);
		if (!finiteNumber(code, step) ||
		    compareNumbers(code, step, std::span{zero}.first(width)) <= 0)
			return noItem;
		return width;
	}
	if (tag == decimalsTag) {
		// One byte, 0 to 9, for a float or a double.
		const auto code = numberCode(tables, id);
		return (code == ScalarCode::F32 || code == ScalarCode::F64) && !bytes.empty() &&
		               std::to_integer<unsigned>(bytes[0]) <= maxDecimals
		           ? 1
		           : noItem;
	}
	const auto* type = tables.type(id);
	if (!type || bytes.size() < type->wireBytes ||
	    !validValue(tables, id, bytes.first(type->wireBytes)))
		return noItem;
	return type->wireBytes;
}

// A default inside its range: each number of the value, element by element.
[[nodiscard]] inline bool defaultInside(const LimitTypes& tables, TypeId id,
                                        std::span<const std::byte> range,
                                        std::span<const std::byte> value) noexcept
{
	const auto code = numberCode(tables, id);
	const auto width = scalarBytes(code);
	const auto low = range.first(width), high = range.subspan(width, width);
	for (std::size_t at = 0; at + width <= value.size(); at += width) {
		const auto number = value.subspan(at, width);
		if (compareNumbers(code, number, low) < 0 || compareNumbers(code, number, high) > 0)
			return false;
	}
	return true;
}

// One attribute of an area, already checked for its shape.
struct Attribute {
	std::uint8_t tag = 0;
	std::span<const std::byte> value{};
};

template<class Visit>
inline void forEachAttribute(std::span<const std::byte> area, Visit&& visit) noexcept
{
	std::size_t at = 0;
	while (at + 5 <= area.size()) {
		const auto tag = std::to_integer<std::uint8_t>(area[at]);
		const auto length = static_cast<std::size_t>(littleEndian(area.subspan(at + 1, 4)));
		if (length > area.size() - at - 5)
			return;
		if (!visit(Attribute{tag, area.subspan(at + 5, length)}))
			return;
		at += 5 + length;
	}
}

// Whether an area holds a tag of a value, or Ask: each has records that may not carry it.
[[nodiscard]] inline bool holdsValueTag(std::span<const std::byte> area) noexcept
{
	bool found = false;
	forEachAttribute(area, [&](const Attribute& attribute) {
		found = valueTag(attribute.tag);
		return !found;
	});
	return found;
}

[[nodiscard]] inline bool holdsAsk(std::span<const std::byte> area) noexcept
{
	bool found = false;
	forEachAttribute(area, [&](const Attribute& attribute) {
		found = attribute.tag == askTag;
		return !found;
	});
	return found;
}

// The tags of a value on a Field record: each value is one item of the Field's type.
[[nodiscard]] inline bool validFieldArea(const LimitTypes& tables, TypeId id,
                                         std::span<const std::byte> area) noexcept
{
	bool valid = true;
	std::span<const std::byte> range{}, value{};
	const auto* type = tables.type(id);
	forEachAttribute(area, [&](const Attribute& attribute) {
		if (!valueTag(attribute.tag))
			return true; // another advisory or application tag: skipped
		if (!type || (attribute.tag == defaultTag && type->kind == TypeKind::Struct) ||
		    itemSize(tables, attribute.tag, id, attribute.value) != attribute.value.size()) {
			valid = false;
			return false;
		}
		if (attribute.tag == rangeTag)
			range = attribute.value;
		else if (attribute.tag == defaultTag)
			value = attribute.value;
		return true;
	});
	return valid && !holdsAsk(area) &&
	       (range.empty() || value.empty() || defaultInside(tables, id, range, value));
}

// The member bitmap of a struct tag: ceil(count / 8) bytes, no bit past the
// last member, at least one bit set. Returns its size, or 0.
[[nodiscard]] inline std::size_t bitmapSize(std::uint32_t count,
                                            std::span<const std::byte> value) noexcept
{
	const std::size_t size = (count + 7) / 8;
	if (size == 0 || value.size() < size)
		return 0;
	bool any = false;
	for (std::size_t i = 0; i < size; ++i) {
		const auto bits = std::to_integer<std::uint8_t>(value[i]);
		any = any || bits != 0;
		if (i + 1 == size && count % 8 != 0 && (bits >> (count % 8)) != 0)
			return 0;
	}
	return any ? size : 0;
}

[[nodiscard]] inline bool memberPresent(std::span<const std::byte> bitmap,
                                        std::uint32_t member) noexcept
{
	return ((std::to_integer<std::uint8_t>(bitmap[member / 8]) >> (member % 8)) & 1u) != 0;
}

// The item of one member in a struct tag's value, or empty when the member
// has none. The value is valid (validStructArea checked it).
[[nodiscard]] inline std::span<const std::byte>
memberItem(const LimitTypes& tables, const RuntimeType& type, std::uint8_t tag,
           std::span<const std::byte> value, std::uint32_t member) noexcept
{
	const auto size = bitmapSize(type.memberCount, value);
	if (size == 0 || member >= type.memberCount || !memberPresent(value.first(size), member))
		return {};
	auto rest = value.subspan(size);
	const auto members = tables.members.subspan(type.firstMember, type.memberCount);
	for (std::uint32_t m = 0; m < member; ++m) {
		if (!memberPresent(value.first(size), m))
			continue;
		const auto skip = itemSize(tables, tag, members[m].typeId, rest);
		if (skip == noItem)
			return {};
		rest = rest.subspan(skip);
	}
	const auto own = itemSize(tables, tag, members[member].typeId, rest);
	return own == noItem ? std::span<const std::byte>{} : rest.first(own);
}

// The tags of a value on a Struct Type record: a member bitmap, then one item per
// member set, each fitting that member's type; a member's default inside its range.
[[nodiscard]] inline bool validStructArea(const LimitTypes& tables, const RuntimeType& type,
                                          std::span<const std::byte> area) noexcept
{
	bool valid = true;
	std::span<const std::byte> ranges{}, defaults{};
	const auto members = tables.members.subspan(type.firstMember, type.memberCount);
	forEachAttribute(area, [&](const Attribute& attribute) {
		if (!valueTag(attribute.tag))
			return true;
		const auto size = bitmapSize(type.memberCount, attribute.value);
		if (size == 0) {
			valid = false;
			return false;
		}
		auto rest = attribute.value.subspan(size);
		for (std::uint32_t m = 0; m < type.memberCount; ++m) {
			if (!memberPresent(attribute.value.first(size), m))
				continue;
			const auto item = itemSize(tables, attribute.tag, members[m].typeId, rest);
			if (item == noItem) {
				valid = false;
				return false;
			}
			rest = rest.subspan(item);
		}
		if (!rest.empty()) {
			valid = false;
			return false;
		}
		if (attribute.tag == rangeTag)
			ranges = attribute.value;
		else if (attribute.tag == defaultTag)
			defaults = attribute.value;
		return true;
	});
	if (!valid || holdsAsk(area))
		return false;
	if (ranges.empty() || defaults.empty())
		return true;
	for (std::uint32_t m = 0; m < type.memberCount; ++m) {
		const auto range = memberItem(tables, type, rangeTag, ranges, m);
		const auto value = memberItem(tables, type, defaultTag, defaults, m);
		if (!range.empty() && !value.empty() &&
		    !defaultInside(tables, members[m].typeId, range, value))
			return false;
	}
	return true;
}

// An Enum or Array Type record carries none of them.
[[nodiscard]] inline bool validPlainArea(std::span<const std::byte> area) noexcept
{
	return !holdsValueTag(area) && !holdsAsk(area);
}

// A Command's or a Service's own record: no word of a value, for its arguments' ride on the
// request struct; and Ask, whose value is the whole text, at most 120 bytes of it.
[[nodiscard]] inline bool validCallArea(std::span<const std::byte> area) noexcept
{
	bool valid = true;
	forEachAttribute(area, [&](const Attribute& attribute) {
		if (attribute.tag == askTag)
			valid = attribute.value.size() <= maxAskBytes && plainText(textOf(attribute.value));
		else
			valid = !valueTag(attribute.tag);
		return valid;
	});
	return valid;
}

} // namespace telemetry::runtime::detail

namespace telemetry::runtime {

inline Result<ValueLimits> RuntimeSchema::limits(std::string_view path) const noexcept
{
	if (!valid())
		return {Status::Stale, {}};
	std::size_t end = 0;
	const auto* found = locate(path, end);
	if (!found)
		return {Status::InvalidPath, {}};
	return limitsFrom(found->typeId, path.substr(end),
	                  found->category == descriptor::Category::Field ? found : nullptr);
}

inline Result<ValueLimits> RuntimeSchema::limits(TypeId type,
                                                 std::string_view member) const noexcept
{
	if (!valid())
		return {Status::Stale, {}};
	if (type >= owner_->counts_.types)
		return {Status::InvalidPath, {}};
	return limitsFrom(type, member, nullptr);
}

inline AskBefore RuntimeSchema::askBefore(const RuntimeEndpoint& endpoint) const noexcept
{
	AskBefore result;
	if (!valid() || endpoint.category == descriptor::Category::Field)
		return result;
	detail::forEachAttribute(
	    owner_->bytes_.subspan(endpoint.attributeOffset, endpoint.attributeBytes),
	    [&](const detail::Attribute& attribute) {
		    if (attribute.tag != detail::askTag)
			    return true;
		    result = {true, detail::textOf(attribute.value)};
		    return false;
	    });
	return result;
}

inline Result<AskBefore> RuntimeSchema::askBefore(std::string_view path) const noexcept
{
	if (!valid())
		return {Status::Stale, {}};
	const auto* found = findEndpoint(path);
	if (!found)
		return {Status::InvalidPath, {}};
	return {Status::Ok, askBefore(*found)};
}

inline Result<ValueLimits> RuntimeSchema::limitsFrom(TypeId start, std::string_view rest,
                                                     const RuntimeEndpoint* own) const noexcept
{
	const detail::LimitTypes tables{owner_->types_.first(owner_->counts_.types),
	                                owner_->members_.first(owner_->counts_.members),
	                                owner_->enums_.first(owner_->counts_.enumEntries)};
	// Walk .member and [i]: the items belong to the last member named (in its
	// struct's record) or, with no member, to the Field's own record.
	TypeId current = start;
	const RuntimeType* holder = nullptr;
	std::uint32_t member = 0;
	// An element's default is its part of the member's: the offset adds up
	// through nested arrays.
	bool element = false;
	std::uint64_t elementOffset = 0;
	while (!rest.empty()) {
		const auto* type = tables.type(current);
		if (!type)
			return {Status::InvalidPath, {}};
		if (rest.front() == '[') {
			std::size_t at = 1;
			std::uint64_t index = 0;
			while (at < rest.size() && rest[at] >= '0' && rest[at] <= '9' && index <= 0xffffffffu)
				index = index * 10 + static_cast<unsigned>(rest[at++] - '0');
			if (at == 1 || at >= rest.size() || rest[at] != ']')
				return {Status::InvalidPath, {}};
			if (type->kind != TypeKind::Array)
				return {Status::TypeMismatch, {}};
			if (index >= type->elementCount)
				return {Status::IndexOutOfRange, {}};
			const auto* elementType = tables.type(type->relatedTypeId);
			if (!elementType)
				return {Status::InvalidPath, {}};
			current = type->relatedTypeId;
			element = true;
			elementOffset += index * elementType->wireBytes;
			rest.remove_prefix(at + 1);
			if (!rest.empty() && rest.front() == '.')
				rest.remove_prefix(1);
			continue;
		}
		if (rest.front() == '.')
			rest.remove_prefix(1);
		std::size_t at = 0;
		while (at < rest.size() && rest[at] != '.' && rest[at] != '[')
			++at;
		if (at == 0)
			return {Status::InvalidPath, {}};
		if (type->kind != TypeKind::Struct)
			return {Status::TypeMismatch, {}};
		const auto name = rest.substr(0, at);
		const auto members = tables.members.subspan(type->firstMember, type->memberCount);
		std::uint32_t index = 0;
		while (index < members.size() && members[index].name != name)
			++index;
		if (index == members.size())
			return {Status::MemberNotFound, {}};
		holder = type;
		member = index;
		current = members[index].typeId;
		element = false;
		elementOffset = 0;
		rest.remove_prefix(at);
		if (!rest.empty() && rest.front() == '.')
			rest.remove_prefix(1);
	}
	ValueLimits result;
	result.type = current;
	const bool fieldLevel = holder == nullptr;
	if (fieldLevel && !own)
		return {Status::Ok, result};
	const auto attributeOffset = fieldLevel ? own->attributeOffset : holder->attributeOffset;
	const auto attributeBytes = fieldLevel ? own->attributeBytes : holder->attributeBytes;
	if (attributeBytes == 0)
		return {Status::Ok, result};
	// The type the items are written for: the Field's or the member's, an
	// array's items applying to each element.
	const auto itemType =
	    fieldLevel ? own->typeId : tables.members[holder->firstMember + member].typeId;
	const auto area = owner_->bytes_.subspan(attributeOffset, attributeBytes);
	detail::forEachAttribute(area, [&](const detail::Attribute& attribute) {
		if (!detail::valueTag(attribute.tag))
			return true;
		const auto item = fieldLevel ? attribute.value
		                             : detail::memberItem(tables, *holder, attribute.tag,
		                                                  attribute.value, member);
		if (item.empty())
			return true;
		if (attribute.tag == detail::rangeTag) {
			result.number = detail::numberCode(tables, itemType);
			const auto width = detail::scalarBytes(result.number);
			result.low = item.first(width);
			result.high = item.subspan(width, width);
		} else if (attribute.tag == detail::unitTag) {
			(void)detail::unitItem(item, &result.unit);
		} else if (attribute.tag == detail::stepTag) {
			result.number = detail::numberCode(tables, itemType);
			result.step = item.first(detail::scalarBytes(result.number));
		} else if (attribute.tag == detail::decimalsTag) {
			result.decimals = std::to_integer<std::int8_t>(item[0]);
		} else if (element) {
			const auto* elementType = tables.type(current);
			if (elementType && elementOffset + elementType->wireBytes <= item.size())
				result.defaultValue =
				    item.subspan(static_cast<std::size_t>(elementOffset), elementType->wireBytes);
		} else {
			result.defaultValue = item;
		}
		return true;
	});
	return {Status::Ok, result};
}

} // namespace telemetry::runtime

#endif
