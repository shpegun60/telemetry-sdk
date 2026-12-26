/*
 * @file DeviceTypes.hpp
 * @brief The sets of device types a program was built with, and the description each was made from.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * May still change.
 *
 * A program that has types for its device has them for one description of it.
 * The build puts that description into the program (telemetry_device_types()
 * in CMake, or `generate --qt-session`), and it is here from the program's
 * first line on: a ConnectionSession holds every device it connects to
 * against it, with nothing written for that (ConnectionSession::setTypes()).
 */
#ifndef TELEMETRY_INTEGRATION_QT_DEVICE_TYPES_HPP
#define TELEMETRY_INTEGRATION_QT_DEVICE_TYPES_HPP
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QList>
#include <QtCore/QString>

#include <span>

namespace telemetry::integration::qt {

// One set of types: for one device in one firmware. May still change.
struct DeviceTypes {
	// As the program calls it, and the namespace of its types: "thermostat".
	QString name;
	// The device's description they were made from, whole.
	QByteArray descriptor;
	// The file of the project it was read from, so that the description of a
	// device with another firmware can be put there and the program built
	// again. Known in a Debug build only; empty in any other.
	QString source;
};

// This program's sets, by name; empty for a program that uses its devices by
// name. May still change.
[[nodiscard]] QList<DeviceTypes> deviceTypes();

namespace detail {
// The generated Description.cpp has one for its set, as a static object: the set
// is the program's while it lives.
class DeviceTypesEntry {
public:
	DeviceTypesEntry(const char* name, std::span<const unsigned char> descriptor,
	                 const char* source);
	~DeviceTypesEntry();
	DeviceTypesEntry(const DeviceTypesEntry&) = delete;
	DeviceTypesEntry& operator=(const DeviceTypesEntry&) = delete;

private:
	friend QList<DeviceTypes> qt::deviceTypes();

	const DeviceTypes types_;
	DeviceTypesEntry* next_;
};

// Called by every generated device and defined by its Description.cpp alone, so
// that typed code is not linked without the description.
template<class Types>
struct DescriptionOf {
	static void isAPartOfThisProgram() noexcept;
};

// Whether code of this program was built with types, although it calls none of
// them (ConnectionSession.hpp). expectDeviceTypes() says so, and is true.
bool expectDeviceTypes() noexcept;
[[nodiscard]] bool deviceTypesExpected() noexcept;
} // namespace detail
} // namespace telemetry::integration::qt
#endif
