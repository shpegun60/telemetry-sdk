/*
 * @file OwnedSchema.hpp
 * @brief A RuntimeSchema that owns its descriptor and tables, sized from the descriptor: for a PC.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * RuntimeSchema::parse() never allocates: the caller supplies every table, sized
 * for a schema budget, which a microcontroller wants and a PC only has to guess.
 * OwnedSchema copies the descriptor, learns the tables it needs from its own
 * counts, allocates them and parses once more, so a host program writes
 *
 *   const telemetry::runtime::OwnedSchema owned{descriptorBytes};
 *   if (!owned)
 *       return owned.result().status; // why, as parse() says it
 *   client.admit(owned.schema(), header, session);
 *
 * It allocates and is not for a heap-free build; RuntimeSchemaWorkspace stays
 * that path. The object neither copies nor moves: its schema, every handle and
 * every value view borrow its storage, so it must outlive them, as a workspace
 * must. Another descriptor is another OwnedSchema, made after the old one's
 * users let go (a client invalidates its admission first).
 */
#ifndef TELEMETRY_RUNTIME_OWNED_SCHEMA_HPP
#define TELEMETRY_RUNTIME_OWNED_SCHEMA_HPP
#pragma once

#include "RuntimeSchema.hpp"

#include <optional>
#include <vector>

namespace telemetry::runtime {

// Public methods: construction, explicit success check, result, schema, bytes.
class OwnedSchema {
public:
	explicit OwnedSchema(Input bytes, ParseLimits limits = {}) : bytes_(bytes.begin(), bytes.end())
	{
		// An empty workspace makes the parser report what the descriptor
		// needs (Capacity), or accept one that needs nothing at all.
		RuntimeSchemaWorkspace count{{}, {}, {}, {}, {}};
		auto counted = RuntimeSchema::parse(bytes_, count, limits);
		if (counted.status != Status::Ok && counted.status != Status::Capacity) {
			counted.schema = {};
			result_ = counted;
			return;
		}
		const auto& need = counted.requirements;
		types_.resize(need.types);
		members_.resize(need.members);
		enums_.resize(need.enumEntries);
		catalogs_.resize(need.catalogs);
		endpoints_.resize(need.endpoints);
		workspace_.emplace(types_, members_, enums_, catalogs_, endpoints_);
		result_ = RuntimeSchema::parse(bytes_, *workspace_, limits);
	}

	OwnedSchema(const OwnedSchema&) = delete;
	OwnedSchema& operator=(const OwnedSchema&) = delete;
	OwnedSchema(OwnedSchema&&) = delete;
	OwnedSchema& operator=(OwnedSchema&&) = delete;

	explicit operator bool() const noexcept
	{
		return static_cast<bool>(result_);
	}

	// The parse as RuntimeSchema::parse() reports it: status, error and the
	// tables the descriptor needs.
	[[nodiscard]] const ParseResult& result() const noexcept
	{
		return result_;
	}

	// Valid only after a successful parse; borrows this object.
	[[nodiscard]] const RuntimeSchema& schema() const noexcept
	{
		return result_.schema;
	}

	// The copy of the descriptor the schema reads; the caller's may go.
	[[nodiscard]] Input bytes() const noexcept
	{
		return bytes_;
	}

private:
	std::vector<std::byte> bytes_;
	std::vector<RuntimeType> types_;
	std::vector<RuntimeMember> members_;
	std::vector<RuntimeEnumEntry> enums_;
	std::vector<RuntimeCatalog> catalogs_;
	std::vector<RuntimeEndpoint> endpoints_;
	std::optional<RuntimeSchemaWorkspace> workspace_;
	ParseResult result_{};
};

} // namespace telemetry::runtime

#endif // TELEMETRY_RUNTIME_OWNED_SCHEMA_HPP
