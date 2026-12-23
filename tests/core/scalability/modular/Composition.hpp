/*
 * One typed composition point for all private module schemas.
 *
 * The typed-header build includes this in every client; the erased-boundary
 * build includes it only in Composition.cpp. One Registry deduplicates shared
 * requests while retaining each module's exact Reading type.
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
#ifndef TELEMETRY_TESTS_SCALABILITY_MODULAR_COMPOSITION_HPP
#define TELEMETRY_TESTS_SCALABILITY_MODULAR_COMPOSITION_HPP
#pragma once

#include "ModuleA.hpp"
#include "ModuleB.hpp"
#include "ModuleC.hpp"
#include <telemetry/model/Model.hpp>
#include <telemetry/model/Model.hpp>

namespace modular::composition {
inline constinit const telemetry::detail::FieldCatalogTable fields{
    telemetry::detail::tableGroup("A", moduleA::fields),
    telemetry::detail::tableGroup("B", moduleB::fields),
    telemetry::detail::tableGroup("C", moduleC::fields)};
inline constinit const telemetry::detail::CommandCatalogTable commands{
    telemetry::detail::tableGroup("A", moduleA::commands),
    telemetry::detail::tableGroup("B", moduleB::commands),
    telemetry::detail::tableGroup("C", moduleC::commands)};
inline constinit const telemetry::detail::ServiceCatalogTable services{
    telemetry::detail::tableGroup("A", moduleA::services),
    telemetry::detail::tableGroup("B", moduleB::services),
    telemetry::detail::tableGroup("C", moduleC::services)};
inline constexpr telemetry::detail::CatalogModel model{fields, commands, services};
using Registry = decltype(model)::Registry;
static_assert(Registry::typeCount == 17);
static_assert(Registry::typeId<moduleA::Reading>() != Registry::typeId<moduleB::Reading>());
static_assert(Registry::typeId<moduleB::Reading>() != Registry::typeId<moduleC::Reading>());
} // namespace modular::composition
#endif
