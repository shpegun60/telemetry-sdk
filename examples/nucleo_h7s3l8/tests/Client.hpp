/*
 * @file Client.hpp
 * @brief A client for the checks of a MyDevice.hpp: it finds everything by its name in the descriptor.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TESTS_CLIENT_HPP
#define TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TESTS_CLIENT_HPP
#pragma once
#include "Harness.hpp"
#include <bit>
#include <string_view>

namespace {
namespace rt = telemetry::runtime;

// One pass of main.cpp's loop at a time; every request is answered after it.
struct Client {
	Harness h;
	std::uint32_t session = 0, requestId = 0;
	std::array<std::byte, 8192> descriptor{}; // the schema's names are read from here
	std::array<rt::RuntimeType, 64> types{};
	std::array<rt::RuntimeMember, 64> members{};
	std::array<rt::RuntimeEnumEntry, 64> enums{};
	std::array<rt::RuntimeCatalog, 32> catalogs{};
	std::array<rt::RuntimeEndpoint, 64> endpoints{};
	rt::RuntimeSchemaWorkspace workspace{types, members, enums, catalogs, endpoints};
	rt::RuntimeSchema schema; // lives in the workspace

	struct Reply {
		ew::Header header{};
		std::array<std::byte, 2016> value{}; // the most that one answer brings
		std::size_t bytes = 0;

		template<class T>
		T as() const
		{
			CHECK(bytes == sizeof(T));
			std::array<std::byte, sizeof(T)> raw{};
			std::memcpy(raw.data(), value.data(), sizeof(T));
			return std::bit_cast<T>(raw); // the checks run on little-endian hosts
		}
	};

	void connect(std::uint32_t chosen)
	{
		open(h, chosen);
		session = chosen;
		requestId = 0;
		const auto parsed = rt::RuntimeSchema::parse(readFile(0, descriptor), workspace);
		CHECK(bool(parsed));
		schema = parsed.schema;
	}

	Input readFile(resource::FileIndex index, std::span<std::byte> file)
	{
		std::size_t size = 0;
		for (;;) {
			std::array<std::byte, 32> request{};
			const auto built = rc::makeRead(request, index, size);
			h.request(Input{request}.first(built.written));
			const auto packet = h.reply();
			const auto reply = rc::parseRead(input(packet));
			CHECK(reply && reply.response.status == resource::Status::Ok);
			CHECK(size + reply.response.data.size() <= file.size());
			std::memcpy(file.data() + size, reply.response.data.data(), reply.response.data.size());
			size += reply.response.data.size();
			if (reply.response.eof)
				return file.first(size);
		}
	}

	std::span<const std::byte> frame(std::span<std::byte> to, ew::Operation operation,
	                                 std::uint32_t endpoint, Input payload = {},
	                                 std::uint32_t replyBytes = 0)
	{
		ew::Header header{};
		header.operation = operation;
		header.session = session;
		header.requestId = ++requestId;
		header.endpoint = endpoint;
		header.expectedResponseBytes = replyBytes;
		const auto built = ew::write(to, header, payload);
		CHECK(bool(built));
		return std::span<const std::byte>{to}.first(built.written);
	}

	Reply answer()
	{
		const auto packet = h.reply();
		const auto parsed = ew::parse(input(packet));
		CHECK(parsed && parsed.header.reply && parsed.header.requestId == requestId);
		Reply reply{.header = parsed.header, .bytes = parsed.payload.size()};
		CHECK(reply.bytes <= reply.value.size());
		std::memcpy(reply.value.data(), parsed.payload.data(), reply.bytes);
		return reply;
	}

	const rt::RuntimeEndpoint& field(std::string_view path)
	{
		const auto* found = schema.findEndpoint(path);
		CHECK(found && found->category == telemetry::descriptor::Category::Field);
		return *found;
	}

	const rt::RuntimeEndpoint& command(std::string_view path)
	{
		const auto* found = schema.findEndpoint(path);
		CHECK(found && found->category == telemetry::descriptor::Category::Command);
		return *found;
	}

	template<class T>
	T read(std::string_view path)
	{
		std::array<std::byte, 64> request{};
		h.request(frame(request, ew::Operation::FieldRead, field(path).id, {}, sizeof(T)));
		const auto reply = answer();
		CHECK(reply.header.dispatch == 0);
		return reply.as<T>();
	}

	template<class T>
	std::span<const std::byte> writeFrame(std::span<std::byte> to, std::string_view path, T value)
	{
		const auto bytes = std::bit_cast<std::array<std::byte, sizeof(T)>>(value);
		return frame(to, ew::Operation::FieldWrite, field(path).id, bytes);
	}

	template<class T>
	telemetry::WriteResult write(std::string_view path, T value)
	{
		std::array<std::byte, 64> request{};
		h.request(writeFrame(request, path, value));
		const auto reply = answer();
		CHECK(reply.header.dispatch == 0);
		return telemetry::WriteResult{reply.header.endpointStatus};
	}

	telemetry::CommandResult call(std::string_view path)
	{
		std::array<std::byte, 64> request{};
		h.request(frame(request, ew::Operation::Command, command(path).id));
		const auto reply = answer();
		CHECK(reply.header.dispatch == 0);
		return telemetry::CommandResult{reply.header.endpointStatus};
	}

	// The same bytes again, as a line that repeats a frame would bring them.
	void repeated(Input bytes)
	{
		h.request(bytes);
		CHECK(h.loop.step(40) == nucleo_demo::Action::Refused);
		CHECK(!h.uart.tx_busy() && !h.host.has_packet());
	}
};
} // namespace
#endif // TELEMETRY_EXAMPLES_NUCLEO_H7S3L8_TESTS_CLIENT_HPP
