/*
 * @file Released.cpp
 * @brief A reader of a released SDK: what it makes of a description, and of the limits in it.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * Built by released_readers.py with the headers of each release it names, and only
 * with what 1.0.0 had. Given a description and the lines this SDK read in it, it
 * writes the same lines without what that release does not know.
 */

#include <telemetry/Telemetry.hpp>
#include <telemetry/runtime/RuntimeSchema.hpp>

#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <vector>

namespace rt = telemetry::runtime;

static std::string hex(std::span<const std::byte> bytes)
{
	std::string text;
	char part[3];
	for (const auto b : bytes) {
		std::snprintf(part, sizeof part, "%02x", std::to_integer<unsigned>(b));
		text += part;
	}
	return text;
}

int main(int argc, char** argv)
{
	if (argc != 3)
		return 2;
	std::ifstream in{argv[1], std::ios::binary};
	const std::string raw{std::istreambuf_iterator<char>{in}, {}};
	std::vector<std::byte> data;
	for (const char c : raw)
		data.push_back(static_cast<std::byte>(c));
	std::array<rt::RuntimeType, 64> types{};
	std::array<rt::RuntimeMember, 64> members{};
	std::array<rt::RuntimeEnumEntry, 64> enums{};
	std::array<rt::RuntimeCatalog, 16> catalogs{};
	std::array<rt::RuntimeEndpoint, 32> endpoints{};
	rt::RuntimeSchemaWorkspace workspace{types, members, enums, catalogs, endpoints};
	const auto parsed = rt::RuntimeSchema::parse(data, workspace);
	if (!parsed) {
		std::printf("refused %d\n", static_cast<int>(parsed.error));
		return 1;
	}
	std::ifstream lines{argv[2]};
	for (std::string line; std::getline(lines, line);) {
		const auto path = line.substr(0, line.find(' '));
		const auto found = parsed.schema.limits(path);
		if (!found) {
			std::printf("no %s\n", path.c_str());
			return 1;
		}
		const auto& limits = found.value;
		const auto number = std::to_string(static_cast<int>(limits.number)) + ":";
		const auto range = number + hex(limits.low) + ":" + hex(limits.high);
		std::printf("%s range=%s unit=%s default=%s step=%s\n", path.c_str(),
		            limits.hasRange() ? range.c_str() : "-",
		            limits.unit.empty() ? "-" : std::string{limits.unit}.c_str(),
		            limits.defaultValue.empty() ? "-" : hex(limits.defaultValue).c_str(),
		            limits.hasStep() ? (number + hex(limits.step)).c_str() : "-");
	}
	return 0;
}
