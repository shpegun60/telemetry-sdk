/*
 * @file ConfigProbe.cpp
 * @brief Prints the configuration one translation unit sees through Config.hpp.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * run.py builds it with no project file, with config/telemetry_config.hpp on
 * the include path, and with -D definitions, and compares the printed values
 * and whether the emitted descriptor names its struct with what each source
 * must select.
 */

#include <telemetry/Telemetry.hpp>
#include <telemetry/model/Model.hpp>
#include <telemetry/descriptor/Descriptor.hpp>

#include <cstdio>

namespace {
namespace ts = telemetry;

struct Sample {
	std::uint32_t count;
};

Sample read() noexcept
{
	return {};
}

inline constexpr ts::FieldTable fields{ts::field<&read>("Sample")};
inline constexpr ts::detail::FieldCatalogTable catalogs{ts::detail::tableGroup("config", fields)};
inline constexpr ts::detail::ServiceCatalogTable<> noServices{};
inline constexpr ts::detail::CatalogModel model{catalogs, ts::detail::emptyCommands, noServices};
inline constexpr ::telemetry::descriptor::Descriptor descriptor{model};
inline constexpr auto stripped = ::telemetry::descriptor::withoutTypeNames(model);
// Every descriptor is v3.1, with names or without.
static_assert(::telemetry::descriptor::packDescriptor<descriptor>()[6] == std::byte{1});
} // namespace

int main()
{
	std::printf("TELEMETRY_TYPE_NAMES=%d TELEMETRY_STRUCTURED_LOCAL_BYTES=%d "
	            "maxLocalObjectBytes=%u named=%u\n",
	            TELEMETRY_TYPE_NAMES, TELEMETRY_STRUCTURED_LOCAL_BYTES,
	            static_cast<unsigned>(ts::maxLocalObjectBytes),
	            static_cast<unsigned>(descriptor.size() != stripped.size()));
	return 0;
}
