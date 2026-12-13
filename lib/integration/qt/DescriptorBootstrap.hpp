/*
 * @file DescriptorBootstrap.hpp
 * @brief Sequential Resource discovery shared by the application's transports.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 *
 * The Qt face of files::DescriptorDiscovery (integration/files/Discovery.hpp),
 * which does the discovery itself without Qt or heap: this keeps the descriptor
 * in a QByteArray grown to its Stat size and every listed path in a QStringList.
 */
#ifndef TELEMETRY_INTEGRATION_QT_DESCRIPTOR_BOOTSTRAP_HPP
#define TELEMETRY_INTEGRATION_QT_DESCRIPTOR_BOOTSTRAP_HPP
#pragma once

#include <integration/files/Discovery.hpp>
#include <QtCore/QByteArray>
#include <QtCore/QStringList>
#include <span>
#include <string_view>
#include <utility>

namespace telemetry::integration::qt {
class DescriptorBootstrap {
public:
	// Why discovery refused a device; see files::DescriptorDiscovery::Refusal.
	using Refusal = files::DescriptorDiscovery::Refusal;

	static constexpr qsizetype maxPaths = 4096;

	DescriptorBootstrap() noexcept
	{
		hook();
	}

	// A move takes the discovery where it stands, and its bytes; the object
	// moved from starts over. The discovery's hooks point at the object that
	// holds it, so a copy, which would share the bytes being written, is not
	// offered.
	DescriptorBootstrap(DescriptorBootstrap&& other) noexcept
	    : discovery_(other.discovery_), store_(std::move(other.store_)),
	      paths_(std::move(other.paths_))
	{
		hook();
		other.discovery_.reset();
	}

	DescriptorBootstrap& operator=(DescriptorBootstrap&& other) noexcept
	{
		if (this != &other) {
			discovery_ = other.discovery_;
			store_ = std::move(other.store_);
			paths_ = std::move(other.paths_);
			hook();
			other.discovery_.reset();
		}
		return *this;
	}

	DescriptorBootstrap(const DescriptorBootstrap&) = delete;
	DescriptorBootstrap& operator=(const DescriptorBootstrap&) = delete;

	void reset(bool requireReadMany = false)
	{
		clear();
		discovery_.reset(requireReadMany);
	}

	// Optional named TCP profile. Both control/capability files must be present
	// together; their absence retains the Descriptor-only legacy contract.
	void resetOptionalReadMany(std::uint32_t requestedSession)
	{
		clear();
		discovery_.resetOptionalReadMany(requestedSession);
	}

	void resetOptionalEncoded(std::uint32_t requestedSession)
	{
		clear();
		discovery_.resetOptionalEncoded(requestedSession);
	}

	// A serial link opens whatever profile the device lists; see
	// files::DescriptorDiscovery::resetSerial().
	void resetSerial(std::uint32_t requestedSession, bool requireReadMany = false)
	{
		clear();
		discovery_.resetSerial(requestedSession, requireReadMany);
	}

	// Whether the device chose the session (the epoch profile on a serial
	// link): read-many.bin names it. Meaningful once complete().
	bool epochSession() const noexcept
	{
		return discovery_.epochSession();
	}

	resource::protocol::Op operation() const noexcept
	{
		return discovery_.operation();
	}

	bool complete() const noexcept
	{
		return discovery_.complete();
	}

	// The descriptor's bytes read so far; all of them once complete(). Shares
	// the stored bytes when the whole descriptor is in.
	QByteArray descriptor() const
	{
		return store_.left(static_cast<qsizetype>(discovery_.descriptorReceived()));
	}

	// complete() also requires their canonical syntax when explicitly selected.
	// The caller validates the Descriptor fingerprint.
	QByteArray capability() const
	{
		return copy(discovery_.capability());
	}

	QByteArray batchCapability() const
	{
		return copy(discovery_.batchCapability());
	}

	resource::protocol::client::BuildResult request(std::span<std::byte> output) const noexcept
	{
		return discovery_.request(output);
	}

	bool accept(std::span<const std::byte> bytes) noexcept
	{
		return discovery_.accept(bytes);
	}

	// Why accept() refused, once it has. Only Protocol leaves the stream
	// untrustworthy; the others refuse telemetry on a device whose files were
	// listed correctly and can still be read.
	Refusal refusal() const noexcept
	{
		return discovery_.refusal();
	}

	// Every path the device listed, in its order, at most maxPaths of them.
	const QStringList& paths() const noexcept
	{
		return paths_;
	}

	// Whether the whole list was read; files can be offered only then.
	bool listed() const noexcept
	{
		return discovery_.listed();
	}

	// The descriptor's size when DescriptorSize refused it.
	resource::FileSize descriptorSize() const noexcept
	{
		return discovery_.descriptorSize();
	}

	// Bytes of the descriptor read so far, and its size from Stat; both zero
	// until its Stat is answered.
	quint64 descriptorReceived() const noexcept
	{
		return discovery_.descriptorReceived();
	}

	quint64 descriptorTotal() const noexcept
	{
		return discovery_.descriptorTotal();
	}

private:
	void hook() noexcept
	{
		discovery_.setStorage(&grow, this);
		discovery_.setListed(&list, this);
	}

	void clear() noexcept
	{
		store_ = QByteArray{};
		paths_ = QStringList{};
	}

	static QByteArray copy(std::span<const std::byte> bytes)
	{
		return QByteArray(reinterpret_cast<const char*>(bytes.data()),
		                  static_cast<qsizetype>(bytes.size()));
	}

	// The descriptor's storage, sized once its Stat is answered; a failed
	// allocation refuses the descriptor as too large.
	static std::span<std::byte> grow(void* context, std::size_t size) noexcept
	{
		auto& store = static_cast<DescriptorBootstrap*>(context)->store_;
		try {
			store.resize(static_cast<qsizetype>(size));
		} catch (...) {
			store = QByteArray{};
			return {};
		}
		return {reinterpret_cast<std::byte*>(store.data()), size};
	}

	static void list(void* context, std::string_view path) noexcept
	{
		auto& paths = static_cast<DescriptorBootstrap*>(context)->paths_;
		if (paths.size() >= maxPaths)
			return;
		try {
			paths.append(QString::fromUtf8(path.data(), static_cast<qsizetype>(path.size())));
		} catch (...) {
			// The list offered for files is a convenience; discovery goes on.
		}
	}

	files::DescriptorDiscovery discovery_;
	QByteArray store_;
	QStringList paths_;
};
} // namespace telemetry::integration::qt
#endif
