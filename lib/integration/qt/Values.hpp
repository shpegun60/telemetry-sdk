/*
 * @file Values.hpp
 * @brief A device's values as Qt holds them: decoded into a QVariant, encoded from one.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * The shapes, both ways: a number (qint64, quint64 or double), a bool, an
 * enum's name (its number when the device names none), a struct as a
 * QVariantMap of its members, an array as a QVariantList. Encoding also
 * takes text where a number, a bool or an enum is expected - "1.5", "0x10",
 * "true", "Run" - so a value typed by a person is written as it reads.
 */
#ifndef TELEMETRY_INTEGRATION_QT_VALUES_HPP
#define TELEMETRY_INTEGRATION_QT_VALUES_HPP
#pragma once

#include <telemetry/runtime/DynamicValueView.hpp>

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QVariant>

namespace telemetry::integration::qt {

// The value a view holds, as a QVariant; invalid when the view is.
[[nodiscard]] QVariant toVariant(const runtime::DynamicValueView& value);

// Encodes value as the canonical wire bytes of type into out. False, with out
// left as it was and problem saying why in English (a clause that fits after
// a colon), when value does not fit: a number out of the type's range or not
// whole for an integer, a name the enum does not have, a struct without one
// of its members or with one it does not have, an array of another length.
//   encodeValue(schema, field.typeId, QVariantMap{{"Gain", 1.5}, {"Mode", "Run"}}, bytes)
[[nodiscard]] bool encodeValue(const runtime::RuntimeSchema& schema, TypeId type,
                               const QVariant& value, QByteArray& out, QString* problem = nullptr);

} // namespace telemetry::integration::qt

#endif // TELEMETRY_INTEGRATION_QT_VALUES_HPP
