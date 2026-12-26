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
// The entries, each with the next one, so that the list is there before the first
// of them and after the last: of a program with shared libraries nothing says whose
// objects go first.
constinit detail::DeviceTypesEntry* first = nullptr;
} // namespace

QList<DeviceTypes> deviceTypes()
{
	QList<DeviceTypes> sets;
	for (const auto* entry = first; entry; entry = entry->next_) {
		const auto& types = entry->types_;
		// One description linked twice, into a program and into a library of it, is one set.
		const bool known = std::any_of(sets.cbegin(), sets.cend(), [&types](const auto& set) {
			return set.name == types.name && set.descriptor == types.descriptor;
		});
		if (!known)
			sets.append(types);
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
             QString::fromUtf8(source)},
      next_(first)
{
	first = this;
}

DeviceTypesEntry::~DeviceTypesEntry()
{
	auto** at = &first;
	while (*at && *at != this)
		at = &(*at)->next_;
	if (*at)
		*at = next_;
}
} // namespace detail
} // namespace telemetry::integration::qt
