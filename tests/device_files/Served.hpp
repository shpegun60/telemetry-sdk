// A tcp::Server over a file table of the test's own, made anew for each client
// as qt::DeviceListener serves it. tcp::DeviceServer is the ready one; these
// tests list files it would not: a typo, a missing capability, a file cut. MIT.
#ifndef TELEMETRY_TESTS_DEVICE_FILES_SERVED_HPP
#define TELEMETRY_TESTS_DEVICE_FILES_SERVED_HPP
#pragma once
#include <integration/qt/DeviceListener.hpp>
#include <integration/tcp/Server.hpp>
#include <telemetry/Telemetry.hpp>
#include <QByteArray>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <span>
#include <utility>

template<const auto& model>
class Served {
public:
	// Makes the server for a new client.
	using Make = std::function<std::unique_ptr<telemetry::integration::tcp::Server>(Served&)>;
	std::unique_ptr<telemetry::integration::tcp::Server> server;
	alignas(32) std::array<std::byte, model.maxScratch()> scratch{};
	telemetry::Workspace workspace{scratch};
	std::array<std::byte, 8192> rx{}, tx{};
	// Answers everything with bytes of no protocol at all.
	bool garbage = false;
	// Takes every request and answers none; `received` counts them.
	bool silent = false;
	unsigned received = 0;
	// Holds every reply back until cleared: it is answered, late.
	bool hold = false;
	// A device made later: it refuses a file with this number, which no device of
	// this SDK sends, where the file says InternalError.
	unsigned char number = 0;

	explicit Served(Make maker) : make_(std::move(maker))
	{}

	explicit Served(resource::FileSystemView table)
	    : Served([table](Served& at) {
		      return std::make_unique<telemetry::integration::tcp::Server>(
		          model.view(), at.workspace, table, at.rx, at.tx);
	      })
	{}

	void accept()
	{
		server = make_(*this);
	}

	telemetry::integration::tcp::FeedResult receive(std::span<const std::byte> bytes)
	{
		if (garbage) {
			noise_ = QByteArray(48, '\x5a');
			return {telemetry::integration::tcp::Status::Ready, bytes.size()};
		}
		if (silent) {
			++received;
			return {telemetry::integration::tcp::Status::Ready, bytes.size()};
		}
		return server->receive(bytes);
	}

	std::span<const std::byte> outgoing(std::uint32_t, bool writable)
	{
		if (!writable || silent || hold)
			return {};
		if (garbage)
			return {reinterpret_cast<const std::byte*>(noise_.constData()),
			        static_cast<std::size_t>(noise_.size())};
		const auto reply = server->reply();
		if (number != 0 && !reply.empty() &&
		    reply.front() == std::byte(resource::Status::InternalError))
			tx[static_cast<std::size_t>(reply.data() - tx.data())] = std::byte{number};
		return reply;
	}

	void sent()
	{
		noise_.clear();
		if (silent)
			return;
		server->releaseReply();
	}

	void close()
	{
		server->close();
	}

	bool closed() const
	{
		return server->closed();
	}

private:
	Make make_;
	QByteArray noise_;
};

// That server behind a port of this computer's.
template<const auto& model>
class ServedPeer {
public:
	Served<model> device;
	telemetry::integration::qt::DeviceListener listener{device};

	template<class Source>
	explicit ServedPeer(Source source) : device(std::move(source))
	{
		if (!listener.listen())
			std::abort();
	}
};
#endif
