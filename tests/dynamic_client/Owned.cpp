/*
 * @file Owned.cpp
 * @brief A PC's profile: OwnedSchema sized from the descriptor and HostDynamicClient.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * ROADMAP A6 (D3 of the client's CLIENT_SYMMETRY.md). The schema owns a copy of
 * the descriptor and tables sized from its own counts - the same schema the
 * fixture's fixed workspace parses - survives the caller's bytes going, and
 * refuses what is not a descriptor. HostDynamicClient admits it and reads a
 * Field by path over the real Encoded wire into the native Model, with a
 * callback whose capture the default client's 192-byte slot would refuse:
 * built with -DDYNAMIC_OWNED_SMALL_CLIENT, that capture must not compile.
 */
#include "Fixture.hpp"

#include <telemetry/runtime/OwnedSchema.hpp>

#include <memory>
#include <vector>

namespace {
using namespace dynamic_fixture;

void ownedSchema() noexcept
{
	const rt::OwnedSchema owned{bytes};
	CHECK(owned && owned.result().status == rt::Status::Ok && owned.schema().valid());
	// Sized from the descriptor: exactly the tables it needs.
	const auto& need = owned.result().requirements;
	CHECK(need.types > 0 && need.endpoints == 11 && need.catalogs > 0);
	Metadata fixed;
	CHECK(owned.schema().fingerprint() == fixed.schema.fingerprint());
	CHECK(owned.schema().findEndpoint("device/Config") != nullptr &&
	      owned.schema().findCommand("device", "Reset") != nullptr &&
	      owned.schema().findService("device", "Echo") != nullptr);
	// Its own copy of the descriptor: the caller's bytes may go.
	std::vector<std::byte> transient(bytes.begin(), bytes.end());
	const rt::OwnedSchema copied{transient};
	std::fill(transient.begin(), transient.end(), std::byte{0});
	CHECK(copied && copied.bytes().size() == bytes.size() &&
	      copied.bytes().data() != transient.data() &&
	      copied.schema().findField("device", "Config") != nullptr);
	// Not a descriptor: refused as parse() refuses it, with no schema.
	const std::array<std::byte, 8> junk{};
	const rt::OwnedSchema refused{junk};
	CHECK(!refused && refused.result().status != rt::Status::Ok && !refused.schema().valid());
	const rt::OwnedSchema cut{std::span<const std::byte>{bytes}.first(bytes.size() - 1)};
	CHECK(!cut && !cut.schema().valid());
}

#ifdef DYNAMIC_OWNED_SMALL_CLIENT
using Client = dy::DynamicClient<>;
#else
using Client = dy::HostDynamicClient<>;
#endif

void hostClient() noexcept
{
	const rt::OwnedSchema owned{bytes};
	CHECK(owned);
	std::uint32_t now = 0;
	const cl::Clock clock{&now, +[](void* context) noexcept {
		                      return *static_cast<std::uint32_t*>(context);
	                      }};
	std::array<std::byte, 1024> tx{}, rx{}, port{}, reply{}, scratch{};
	telemetry::Workspace workspace{scratch};
	en::EncodedBackend backend{tx, rx, clock};
	const auto client =
	    std::make_unique<Client>(backend, clock); // some 40 KiB: on the heap, as advised
	device = {};
	CHECK(client->admit(owned.schema(), cl::Input{bytes}.first(64), 17) == cl::Status::Ok);
	const auto config = client->endpoint("device/Config");
	CHECK(config);
	// A capture a ReadMany or a Batch completion needs room for: 1 KiB.
	std::array<std::byte, 1024> context{};
	context[0] = std::byte{7};
	Observed seen;
	const auto submitted =
	    config.handle.read([&seen, context](const dy::DynamicResult& result) noexcept {
		    if (context[0] == std::byte{7})
			    seen(result);
	    });
	CHECK(submitted.status == cl::Status::Ok);
	for (unsigned i = 0; i < 8 && client->pending(); ++i) {
		auto packet = client->nextPacket();
		CHECK(packet && packet.bytes.size() <= port.size());
		std::copy(packet.bytes.begin(), packet.bytes.end(), port.begin());
		packet.bytes = cl::Input{port}.first(packet.bytes.size());
		CHECK(client->prepareHandoff(packet.session, packet.requestId));
		CHECK(client->onSendAccepted(packet.session, packet.requestId));
		const auto r =
		    en::dispatchEncoded(model.view(), workspace, packet.session, packet.bytes, reply);
		CHECK(r.status == en::EncodedDispatchStatus::Ok);
		CHECK(client->onReply(cl::Input{reply}.first(r.written), packet.session, packet.requestId));
		client->process(now);
	}
	CHECK(client->pending() == 0 && seen.calls == 1 && seen.hasValue && seen.number == 42);
}
} // namespace

int main()
{
	ownedSchema();
	hostClient();
	std::printf("Dynamic owned profile: %u checks, 0 failures\n", checks);
	return 0;
}
