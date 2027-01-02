/*
 * @file DescriptionChanges.cpp
 * @brief Two parsed descriptions held against each other, each pair of struct types once.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * tools/telemetry_codegen/changes.py says the same rows when a program is
 * built; tests/device_types holds the two to each other.
 */
#include <integration/qt/DescriptionChanges.hpp>
#include <QtCore/QSet>
#include <telemetry/runtime/OwnedSchema.hpp>
#include <telemetry/runtime/detail/LimitAreas.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace telemetry::integration::qt {
namespace {
namespace area = runtime::detail;
using descriptor::Category;
using What = DescriptionChange::What;
using Bytes = std::span<const std::byte>;

// Longer lists and texts are cut: a row is read by a person.
constexpr std::uint32_t shownItems = 8, shownOfMore = 4;
constexpr qsizetype shownText = 160;

QString utf8(std::string_view text)
{
	return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

bool sameBytes(Bytes a, Bytes b)
{
	return std::equal(a.begin(), a.end(), b.begin(), b.end());
}

// A name may hold any character; one that is not a printed one is shown as its code.
QString visible(const QString& text)
{
	QString shown;
	for (const auto code : text.toUcs4()) {
		if (QChar::isPrint(code) && code != 0x2028 && code != 0x2029)
			shown += QString::fromUcs4(reinterpret_cast<const char32_t*>(&code), 1);
		else
			shown += QStringLiteral("\\u%1").arg(code, 4, 16, QLatin1Char('0'));
	}
	return shown;
}

template<class Real>
QString realText(Real value, int digits)
{
	if (value != value)
		return QStringLiteral("NaN");
	std::array<char, 400> text{};
	// The shortest decimal that reads back to the same value, as the generated
	// constants and the inspect table have it.
	auto end =
	    std::to_chars(text.data(), text.data() + text.size(), value, std::chars_format::scientific)
	        .ptr;
	const auto mark = std::find(text.data(), end, 'e');
	if (mark != end) {
		int exponent = 0;
		(void)std::from_chars(mark + (mark[1] == '+' ? 2 : 1), end, exponent);
		if (exponent >= -4 && exponent < digits)
			end = std::to_chars(text.data(), text.data() + text.size(), value,
			                    std::chars_format::fixed)
			          .ptr;
	}
	return QString::fromLatin1(text.data(), end - text.data());
}

QString numberText(ScalarCode code, Bytes bytes)
{
	const auto bits = area::littleEndian(bytes);
	switch (code) {
		case ScalarCode::Bool:
			return bits ? QStringLiteral("true") : QStringLiteral("false");
		case ScalarCode::F32:
			return realText(std::bit_cast<float>(static_cast<std::uint32_t>(bits)), 9);
		case ScalarCode::F64:
			return realText(std::bit_cast<double>(bits), 17);
		case ScalarCode::S8:
		case ScalarCode::S16:
		case ScalarCode::S32:
		case ScalarCode::S64: {
			const auto shift = 64 - 8 * static_cast<int>(area::scalarBytes(code));
			return QString::number(static_cast<qint64>(bits << shift) >> shift);
		}
		default:
			return QString::number(bits);
	}
}

const char* scalarName(ScalarCode code)
{
	static constexpr const char* names[] = {"()",  "bool", "u8",  "i8",  "u16", "i16",
	                                        "u32", "i32",  "u64", "i64", "f32", "f64"};
	const auto index = static_cast<std::size_t>(code);
	return index < std::size(names) ? names[index] : "?";
}

// What a device declares for one value: each as the descriptor has it, empty when it does not. It is
// read by the types of the same description, never by those of the other: the two may give one name
// another number of bytes.
struct Limits {
	Bytes range, unit, step, decimals, byDefault;
};

// One description, parsed, with its endpoints by their path.
class Side {
public:
	explicit Side(const QByteArray& bytes)
	    : owned_({reinterpret_cast<const std::byte*>(bytes.constData()),
	              static_cast<std::size_t>(bytes.size())})
	{
		if (!owned_)
			return;
		for (const auto category : {Category::Field, Category::Command, Category::Service})
			for (const auto& endpoint : schema().endpoints(category)) {
				std::string path(schema().endpointPath(endpoint, {}), '\0');
				(void)schema().endpointPath(endpoint, path);
				byPath_[path].push_back(static_cast<std::uint32_t>(endpoints_.size()));
				endpoints_.push_back({std::move(path), &endpoint});
			}
	}

	struct Named {
		std::string path;
		const runtime::RuntimeEndpoint* endpoint;
	};

	const runtime::RuntimeSchema& schema() const
	{
		return owned_.schema();
	}

	QString problem() const
	{
		if (owned_)
			return {};
		return owned_.result().error == runtime::ParseError::Version
		           ? utf8(runtime::versionRefusal)
		           : QStringLiteral("it is not a description a device gives (error %1)")
		                 .arg(static_cast<unsigned>(owned_.result().error));
	}

	const std::vector<Named>& endpoints() const
	{
		return endpoints_;
	}

	// The one at a path: of this kind when there are several (a flat descriptor), else the first.
	const Named* find(const std::string& path, Category category, std::uint32_t* index) const
	{
		const auto found = byPath_.find(path);
		if (found == byPath_.end())
			return nullptr;
		auto at = found->second.front();
		for (const auto each : found->second)
			if (endpoints_[each].endpoint->category == category) {
				at = each;
				break;
			}
		*index = at;
		return &endpoints_[at];
	}

	const runtime::RuntimeType& type(TypeId id) const
	{
		return *schema().type(id);
	}

	// The type inside every array level.
	TypeId innermost(TypeId id) const
	{
		while (type(id).kind == TypeKind::Array)
			id = type(id).relatedTypeId;
		return id;
	}

	Bytes attributes(std::uint32_t offset, std::uint32_t size) const
	{
		return schema().descriptor().subspan(offset, size);
	}

	Limits fieldLimits(const runtime::RuntimeEndpoint& endpoint) const
	{
		Limits limits;
		if (endpoint.category == Category::Field)
			area::forEachAttribute(attributes(endpoint.attributeOffset, endpoint.attributeBytes),
			                       [&](const area::Attribute& attribute) {
				                       put(limits, attribute.tag, attribute.value);
				                       return true;
			                       });
		return limits;
	}

	std::vector<Limits> memberLimits(const runtime::RuntimeType& type) const
	{
		std::vector<Limits> limits(type.memberCount);
		area::forEachAttribute(
		    attributes(type.attributeOffset, type.attributeBytes),
		    [&](const area::Attribute& attribute) {
			    if (!area::valueTag(attribute.tag))
				    return true;
			    const area::LimitTypes tables = lists();
			    // The items stand one after another, for the members the bitmap names.
			    auto rest = attribute.value.subspan((type.memberCount + 7) / 8);
			    for (std::uint32_t member = 0; member < type.memberCount; ++member)
				    if (area::memberPresent(attribute.value, member)) {
					    const auto size =
					        area::itemSize(tables, attribute.tag,
					                       tables.members[type.firstMember + member].typeId, rest);
					    put(limits[member], attribute.tag, rest.first(size));
					    rest = rest.subspan(size);
				    }
			    return true;
		    });
		return limits;
	}

	// A record's attributes that are not the SDK's own: an application's, or a newer SDK's.
	Bytes other(std::uint32_t offset, std::uint32_t size) const
	{
		Bytes found;
		const auto all = attributes(offset, size);
		area::forEachAttribute(all, [&](const area::Attribute& attribute) {
			// Tags ascend, so what is past the SDK's is the end of the area.
			if (attribute.tag <= area::decimalsTag)
				return true;
			found = all.subspan(static_cast<std::size_t>(attribute.value.data() - all.data()) - 5);
			return false;
		});
		return found;
	}

	// A type in a word or two: "f32", "u8[4]", "adc::Mode", "a struct".
	QString typeText(TypeId id) const
	{
		const auto& of = type(id);
		switch (of.kind) {
			case TypeKind::Void:
				return QStringLiteral("nothing");
			case TypeKind::Scalar:
				return QLatin1String(scalarName(of.scalarCode));
			case TypeKind::Array:
				return typeText(of.relatedTypeId) + QStringLiteral("[%1]").arg(of.elementCount);
			case TypeKind::Enum:
				return of.name.empty() ? QStringLiteral("a list of names") : utf8(of.name);
			case TypeKind::Struct:
				break;
		}
		return of.name.empty() ? QStringLiteral("a struct") : utf8(of.name);
	}

	// What it is as a whole: "f32", "a Command", "a Service that takes a struct".
	QString endpointText(const runtime::RuntimeEndpoint& endpoint) const
	{
		if (endpoint.category == Category::Field)
			return typeText(endpoint.typeId);
		auto text = endpoint.category == Category::Command ? QStringLiteral("a Command")
		                                                   : QStringLiteral("a Service");
		if (endpoint.typeId)
			text += QStringLiteral(" that takes ") + typeText(endpoint.typeId);
		if (endpoint.category == Category::Service)
			text += (endpoint.typeId ? QStringLiteral(" and answers ")
			                         : QStringLiteral(" that answers ")) +
			        typeText(endpoint.responseTypeId);
		return text;
	}

	// An enum's list, each as "Auto (1)", made once. The number is part of it as it reads: the bits
	// of -1 are others in another size.
	const QStringList& names(TypeId id) const
	{
		const auto [found, added] = names_.try_emplace(id);
		if (added)
			for (const auto& entry : schema().enumEntries(id))
				found->second.append(entryText(type(id), entry));
		return found->second;
	}

	// The list in words; of a long one how many, and those the other lacks.
	static QString namesText(const QStringList& entries, const QStringList& other)
	{
		const bool whole = entries.size() <= shownItems;
		const QSet<QString> there(other.cbegin(), other.cend());
		QStringList names;
		for (const auto& entry : entries) {
			if (whole || !there.contains(entry))
				names.append(entry);
			if (!whole && names.size() == shownOfMore)
				break;
		}
		const auto text = names.join(QStringLiteral(", "));
		return whole             ? text
		       : names.isEmpty() ? QStringLiteral("%1 names").arg(entries.size())
		                         : QStringLiteral("%1 names with %2").arg(entries.size()).arg(text);
	}

	QString unitText(Bytes item) const
	{
		std::string_view text;
		(void)area::unitItem(item, &text);
		return utf8(text);
	}

	QString rangeText(TypeId id, Bytes item) const
	{
		if (item.empty())
			return {};
		const auto code = number(id);
		const auto width = area::scalarBytes(code);
		return numberText(code, item.first(width)) + QStringLiteral(" to ") +
		       numberText(code, item.subspan(width, width));
	}

	QString stepText(TypeId id, Bytes item) const
	{
		return item.empty() ? QString{} : numberText(number(id), item);
	}

	static QString decimalsText(Bytes item)
	{
		if (item.empty())
			return {};
		const auto count = std::to_integer<int>(item[0]);
		return count == 1 ? QStringLiteral("1 decimal") : QStringLiteral("%1 decimals").arg(count);
	}

	// What is asked before a Command: the device's sentence in quotes, or yes without one.
	QString askText(const runtime::RuntimeEndpoint& endpoint) const
	{
		const auto ask = schema().askBefore(endpoint);
		return !ask               ? QString{}
		       : ask.text.empty() ? QStringLiteral("yes")
		                          : QLatin1Char('"') + utf8(ask.text) + QLatin1Char('"');
	}

	// A default as a person writes it: 0.25, Auto (1), [1, 2, 3], {gain: 2, mode: Auto (1)}.
	QString valueText(TypeId id, Bytes bytes) const
	{
		if (bytes.empty())
			return {};
		QString text;
		appendValue(id, bytes, text);
		return text.size() > shownText ? text.left(shownText) + QStringLiteral("...") : text;
	}

	// The type of the numbers a range, a unit and a step are of.
	ScalarCode number(TypeId id) const
	{
		return area::numberCode(lists(), id);
	}

private:
	static void put(Limits& limits, std::uint8_t tag, Bytes item)
	{
		if (tag == area::rangeTag)
			limits.range = item;
		else if (tag == area::unitTag)
			limits.unit = item;
		else if (tag == area::stepTag)
			limits.step = item;
		else if (tag == area::decimalsTag)
			limits.decimals = item;
		else if (tag == area::defaultTag)
			limits.byDefault = item;
	}

	area::LimitTypes lists() const
	{
		return {{schema().type(0), typeCount()}, allMembers(), allEntries()};
	}

	// The schema hands its tables out type by type; the helpers of the limits take them whole.
	std::size_t typeCount() const
	{
		return owned_.result().requirements.types;
	}

	std::span<const runtime::RuntimeMember> allMembers() const
	{
		return whole<runtime::RuntimeMember>(
		    owned_.result().requirements.members,
		    [this](const runtime::RuntimeType& each) {
			    return std::pair{schema().members(each.id), each.firstMember};
		    },
		    members_);
	}

	std::span<const runtime::RuntimeEnumEntry> allEntries() const
	{
		return whole<runtime::RuntimeEnumEntry>(
		    owned_.result().requirements.enumEntries,
		    [this](const runtime::RuntimeType& each) {
			    return std::pair{schema().enumEntries(each.id), each.firstEnum};
		    },
		    entries_);
	}

	template<class Row, class Find>
	std::span<const Row> whole(std::size_t count, Find&& find, const Row*& first) const
	{
		for (std::size_t id = 0; !first && count && id < typeCount(); ++id)
			if (const auto [rows, at] = find(type(static_cast<TypeId>(id))); !rows.empty())
				first = rows.data() - at;
		return first ? std::span<const Row>{first, count} : std::span<const Row>{};
	}

	QString entryText(const runtime::RuntimeType& of, const runtime::RuntimeEnumEntry& entry) const
	{
		std::array<std::byte, 8> code{};
		for (std::size_t i = 0; i < code.size(); ++i)
			code[i] = static_cast<std::byte>(entry.codeBits >> (8 * i));
		return utf8(entry.name) +
		       QStringLiteral(" (%1)").arg(
		           numberText(type(of.relatedTypeId).scalarCode, Bytes{code}.first(of.wireBytes)));
	}

	void appendValue(TypeId id, Bytes bytes, QString& text) const
	{
		if (text.size() > shownText)
			return;
		const auto& of = type(id);
		switch (of.kind) {
			case TypeKind::Void:
				return;
			case TypeKind::Scalar:
				text += numberText(of.scalarCode, bytes);
				return;
			case TypeKind::Enum: {
				const auto code = area::littleEndian(bytes);
				for (const auto& entry : schema().enumEntries(id))
					if (entry.codeBits == code) {
						text += entryText(of, entry);
						return;
					}
				return;
			}
			case TypeKind::Array: {
				const auto element = of.relatedTypeId;
				const std::size_t size = type(element).wireBytes;
				const auto shown = of.elementCount > shownItems ? shownOfMore : of.elementCount;
				text += QLatin1Char('[');
				for (std::uint32_t i = 0; i < shown; ++i) {
					if (i)
						text += QStringLiteral(", ");
					appendValue(element, bytes.subspan(i * size, size), text);
				}
				if (shown != of.elementCount)
					text += QStringLiteral(", ... %1 values").arg(of.elementCount);
				text += QLatin1Char(']');
				return;
			}
			case TypeKind::Struct: {
				text += QLatin1Char('{');
				bool first = true;
				for (const auto& member : schema().members(id)) {
					if (!first)
						text += QStringLiteral(", ");
					first = false;
					text += utf8(member.name) + QStringLiteral(": ");
					appendValue(member.typeId,
					            bytes.subspan(member.wireOffset, type(member.typeId).wireBytes),
					            text);
				}
				text += QLatin1Char('}');
				return;
			}
		}
	}

	const runtime::OwnedSchema owned_;
	std::vector<Named> endpoints_;
	std::unordered_map<std::string, std::vector<std::uint32_t>> byPath_;
	mutable std::unordered_map<TypeId, QStringList> names_;
	mutable const runtime::RuntimeMember* members_ = nullptr;
	mutable const runtime::RuntimeEnumEntry* entries_ = nullptr;
};

class Comparison {
public:
	Comparison(const Side& was, const Side& is, QList<DescriptionChange>& rows)
	    : was_(was), is_(is), rows_(rows)
	{}

	void endpoint(const Side::Named& before, const Side::Named& now)
	{
		const auto& a = *before.endpoint;
		const auto& b = *now.endpoint;
		const auto path = utf8(before.path);
		if (a.category != b.category) {
			row(What::Type, path, kindText(was_, a), kindText(is_, b));
			return;
		}
		// A Command and a Service are told as a whole, with what they take and answer.
		const bool told =
		    a.category != Category::Field && was_.endpointText(a) != is_.endpointText(b);
		if (told)
			row(What::Type, path, was_.endpointText(a), is_.endpointText(b));
		if (a.category == Category::Field) {
			constexpr auto writable = static_cast<std::uint8_t>(descriptor::Capability::Writable);
			if ((a.capabilities ^ b.capabilities) & writable) {
				const auto words = [](std::uint8_t capabilities) {
					return capabilities & writable ? QStringLiteral("read and written")
					                               : QStringLiteral("only read");
				};
				row(What::Access, path, words(a.capabilities), words(b.capabilities));
			}
			value(path, a.typeId, was_.fieldLimits(a), b.typeId, is_.fieldLimits(b));
		} else {
			if (const auto was = was_.askText(a), is = is_.askText(b); was != is)
				row(What::Ask, path, was, is);
			value(path, a.typeId, {}, b.typeId, {}, told);
			if (a.category == Category::Service) {
				answer_ = true;
				value(path, a.responseTypeId, {}, b.responseTypeId, {}, told);
				answer_ = false;
			}
		}
		if (!sameBytes(was_.other(a.attributeOffset, a.attributeBytes),
		               is_.other(b.attributeOffset, b.attributeBytes)))
			row(What::Other, path);
	}

	void row(What what, const QString& path, const QString& was = {}, const QString& is = {},
	         const QString& standsBefore = {})
	{
		rows_.append({what, path, was, is, answer_, standsBefore});
	}

	// One thing of both descriptions, by its place in each.
	struct Both {
		std::uint32_t was, is;
	};

	// The names of what both have, one after another as they stood and as they stand. both is
	// in the old order. Of many only those from the first one that differs: "..., Ki, Kp, ...".
	template<class Name>
	void order(const QString& path, const std::vector<Both>& both, const char* things, Name name)
	{
		auto now = both;
		std::sort(now.begin(), now.end(), [](const Both& a, const Both& b) {
			return a.is < b.is;
		});
		std::size_t first = 0, end = both.size();
		if (both.size() > shownItems) {
			while (both[first].is == now[first].is)
				++first;
			while (both[end - 1].is == now[end - 1].is)
				--end;
			end = std::min<std::size_t>(end, first + shownOfMore);
		}
		const auto text = [&](const std::vector<Both>& all) {
			QStringList names;
			if (first)
				names.append(QStringLiteral("..."));
			for (auto i = first; i != end; ++i)
				names.append(name(all[i].was));
			if (end != all.size())
				names.append(QStringLiteral("..."));
			const auto joined = names.join(QLatin1String(", "));
			return all.size() > shownItems
			           ? joined +
			                 QStringLiteral(" (%1 %2)").arg(all.size()).arg(QLatin1String(things))
			           : joined;
		};
		row(What::Order, path, text(both), text(now));
	}

private:
	// A member of only one of two structs, and the first one after it that both have, if any.
	struct Single {
		std::uint32_t at;
		std::optional<std::uint32_t> next;
	};

	// How the members of two structs go together, found once for each pair of types.
	struct Pairing {
		std::vector<Both> both;
		std::vector<Single> gone, added;
		std::vector<Limits> wasLimits, isLimits;
		bool moved = false;
	};

	static QString kindText(const Side& side, const runtime::RuntimeEndpoint& endpoint)
	{
		return endpoint.category == Category::Field
		           ? QStringLiteral("a value, ") + side.typeText(endpoint.typeId)
		           : side.endpointText(endpoint);
	}

	// A value at a path, then the members of its struct, or of the structs an array holds. told:
	// the path has a row for its types already.
	void value(const QString& path, TypeId a, const Limits& before, TypeId b, const Limits& now,
	           bool told = false)
	{
		const auto wasType = was_.typeText(a), isType = is_.typeText(b);
		const auto innerA = was_.innermost(a), innerB = is_.innermost(b);
		const auto& wasInner = was_.type(innerA);
		const auto& isInner = is_.type(innerB);
		const bool otherType = wasType != isType || wasInner.kind != isInner.kind;
		if (otherType) {
			// A struct and a list of names may have one name.
			if (!told)
				row(What::Type, path, wasType == isType ? kindName(wasInner.kind) : wasType,
				    wasType == isType ? kindName(isInner.kind) : isType);
		} else if (wasInner.kind == TypeKind::Enum && !same(innerA, innerB)) {
			const auto& wasNames = was_.names(innerA);
			const auto& isNames = is_.names(innerB);
			if (wasNames != isNames)
				row(What::Type, path, Side::namesText(wasNames, isNames),
				    Side::namesText(isNames, wasNames));
			else if (!same(wasInner.relatedTypeId, isInner.relatedTypeId))
				row(What::Type, path, was_.typeText(wasInner.relatedTypeId),
				    is_.typeText(isInner.relatedTypeId));
			else
				row(What::Other, path);
		}
		limits(path, a, before, b, now, otherType);
		if (wasInner.kind != TypeKind::Struct || isInner.kind != TypeKind::Struct ||
		    same(innerA, innerB))
			return;
		auto within = path;
		for (auto level = a; was_.type(level).kind == TypeKind::Array;
		     level = was_.type(level).relatedTypeId)
			within += QStringLiteral("[]");
		members(path, within, innerA, innerB);
	}

	void members(const QString& path, const QString& within, TypeId a, TypeId b)
	{
		const auto& pairing = pair(a, b);
		const auto wasMembers = was_.schema().members(a), isMembers = is_.schema().members(b);
		const auto at = [&within](const runtime::RuntimeMember& member) {
			return within + QLatin1Char('.') + utf8(member.name);
		};
		for (const auto& both : pairing.both)
			value(at(wasMembers[both.was]), wasMembers[both.was].typeId,
			      pairing.wasLimits[both.was], isMembers[both.is].typeId,
			      pairing.isLimits[both.is]);
		const auto next = [](const auto& members, const Single& single) {
			return single.next ? utf8(members[*single.next].name) : QString{};
		};
		for (const auto& gone : pairing.gone)
			row(What::Gone, at(wasMembers[gone.at]), was_.typeText(wasMembers[gone.at].typeId), {},
			    next(wasMembers, gone));
		for (const auto& added : pairing.added)
			row(What::Added, at(isMembers[added.at]), {}, is_.typeText(isMembers[added.at].typeId),
			    next(isMembers, added));
		if (pairing.moved)
			order(path, pairing.both, "members", [&](std::uint32_t at) {
				return utf8(wasMembers[at].name);
			});
		const auto& x = was_.type(a);
		const auto& y = is_.type(b);
		if (!sameBytes(was_.other(x.attributeOffset, x.attributeBytes),
		               is_.other(y.attributeOffset, y.attributeBytes)))
			row(What::Other, path);
	}

	void limits(const QString& path, TypeId a, const Limits& before, TypeId b, const Limits& now,
	            bool otherType)
	{
		if (!sameBytes(before.unit, now.unit))
			row(What::Unit, path, was_.unitText(before.unit), is_.unitText(now.unit));
		// What is written tells, and each side writes its own bytes by its own types.
		const auto compare = [&](What what, Bytes x, Bytes y, auto text) {
			const auto was = text(was_, a, x), is = text(is_, b, y);
			if (was != is)
				row(what, path, was, is);
			return was == is;
		};
		compare(What::Range, before.range, now.range, [](const Side& side, TypeId id, Bytes item) {
			return side.rangeText(id, item);
		});
		compare(What::Step, before.step, now.step, [](const Side& side, TypeId id, Bytes item) {
			return side.stepText(id, item);
		});
		compare(What::Decimals, before.decimals, now.decimals,
		        [](const Side& side, TypeId, Bytes item) {
			        return side.decimalsText(item);
		        });
		// The default of an array of another length, or of another struct, is another
		// for that reason alone.
		if (otherType &&
		    (was_.type(a).kind != TypeKind::Scalar || is_.type(b).kind != TypeKind::Scalar))
			return;
		const bool alike = compare(What::Default, before.byDefault, now.byDefault,
		                           [](const Side& side, TypeId id, Bytes item) {
			                           return side.valueText(id, item);
		                           });
		// A long one is cut: what is otherwise further on is told, with its place.
		Difference found;
		if (alike && !before.byDefault.empty() && !now.byDefault.empty() &&
		    firstOther(a, before.byDefault, b, now.byDefault, found)) {
			const auto place =
			    QStringLiteral(" at ") + found.place.mid(found.place.startsWith(QLatin1Char('.')));
			row(What::Default, path, found.was + place, found.is + place);
		}
	}

	struct Difference {
		QString place, was, is;
	};

	// The first number or name in which two values differ, and where: "[3].gain". Each goes by its
	// own types and its own bytes. What only one of them has is told as a change of the type.
	bool firstOther(TypeId a, Bytes x, TypeId b, Bytes y, Difference& found)
	{
		if (same(a, b) && sameBytes(x, y))
			return false;
		const auto& of = was_.type(a);
		const auto& to = is_.type(b);
		if (of.kind != to.kind)
			return false;
		if (of.kind == TypeKind::Array) {
			const std::size_t wasSize = was_.type(of.relatedTypeId).wireBytes;
			const std::size_t isSize = is_.type(to.relatedTypeId).wireBytes;
			for (std::uint32_t i = 0; i < std::min(of.elementCount, to.elementCount); ++i)
				if (firstOther(of.relatedTypeId, x.subspan(i * wasSize, wasSize), to.relatedTypeId,
				               y.subspan(i * isSize, isSize), found)) {
					found.place.prepend(QStringLiteral("[%1]").arg(i));
					return true;
				}
			return false;
		}
		if (of.kind == TypeKind::Struct) {
			const auto wasMembers = was_.schema().members(a), isMembers = is_.schema().members(b);
			for (const auto& both : pair(a, b).both) {
				const auto& p = wasMembers[both.was];
				const auto& q = isMembers[both.is];
				if (firstOther(p.typeId, x.subspan(p.wireOffset, was_.type(p.typeId).wireBytes),
				               q.typeId, y.subspan(q.wireOffset, is_.type(q.typeId).wireBytes),
				               found)) {
					found.place.prepend(QLatin1Char('.') + utf8(p.name));
					return true;
				}
			}
			return false;
		}
		found = {{}, was_.valueText(a, x), is_.valueText(b, y)};
		return found.was != found.is;
	}

	// Whether two types are the same to the last limit, whatever their numbers are.
	bool same(TypeId a, TypeId b)
	{
		const auto key = std::uint64_t{a} << 32 | b;
		if (const auto known = same_.find(key); known != same_.end())
			return known->second;
		const bool found = compareTypes(was_.type(a), is_.type(b));
		same_.emplace(key, found);
		return found;
	}

	bool compareTypes(const runtime::RuntimeType& a, const runtime::RuntimeType& b)
	{
		if (a.kind != b.kind || a.wireBytes != b.wireBytes || a.name != b.name ||
		    !sameBytes(was_.attributes(a.attributeOffset, a.attributeBytes),
		               is_.attributes(b.attributeOffset, b.attributeBytes)))
			return false;
		switch (a.kind) {
			case TypeKind::Void:
				return true;
			case TypeKind::Scalar:
				return a.scalarCode == b.scalarCode;
			case TypeKind::Array:
				return a.elementCount == b.elementCount && same(a.relatedTypeId, b.relatedTypeId);
			case TypeKind::Enum:
				return same(a.relatedTypeId, b.relatedTypeId) &&
				       was_.names(a.id) == is_.names(b.id);
			case TypeKind::Struct: {
				const auto x = was_.schema().members(a.id), y = is_.schema().members(b.id);
				return std::equal(x.begin(), x.end(), y.begin(), y.end(),
				                  [this](const auto& p, const auto& q) {
					                  return p.name == q.name && same(p.typeId, q.typeId);
				                  });
			}
		}
		return false;
	}

	const Pairing& pair(TypeId a, TypeId b)
	{
		auto& found = pairings_[std::uint64_t{a} << 32 | b];
		if (found)
			return *found;
		found = std::make_unique<Pairing>();
		auto& pairing = *found;
		const auto x = was_.schema().members(a), y = is_.schema().members(b);
		std::unordered_map<std::string_view, std::uint32_t> now;
		for (std::uint32_t i = 0; i < y.size(); ++i)
			now.emplace(y[i].name, i);
		std::vector<bool> stays(x.size()), taken(y.size());
		std::uint32_t last = 0;
		for (std::uint32_t i = 0; i < x.size(); ++i) {
			const auto at = now.find(x[i].name);
			if (at == now.end())
				continue;
			pairing.moved = pairing.moved || at->second < last;
			last = std::max(last, at->second);
			stays[i] = taken[at->second] = true;
			pairing.both.push_back({i, at->second});
		}
		pairing.gone = singles(stays);
		pairing.added = singles(taken);
		pairing.wasLimits = was_.memberLimits(was_.type(a));
		pairing.isLimits = is_.memberLimits(is_.type(b));
		return pairing;
	}

	// Those that are not in both, in their order.
	static std::vector<Single> singles(const std::vector<bool>& inBoth)
	{
		std::vector<Single> found;
		std::optional<std::uint32_t> next;
		for (auto i = static_cast<std::uint32_t>(inBoth.size()); i-- > 0;)
			if (inBoth[i])
				next = i;
			else
				found.push_back({i, next});
		std::reverse(found.begin(), found.end());
		return found;
	}

	static QString kindName(TypeKind kind)
	{
		switch (kind) {
			case TypeKind::Void:
				return QStringLiteral("nothing");
			case TypeKind::Scalar:
				return QStringLiteral("a number");
			case TypeKind::Enum:
				return QStringLiteral("a list of names");
			case TypeKind::Struct:
				return QStringLiteral("a struct");
			case TypeKind::Array:
				break;
		}
		return QStringLiteral("an array");
	}

	const Side& was_;
	const Side& is_;
	QList<DescriptionChange>& rows_;
	bool answer_ = false;
	std::unordered_map<std::uint64_t, bool> same_;
	std::unordered_map<std::uint64_t, std::unique_ptr<Pairing>> pairings_;
};

// The kind, the type and the name without its groups: what is left of a value moved to another group.
std::string ownName(const Side& side, const Side::Named& named)
{
	return std::to_string(static_cast<unsigned>(named.endpoint->category)) +
	       side.endpointText(*named.endpoint).toStdString() + '/' +
	       std::string(named.endpoint->name);
}
} // namespace

QString DescriptionChange::text() const
{
	const auto of = visible(path) + (answer ? QStringLiteral(" (its answer)") : QString{});
	const auto before = visible(was), now = visible(is);
	// "<of> is in K now, was in °C", "... has no unit now, was in °C", "... is in K now, had no unit".
	const auto changed = [&](const char* verb, const char* thing, const char* in = "") {
		const auto then = before.isEmpty()
		                      ? QStringLiteral(" now, had no ") + QLatin1String(thing)
		                      : QStringLiteral(" now, was ") + QLatin1String(in) + before;
		return of +
		       (now.isEmpty() ? QStringLiteral(" has no ") + QLatin1String(thing)
		                      : QLatin1String(verb) + QLatin1String(in) + now) +
		       then;
	};
	const auto place = [&](const char* stands) {
		return standsBefore.isEmpty() ? QString{} : QLatin1String(stands) + visible(standsBefore);
	};
	const auto asked = [](const QString& text) {
		return text == QLatin1String("yes") ? QStringLiteral("without a sentence") : text;
	};
	switch (what) {
		case What::Added:
			return of + QStringLiteral(" is new") + place(" and stands before ");
		case What::Gone:
			return of + QStringLiteral(" is gone") + place(" and stood before ");
		case What::Type:
		case What::Access:
			return changed(" is ", "type");
		case What::Ask:
			if (now.isEmpty())
				return of + QStringLiteral(" does not ask before it runs now");
			if (!before.isEmpty())
				return of + QStringLiteral(" asks ") + asked(now) +
				       QStringLiteral(" before it runs now, was ") + asked(before);
			return of + QStringLiteral(" asks before it runs now") +
			       (now == QLatin1String("yes") ? QString{} : QStringLiteral(": ") + now);
		case What::Unit:
			return changed(" is ", "unit", "in ");
		case What::Range:
			return changed(" has the range ", "range");
		case What::Step:
			return changed(" has the step ", "step");
		case What::Decimals:
			return changed(" is shown ", "number of decimals", "with ");
		case What::Default:
			return changed(" has the default ", "default");
		case What::Order:
			return changed(path.isEmpty() ? "the same things stand in the order "
			                              : " has its members in the order ",
			               "order");
		case What::Other:
			break;
	}
	return path.isEmpty() ? QStringLiteral("something else in the description is another")
	                      : of + QStringLiteral(" has another attribute of the application's own");
}

QStringList DescriptionChanges::lines() const
{
	QStringList lines;
	lines.reserve(rows.size());
	for (const auto& row : rows)
		lines.append(row.text());
	return lines;
}

DescriptionChanges descriptionChanges(const QByteArray& before, const QByteArray& now)
{
	DescriptionChanges changes;
	if (before == now)
		return changes;
	const Side was{before}, is{now};
	changes.problem = was.problem().isEmpty() ? is.problem() : was.problem();
	if (!changes.problem.isEmpty())
		return changes;

	Comparison comparison{was, is, changes.rows};
	std::vector<bool> taken(is.endpoints().size());
	std::vector<const Side::Named*> gone;
	std::vector<Comparison::Both> both;
	std::uint32_t last = 0;
	bool moved = false;
	for (std::uint32_t i = 0; i < was.endpoints().size(); ++i) {
		const auto& named = was.endpoints()[i];
		std::uint32_t at = 0;
		const auto* found = is.find(named.path, named.endpoint->category, &at);
		if (!found || taken[at]) {
			gone.push_back(&named);
			comparison.row(What::Gone, utf8(named.path), was.endpointText(*named.endpoint));
			continue;
		}
		taken[at] = true;
		// One that became a Command stands among those: that is the row it has.
		if (found->endpoint->category == named.endpoint->category) {
			moved = moved || at < last;
			last = std::max(last, at);
			both.push_back({i, at});
		}
		comparison.endpoint(named, *found);
	}
	std::unordered_map<std::string, std::size_t> elsewhere;
	for (std::uint32_t i = 0; i < taken.size(); ++i)
		if (!taken[i]) {
			const auto& named = is.endpoints()[i];
			comparison.row(What::Added, utf8(named.path), {}, is.endpointText(*named.endpoint));
			++elsewhere[ownName(is, named)];
		}
	if (moved)
		comparison.order({}, both, "things", [&](std::uint32_t at) {
			return utf8(was.endpoints()[at].path);
		});
	if (changes.rows.isEmpty())
		comparison.row(What::Other, {});

	// A group that was given another name takes its values along.
	auto there = was.endpoints().size() - gone.size();
	for (const auto* named : gone)
		if (const auto found = elsewhere.find(ownName(was, *named));
		    found != elsewhere.end() && found->second) {
			--found->second;
			++there;
		}
	changes.otherDevice = 2 * there < was.endpoints().size();
	return changes;
}
} // namespace telemetry::integration::qt
