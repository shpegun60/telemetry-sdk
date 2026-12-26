/*
 * @file DeviceTypes.cpp
 * @brief The list the generated descriptions join as the program starts.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#include <integration/qt/DeviceTypes.hpp>

#include <algorithm>

namespace telemetry::integration::qt {
namespace {
// Made by the first entry, whichever file's comes first, and gone after the last.
QList<const DeviceTypes*>& entries()
{
	static QList<const DeviceTypes*> all;
	return all;
}
} // namespace

QList<DeviceTypes> deviceTypes()
{
	QList<DeviceTypes> sets;
	for (const auto* entry : std::as_const(entries())) {
		// One description linked twice, into a program and into a library of it, is one set.
		const bool known = std::any_of(sets.cbegin(), sets.cend(), [entry](const auto& set) {
			return set.name == entry->name && set.descriptor == entry->descriptor;
		});
		if (!known)
			sets.append(*entry);
	}
	// Files are initialized in no order of their own.
	std::sort(sets.begin(), sets.end(), [](const auto& a, const auto& b) {
		return a.name < b.name;
	});
	return sets;
}

namespace detail {
namespace {
// Set while the program starts, before anything can connect.
constinit bool expected = false;
} // namespace

bool expectDeviceTypes() noexcept
{
	return expected = true;
}

bool deviceTypesExpected() noexcept
{
	return expected;
}

DeviceTypesEntry::DeviceTypesEntry(const char* name, std::span<const unsigned char> descriptor,
                                   const char* source)
    : types_{QString::fromUtf8(name),
             QByteArray(reinterpret_cast<const char*>(descriptor.data()),
                        static_cast<qsizetype>(descriptor.size())),
             QString::fromUtf8(source)}
{
	entries().append(&types_);
}

DeviceTypesEntry::~DeviceTypesEntry()
{
	entries().removeOne(&types_);
}
} // namespace detail
} // namespace telemetry::integration::qt
