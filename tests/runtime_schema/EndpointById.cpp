/*
 * @file EndpointById.cpp
 * @brief RuntimeSchema::endpoint(category, id) answers exactly what a scan of the category does.
 * SPDX-License-Identifier: MIT
 *
 * Every file given is a descriptor, binary or as hex text. For each one and each
 * category the check asserts the assumption the lookup rests on (an endpoint's ID
 * group is its catalog's position, its index is its place in the catalog, and the
 * entry sits at firstEndpoint + index), then compares the lookup with the old
 * linear scan for every ID of the descriptor, for IDs one past each catalog and
 * one past the groups, for a slot whose ID was altered, and for invalid categories.
 */
#include <telemetry/runtime/RuntimeSchema.hpp>

#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
namespace rt = telemetry::runtime;
namespace descriptor = telemetry::descriptor;
unsigned checks = 0;

void require(bool condition, int line, const char* file)
{
	++checks;
	if (!condition) {
		std::fprintf(stderr, "endpoint lookup check %u failed at line %d (%s)\n", checks, line,
		             file);
		std::exit(1);
	}
}

#define CHECK(...) require(bool(__VA_ARGS__), __LINE__, name)

std::vector<std::byte> load(const char* path)
{
	auto* file = std::fopen(path, "rb");
	if (!file) {
		std::fprintf(stderr, "cannot open %s\n", path);
		std::exit(2);
	}
	std::vector<unsigned char> raw;
	for (int c; (c = std::fgetc(file)) != EOF;)
		raw.push_back(static_cast<unsigned char>(c));
	std::fclose(file);
	bool hex = !raw.empty();
	for (const auto c : raw)
		hex = hex && (std::isxdigit(c) || std::isspace(c));
	std::vector<std::byte> bytes;
	if (!hex) {
		for (const auto c : raw)
			bytes.push_back(std::byte{c});
		return bytes;
	}
	int high = -1;
	for (const auto c : raw) {
		if (std::isspace(c))
			continue;
		const int value = std::isdigit(c) ? c - '0' : std::tolower(c) - 'a' + 10;
		if (high < 0)
			high = value;
		else {
			bytes.push_back(std::byte(high * 16 + value));
			high = -1;
		}
	}
	return bytes;
}

// The scan the lookup replaces.
const rt::RuntimeEndpoint* scan(const rt::RuntimeSchema& schema, descriptor::Category category,
                                std::uint32_t id)
{
	for (const auto& endpoint : schema.endpoints(category))
		if (endpoint.id == id)
			return &endpoint;
	return nullptr;
}

struct Storage {
	std::array<rt::RuntimeType, 512> types{};
	std::array<rt::RuntimeMember, 1024> members{};
	std::array<rt::RuntimeEnumEntry, 256> enums{};
	std::array<rt::RuntimeCatalog, 64> catalogs{};
	std::array<rt::RuntimeEndpoint, 256> endpoints{};
	rt::RuntimeSchemaWorkspace workspace{types, members, enums, catalogs, endpoints};
};

void same(const rt::RuntimeSchema& schema, descriptor::Category category, std::uint32_t id,
          const char* name)
{
	CHECK(schema.endpoint(category, id) == scan(schema, category, id));
}

void one(const char* name, std::size_t& covered)
{
	const auto bytes = load(name);
	static Storage storage;
	const auto parsed = rt::RuntimeSchema::parse({bytes.data(), bytes.size()}, storage.workspace);
	CHECK(parsed);
	const auto& schema = parsed.schema;
	for (const auto category : {descriptor::Category::Field, descriptor::Category::Command,
	                            descriptor::Category::Service}) {
		const auto rows = schema.catalogs(category);
		const auto items = schema.endpoints(category);
		std::size_t counted = 0;
		for (std::uint32_t g = 0; g < rows.size(); ++g) {
			CHECK(rows[g].firstEndpoint + rows[g].endpointCount <= items.size());
			for (std::uint32_t i = 0; i < rows[g].endpointCount; ++i) {
				const auto& endpoint = items[rows[g].firstEndpoint + i];
				const std::uint32_t id = g << 16 | i;
				// The assumption: group = catalog position, index = place in the catalog.
				CHECK(endpoint.id == id && endpoint.catalogIndex == g &&
				      endpoint.category == category);
				CHECK(schema.endpoint(category, id) == &endpoint);
				CHECK(scan(schema, category, id) == &endpoint);
				++counted;
			}
			// One past the catalog, the last possible index, the next catalog's first ID.
			for (const std::uint32_t index : {rows[g].endpointCount, 0xFFFFu})
				same(schema, category, g << 16 | index, name);
		}
		CHECK(counted == items.size());
		covered += counted;
		// Groups that do not exist.
		for (const std::uint32_t group :
		     {std::uint32_t(rows.size()), std::uint32_t(rows.size()) + 1, 0x7FFFu, 0xFFFFu}) {
			for (const std::uint32_t index : {0u, 1u, 0xFFFFu}) {
				CHECK(!schema.endpoint(category, group << 16 | index));
				same(schema, category, group << 16 | index, name);
			}
		}
		same(schema, category, 0xFFFFFFFFu, name);
		// An endpoint of another category is not found at the same ID by mistake.
		for (const auto& endpoint : items)
			for (const auto other : {descriptor::Category::Field, descriptor::Category::Command,
			                         descriptor::Category::Service})
				same(schema, other, endpoint.id, name);
		// The right slot with the wrong ID: the equality check refuses it.
		if (!items.empty()) {
			auto& slot =
			    storage.endpoints[schema.endpoints(category).data() - storage.endpoints.data()];
			const auto original = slot.id;
			slot.id = 0xFFFFFFFFu;
			CHECK(!schema.endpoint(category, original));
			same(schema, category, original, name);
			slot.id = original;
			CHECK(schema.endpoint(category, original) == &slot);
		}
	}
	for (const auto invalid :
	     {static_cast<descriptor::Category>(0), static_cast<descriptor::Category>(4),
	      static_cast<descriptor::Category>(255)}) {
		CHECK(!schema.endpoint(invalid, 0));
		CHECK(!schema.endpoint(invalid, 0x10001));
	}
	CHECK(storage.workspace.reset() == rt::Status::Ok);
	CHECK(!schema.endpoint(descriptor::Category::Field, 0));
}
} // namespace

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	std::size_t covered = 0;
	for (int i = 1; i < argc; ++i)
		one(argv[i], covered);
	std::printf("endpoint lookup: %d descriptors, %zu endpoints, %u checks, 0 failures\n", argc - 1,
	            covered, checks);
	return 0;
}
