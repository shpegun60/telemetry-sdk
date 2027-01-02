/*
 * @file DescriptionChanges.hpp
 * @brief What a device describes otherwise than before: rows to show, and short lines of English.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * May still change.
 *
 *   for (const auto& change : descriptionChanges(types.descriptor, device.descriptor).rows)
 *       say(change.text());      // "room/Limit is in K now, was in °C"
 *
 * It takes two descriptions as the device gives them (/telemetry/descriptor.bin)
 * and needs no connection.
 */
#ifndef TELEMETRY_INTEGRATION_QT_DESCRIPTION_CHANGES_HPP
#define TELEMETRY_INTEGRATION_QT_DESCRIPTION_CHANGES_HPP
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <cstdint>

namespace telemetry::integration::qt {

// One thing that is otherwise. May still change.
struct DescriptionChange {
	enum class What : std::uint8_t {
		// A value, a Command, a Service or a member of a struct that was not
		// there, or is there no more. One with another name is both: nothing
		// says that the two are the same. Where a member stands: standsBefore.
		Added,
		Gone,
		// Another type, another list of names, another kind of thing.
		Type,
		// Whether it can be written.
		Access,
		Unit,
		Range,
		Step,
		Default,
		// The same things one after another in another order: of the device
		// when path is empty, of a struct's members otherwise. was and is are
		// their names, "Kp, Ki, Kd" and "Ki, Kp, Kd", without what is gone or
		// new; of many those that differ first: "..., Ki, Kp, ... (12 members)".
		Order,
		// Something with no words here, as an application's own attribute.
		Other,
		// What came later stands behind it, so the numbers of those before stay.
		//
		// What a person is asked before a Command or a Service is called: was and is
		// are the device's sentence in quotes, or yes without one; empty where it does
		// not ask.
		Ask,
		// How many digits behind the point are shown: "1 decimal".
		Decimals
	};
	What what = What::Other;
	// "room/Limit", a member "room/Settings.target", a member of the structs an
	// array holds "adc/Channels[].gain".
	QString path = {};
	// Both in words: "°C" and "K", "5 to 30" and "278 to 303". Empty where the
	// device says nothing: a unit it did not have, or has no more.
	QString was = {}, is = {};
	// A member of what a Service answers, not of what it is called with.
	bool answer = false;
	// Of a member of a struct that is new or gone: the first member after it that
	// both descriptions have, "target". Empty when none stands after it, and for
	// everything else. It is a place, and does not say that "target" has moved.
	// One new member alone moves all from there on, and so does one gone: C++ that
	// writes the struct in braces may still compile, and its numbers go into other
	// members. But {a, b, c} that is {a, x, c} now has two rows, "b is gone" and
	// "x is new", both before c, and c has not moved. A member keeps its place when
	// as many are new before it as are gone, unless the struct has an Order row too.
	// May still change.
	QString standsBefore = {};

	// The change as one short line in English, with no full stop.
	[[nodiscard]] QString text() const;
};

// Everything that is otherwise, in the order of the first description, the new
// things after it. May still change.
struct DescriptionChanges {
	QList<DescriptionChange> rows;
	// The second is another product, not another firmware of the first: fewer
	// than half of the first's values, Commands and Services are there, under the
	// same path or, in another group, with the same name and type.
	bool otherDevice = false;
	// Why the two cannot be compared, a clause that fits after a colon; empty
	// when they were.
	QString problem;

	// Every row's text().
	[[nodiscard]] QStringList lines() const;
};

// was and is are whole descriptions. No rows when they are the same bytes, and
// at least one when they are not. May still change.
[[nodiscard]] DescriptionChanges descriptionChanges(const QByteArray& was, const QByteArray& is);

} // namespace telemetry::integration::qt
#endif
