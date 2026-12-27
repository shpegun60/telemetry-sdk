// A device at the far end of a serial line, as a board's firmware serves it: whole
// COBS frames of at most 2048 bytes, the SDK's profile files, the device's own
// files, and pushed values when asked. What it serves is whoever's bench it is. MIT.
#ifndef TELEMETRY_TESTS_SERIAL_BENCH_PEER_HPP
#define TELEMETRY_TESTS_SERIAL_BENCH_PEER_HPP
#pragma once

#include <resource/File.hpp>
#include <telemetry/Telemetry.hpp>
#include <QtCore/QIODevice>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>

namespace serial_bench {
// The model and the files of a device. All of it is borrowed and used on the
// thread of its line.
struct Served {
	telemetry::ModelView model;
	telemetry::Workspace* workspace = nullptr;
	std::span<const std::byte> descriptor;
	std::uint64_t fingerprint = 0;
	// Listed after the profile's own: /telemetry/values.bin first, then the application's.
	std::array<resource::FileEntry, 5> files;
	// Ten times a second: the device goes on.
	std::function<void()> tick = {};
};

// What comes of a reply once the device goes wrong.
enum class Fault {
	Missing,
	Damaged,
	Wrong
}; // Wrong: a whole frame, and no reply

struct PeerOptions {
	bool pushes = false; // lists subscribe.bin
	// How long each request waits for its reply, as a slow setter would do.
	int replyAfterMs = 0;
	// The device goes wrong after this many replies, never by default.
	int goodReplies = -1;
	Fault fault = Fault::Missing;
	// Another device than the bench's own; asked at each connection.
	std::function<Served()> device = {};
};

// Lives on the thread of the line given to it, and serves until destroyed.
class SerialPeer final : public QObject {
	Q_OBJECT
public:
	SerialPeer(QIODevice& line, PeerOptions options, QObject* parent = nullptr);
	~SerialPeer() override;
	quint64 requests() const;
	quint64 pushes() const;
	void setReplyAfter(int milliseconds);
	// A whole frame that nobody asked for and that is no message.
	void sendStray();

private:
	struct Impl;
	std::unique_ptr<Impl> d;
};
} // namespace serial_bench
#endif
