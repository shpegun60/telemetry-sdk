/*
 * @file Values.cpp
 * @brief A device's values as Qt holds them: decoded into a QVariant, encoded from one.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#include <integration/qt/Values.hpp>

#include <QtCore/QVariantList>
#include <QtCore/QVariantMap>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>

namespace telemetry::integration::qt {
namespace {
using runtime::RuntimeSchema;
using runtime::RuntimeType;

[[nodiscard]] bool isSigned(ScalarCode code) noexcept
{
	return code == ScalarCode::S8 || code == ScalarCode::S16 || code == ScalarCode::S32 ||
	       code == ScalarCode::S64;
}

[[nodiscard]] unsigned widthOf(ScalarCode code) noexcept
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

// The little-endian bits of a scalar at offset, zero-extended.
[[nodiscard]] std::uint64_t loadBits(runtime::Input bytes, std::uint32_t offset, unsigned width)
{
	std::uint64_t bits = 0;
	for (unsigned i = 0; i < width; ++i)
		bits |= std::uint64_t{std::to_integer<std::uint8_t>(bytes[offset + i])} << (8 * i);
	return bits;
}

[[nodiscard]] std::int64_t signExtend(std::uint64_t bits, unsigned width) noexcept
{
	if (width >= 8)
		return static_cast<std::int64_t>(bits);
	const auto sign = std::uint64_t{1} << (8 * width - 1);
	return static_cast<std::int64_t>((bits ^ sign) - sign);
}

[[nodiscard]] QVariant scalarVariant(ScalarCode code, std::uint64_t bits)
{
	const auto width = widthOf(code);
	switch (code) {
		case ScalarCode::Bool:
			return QVariant(bits != 0);
		case ScalarCode::F32: {
			const auto raw = static_cast<std::uint32_t>(bits);
			float value = 0;
			std::memcpy(&value, &raw, sizeof value);
			return QVariant(value);
		}
		case ScalarCode::F64: {
			double value = 0;
			std::memcpy(&value, &bits, sizeof value);
			return QVariant(value);
		}
		case ScalarCode::U64:
			return QVariant(static_cast<qulonglong>(bits));
		case ScalarCode::S64:
			return QVariant(static_cast<qlonglong>(bits));
		default:
			if (isSigned(code))
				return QVariant(static_cast<int>(signExtend(bits, width)));
			return QVariant(static_cast<uint>(bits));
	}
}

QVariant decode(const RuntimeSchema& schema, TypeId id, runtime::Input bytes, std::uint32_t offset,
                unsigned depth)
{
	const auto* type = schema.type(id);
	if (!type || depth > Limits::maxTypeDepth ||
	    offset + std::uint64_t{type->wireBytes} > bytes.size())
		return {};
	switch (type->kind) {
		case TypeKind::Void:
			return {};
		case TypeKind::Scalar:
			return scalarVariant(type->scalarCode,
			                     loadBits(bytes, offset, widthOf(type->scalarCode)));
		case TypeKind::Enum: {
			const auto* underlying = schema.type(type->relatedTypeId);
			if (!underlying)
				return {};
			const auto width = widthOf(underlying->scalarCode);
			const auto bits = loadBits(bytes, offset, width);
			for (const auto& entry : schema.enumEntries(id))
				if (entry.codeBits == bits)
					return QString::fromUtf8(entry.name.data(),
					                         static_cast<qsizetype>(entry.name.size()));
			return scalarVariant(underlying->scalarCode, bits);
		}
		case TypeKind::Struct: {
			QVariantMap members;
			for (const auto& member : schema.members(id))
				members.insert(
				    QString::fromUtf8(member.name.data(),
				                      static_cast<qsizetype>(member.name.size())),
				    decode(schema, member.typeId, bytes, offset + member.wireOffset, depth + 1));
			return members;
		}
		case TypeKind::Array: {
			const auto* element = schema.type(type->relatedTypeId);
			if (!element)
				return {};
			QVariantList items;
			items.reserve(static_cast<qsizetype>(type->elementCount));
			for (std::uint32_t i = 0; i < type->elementCount; ++i)
				items.append(
				    decode(schema, element->id, bytes, offset + i * element->wireBytes, depth + 1));
			return items;
		}
	}
	return {};
}

// Encoding: one pass over the type, writing into out at offset.
class Encoder {
public:
	Encoder(const RuntimeSchema& schema, QByteArray& out) : schema_(schema), out_(out)
	{}

	QString problem;

	bool encode(TypeId id, const QVariant& value, std::uint32_t offset, const QString& where,
	            unsigned depth)
	{
		const auto* type = schema_.type(id);
		if (!type || depth > Limits::maxTypeDepth)
			return fail(where, QStringLiteral("the device's type for it is not readable"));
		switch (type->kind) {
			case TypeKind::Void:
				if (value.isValid() && !value.isNull())
					return fail(where, QStringLiteral("it takes no value"));
				return true;
			case TypeKind::Scalar:
				return scalar(type->scalarCode, value, offset, where);
			case TypeKind::Enum:
				return enumeration(*type, value, offset, where);
			case TypeKind::Struct:
				return structure(id, value, offset, where, depth);
			case TypeKind::Array:
				return array(*type, value, offset, where, depth);
		}
		return fail(where, QStringLiteral("the device's type for it is not readable"));
	}

private:
	bool fail(const QString& where, const QString& why)
	{
		problem = where.isEmpty() ? why : where + QStringLiteral(": ") + why;
		return false;
	}

	void store(std::uint64_t bits, unsigned width, std::uint32_t offset)
	{
		for (unsigned i = 0; i < width; ++i)
			out_[static_cast<qsizetype>(offset + i)] = static_cast<char>((bits >> (8 * i)) & 0xff);
	}

	// A whole number from a number or from text (decimal, or 0x for hex).
	static bool whole(const QVariant& value, bool wantSigned, qlonglong& signedValue,
	                  qulonglong& unsignedValue)
	{
		bool ok = false;
		if (value.typeId() == QMetaType::QString || value.typeId() == QMetaType::QByteArray) {
			const auto text = value.toString().trimmed();
			// Base 0 alone would read "010" as eight, as C does.
			const bool hex =
			    QStringView(text)
			        .mid(text.startsWith(QLatin1Char('-')) || text.startsWith(QLatin1Char('+')))
			        .startsWith(QLatin1StringView("0x"), Qt::CaseInsensitive);
			if (wantSigned)
				signedValue = text.toLongLong(&ok, hex ? 0 : 10);
			else
				unsignedValue = text.toULongLong(&ok, hex ? 0 : 10);
			if (ok)
				return true;
			const auto real = text.toDouble(&ok);
			if (!ok || !std::isfinite(real) || std::trunc(real) != real)
				return false;
			if (wantSigned) {
				if (real < -9223372036854775808.0 || real >= 9223372036854775808.0)
					return false;
				signedValue = static_cast<qlonglong>(real);
			} else {
				if (real < 0 || real >= 18446744073709551616.0)
					return false;
				unsignedValue = static_cast<qulonglong>(real);
			}
			return true;
		}
		switch (value.typeId()) {
			case QMetaType::Bool:
				signedValue = value.toBool() ? 1 : 0;
				unsignedValue = static_cast<qulonglong>(signedValue);
				return true;
			case QMetaType::ULongLong:
			case QMetaType::UInt:
			case QMetaType::UShort:
			case QMetaType::UChar:
			case QMetaType::ULong: {
				const auto raw = value.toULongLong(&ok);
				if (!ok)
					return false;
				unsignedValue = raw;
				if (wantSigned) {
					if (raw > static_cast<qulonglong>(std::numeric_limits<qlonglong>::max()))
						return false;
					signedValue = static_cast<qlonglong>(raw);
				}
				return true;
			}
			case QMetaType::LongLong:
			case QMetaType::Int:
			case QMetaType::Short:
			case QMetaType::Char:
			case QMetaType::SChar:
			case QMetaType::Long: {
				const auto raw = value.toLongLong(&ok);
				if (!ok)
					return false;
				signedValue = raw;
				if (!wantSigned) {
					if (raw < 0)
						return false;
					unsignedValue = static_cast<qulonglong>(raw);
				}
				return true;
			}
			case QMetaType::Double:
			case QMetaType::Float: {
				const auto real = value.toDouble();
				if (!std::isfinite(real) || std::trunc(real) != real)
					return false;
				if (wantSigned) {
					if (real < -9223372036854775808.0 || real >= 9223372036854775808.0)
						return false;
					signedValue = static_cast<qlonglong>(real);
				} else {
					if (real < 0 || real >= 18446744073709551616.0)
						return false;
					unsignedValue = static_cast<qulonglong>(real);
				}
				return true;
			}
			default:
				return false;
		}
	}

	bool integer(ScalarCode code, const QVariant& value, std::uint32_t offset, const QString& where)
	{
		const auto width = widthOf(code);
		const bool wantSigned = isSigned(code);
		// Read as signed first, so a negative number for an unsigned type is
		// out of range rather than not a number, then as unsigned for one past
		// the signed range.
		qlonglong s = 0;
		qulonglong u = 0;
		const bool asSigned = whole(value, true, s, u);
		const bool asUnsigned = !asSigned && whole(value, false, s, u);
		if (!asSigned && !asUnsigned)
			return fail(where, QStringLiteral("%1 is not a whole number").arg(shown(value)));
		if (wantSigned) {
			const auto bits = 8 * width;
			const qlonglong low =
			    bits >= 64 ? std::numeric_limits<qlonglong>::min() : -(qlonglong{1} << (bits - 1));
			const qlonglong high = bits >= 64 ? std::numeric_limits<qlonglong>::max()
			                                  : (qlonglong{1} << (bits - 1)) - 1;
			if (asUnsigned)
				return fail(where,
				            QStringLiteral("%1 is outside %2 to %3").arg(u).arg(low).arg(high));
			if (s < low || s > high)
				return fail(where,
				            QStringLiteral("%1 is outside %2 to %3").arg(s).arg(low).arg(high));
			store(static_cast<std::uint64_t>(s), width, offset);
			return true;
		}
		const qulonglong high = width >= 8 ? std::numeric_limits<qulonglong>::max()
		                                   : (qulonglong{1} << (8 * width)) - 1;
		if (asSigned && s < 0)
			return fail(where, QStringLiteral("%1 is outside 0 to %2").arg(s).arg(high));
		if (asSigned)
			u = static_cast<qulonglong>(s);
		if (u > high)
			return fail(where, QStringLiteral("%1 is outside 0 to %2").arg(u).arg(high));
		store(u, width, offset);
		return true;
	}

	bool scalar(ScalarCode code, const QVariant& value, std::uint32_t offset, const QString& where)
	{
		if (code == ScalarCode::Bool) {
			bool flag = false;
			if (value.typeId() == QMetaType::Bool) {
				flag = value.toBool();
			} else if (value.typeId() == QMetaType::QString) {
				const auto text = value.toString().trimmed().toLower();
				if (text == QStringLiteral("true") || text == QStringLiteral("1"))
					flag = true;
				else if (text == QStringLiteral("false") || text == QStringLiteral("0"))
					flag = false;
				else
					return fail(where, QStringLiteral("%1 is not true or false").arg(shown(value)));
			} else {
				qlonglong s = 0;
				qulonglong u = 0;
				if (!whole(value, true, s, u) || (s != 0 && s != 1))
					return fail(where, QStringLiteral("%1 is not true or false").arg(shown(value)));
				flag = s == 1;
			}
			store(flag ? 1 : 0, 1, offset);
			return true;
		}
		if (code == ScalarCode::F32 || code == ScalarCode::F64) {
			bool ok = false;
			double real = 0;
			if (value.typeId() == QMetaType::QString)
				real = value.toString().trimmed().toDouble(&ok);
			else if (value.typeId() != QMetaType::Bool && value.canConvert<double>())
				real = value.toDouble(&ok);
			if (!ok)
				return fail(where, QStringLiteral("%1 is not a number").arg(shown(value)));
			if (code == ScalarCode::F32) {
				const auto narrow = static_cast<float>(real);
				if (std::isfinite(real) && !std::isfinite(narrow))
					return fail(where,
					            QStringLiteral("%1 is too large for a 32-bit float").arg(real));
				std::uint32_t bits = 0;
				std::memcpy(&bits, &narrow, sizeof bits);
				store(bits, 4, offset);
			} else {
				std::uint64_t bits = 0;
				std::memcpy(&bits, &real, sizeof bits);
				store(bits, 8, offset);
			}
			return true;
		}
		return integer(code, value, offset, where);
	}

	bool enumeration(const RuntimeType& type, const QVariant& value, std::uint32_t offset,
	                 const QString& where)
	{
		const auto* underlying = schema_.type(type.relatedTypeId);
		if (!underlying)
			return fail(where, QStringLiteral("the device's type for it is not readable"));
		if (value.typeId() == QMetaType::QString) {
			const auto name = value.toString().trimmed().toUtf8();
			const std::string_view wanted{name.constData(), static_cast<std::size_t>(name.size())};
			for (const auto& entry : schema_.enumEntries(type.id))
				if (entry.name == wanted) {
					store(entry.codeBits, widthOf(underlying->scalarCode), offset);
					return true;
				}
			// A number in text is the enum's value itself.
			qlonglong s = 0;
			qulonglong u = 0;
			if (!whole(value, isSigned(underlying->scalarCode), s, u)) {
				QStringList names;
				for (const auto& entry : schema_.enumEntries(type.id))
					names.append(QString::fromUtf8(entry.name.data(),
					                               static_cast<qsizetype>(entry.name.size())));
				return fail(where, QStringLiteral("%1 is not one of %2")
				                       .arg(shown(value), names.join(QStringLiteral(", "))));
			}
		}
		return integer(underlying->scalarCode, value, offset, where);
	}

	bool structure(TypeId id, const QVariant& value, std::uint32_t offset, const QString& where,
	               unsigned depth)
	{
		if (value.typeId() != QMetaType::QVariantMap)
			return fail(where, QStringLiteral("a struct takes a map of its members"));
		const auto map = value.toMap();
		const auto members = schema_.members(id);
		for (const auto& member : members) {
			const auto name =
			    QString::fromUtf8(member.name.data(), static_cast<qsizetype>(member.name.size()));
			const auto found = map.constFind(name);
			if (found == map.constEnd())
				return fail(where, QStringLiteral("member %1 is missing").arg(name));
			if (!encode(member.typeId, found.value(), offset + member.wireOffset,
			            where.isEmpty() ? name : where + QLatin1Char('.') + name, depth + 1))
				return false;
		}
		if (static_cast<std::size_t>(map.size()) != members.size()) {
			for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
				bool known = false;
				const auto key = it.key().toUtf8();
				for (const auto& member : members)
					known = known ||
					        member.name == std::string_view{key.constData(),
					                                        static_cast<std::size_t>(key.size())};
				if (!known)
					return fail(where, QStringLiteral("there is no member %1").arg(it.key()));
			}
		}
		return true;
	}

	bool array(const RuntimeType& type, const QVariant& value, std::uint32_t offset,
	           const QString& where, unsigned depth)
	{
		if (value.typeId() != QMetaType::QVariantList && value.typeId() != QMetaType::QStringList)
			return fail(
			    where, QStringLiteral("an array takes a list of %1 values").arg(type.elementCount));
		const auto list = value.toList();
		if (static_cast<std::uint64_t>(list.size()) != type.elementCount)
			return fail(where, QStringLiteral("%1 values for an array of %2")
			                       .arg(list.size())
			                       .arg(type.elementCount));
		const auto* element = schema_.type(type.relatedTypeId);
		if (!element)
			return fail(where, QStringLiteral("the device's type for it is not readable"));
		for (std::uint32_t i = 0; i < type.elementCount; ++i)
			if (!encode(element->id, list[static_cast<qsizetype>(i)],
			            offset + i * element->wireBytes, where + QStringLiteral("[%1]").arg(i),
			            depth + 1))
				return false;
		return true;
	}

	static QString shown(const QVariant& value)
	{
		if (value.typeId() == QMetaType::QString)
			return QLatin1Char('"') + value.toString() + QLatin1Char('"');
		if (!value.isValid())
			return QStringLiteral("nothing");
		const auto text = value.toString();
		return text.isEmpty() ? QString::fromLatin1(value.typeName()) : text;
	}

	const RuntimeSchema& schema_;
	QByteArray& out_;
};
} // namespace

QVariant toVariant(const runtime::DynamicValueView& value)
{
	if (!value.valid())
		return {};
	const auto bytes = value.bytes();
	if (!bytes)
		return {};
	// bytes() is the view's own value; decode it from its start.
	return decode(value.schema(), value.typeId(), bytes.value, 0, 0);
}

bool encodeValue(const runtime::RuntimeSchema& schema, TypeId type, const QVariant& value,
                 QByteArray& out, QString* problem)
{
	const auto* found = schema.valid() ? schema.type(type) : nullptr;
	if (!found) {
		if (problem)
			*problem = QStringLiteral("no admitted type to encode with");
		return false;
	}
	QByteArray bytes(static_cast<qsizetype>(found->wireBytes), '\0');
	Encoder encoder{schema, bytes};
	if (!encoder.encode(type, value, 0, {}, 0)) {
		if (problem)
			*problem = encoder.problem;
		return false;
	}
	out = bytes;
	if (problem)
		problem->clear();
	return true;
}

} // namespace telemetry::integration::qt
