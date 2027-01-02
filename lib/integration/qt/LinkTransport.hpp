/*
 * @file LinkTransport.hpp
 * @brief Resource discovery and Encoded exchange over any Link and Framer.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT.
 *
 * Everything a DeviceTransport does that does not depend on the medium lives
 * here: sequential Descriptor discovery, one outstanding exchange, bounded
 * writes, the exchange and discovery deadlines, and the order in which replies
 * and errors are delivered. A medium contributes a Link (its byte channel) and
 * a Framer (its frame boundaries); a subclass adds how its link is addressed
 * and calls one of the discover functions to connect. For a ConnectionSession
 * it also says target() and open() of SessionTransport.
 *
 * On a medium that loses frames (doubtMs()) an answer that is late is asked after.
 * First with a probe, a reading of a Field that no device has: a device answers one
 * request at a time and in order, so a probe's answer behind a request proves that the
 * request's own is lost, and until then it may still come. Then the request is sent
 * again, twice at most; a request of the Encoded protocol under a new number. Only what
 * changes nothing when it is done twice is asked after: a Field, ReadMany, a Batch that
 * only reads, the list, the size and the pieces of files, and the write of a
 * subscription, which renews it. Everything else is sent once. A file's answer has no
 * number: it is known by its place, and no second request without one goes out before
 * the first is proved lost.
 */
#ifndef TELEMETRY_INTEGRATION_QT_LINK_TRANSPORT_HPP
#define TELEMETRY_INTEGRATION_QT_LINK_TRANSPORT_HPP
#pragma once

#include <integration/link/Framer.hpp>
#include <integration/qt/DescriptorBootstrap.hpp>
#include <integration/qt/Link.hpp>
#include <integration/qt/SessionTransport.hpp>
#include <client/Backend.hpp>
#include <cstddef>
#include <memory>

namespace telemetry::integration::qt {
class LinkTransport : public telemetry::integration::qt::SessionTransport {

	Q_OBJECT

public:
	// The text of the failures a medium words for itself. The defaults are TCP's.
	struct Texts {
		QString discoveryTimeout = QStringLiteral("Descriptor discovery timed out");
		QString unsolicitedResource = QStringLiteral("Unsolicited Resource reply bytes");
		// The framer refuses a Resource request at discovery's frame boundary.
		QString resourceNotAtBoundary =
		    QStringLiteral("Resource exchange is not at a frame boundary");
		QString cannotBuildResource = QStringLiteral("Cannot build Resource request");
		QString invalidDiscoveryReply = QStringLiteral("Invalid Descriptor discovery reply");
		QString invalidEncodedReply = QStringLiteral("Invalid Encoded reply");
		// open() was asked for the Encoded profile under session zero.
		QString zeroSession =
		    QStringLiteral("Optional Encoded discovery requires a nonzero session");
		// A link that writes whole frames: the write was short, during discovery
		// and after it.
		QString resourceWriteRefused =
		    QStringLiteral("Resource transmission refused or incomplete");
		QString frameWriteRefused = QStringLiteral("Frame transmission refused or incomplete");
		// A whole frame from a device that is used for its files alone, which nobody
		// asked for; and bytes that are no frame, empty for "Malformed or oversized TCP
		// frame" with the medium's name. May still change.
		QString unsolicitedFrame = QStringLiteral("Unsolicited bytes from a files-only device");
		QString malformedFrame{};
	};

	struct Options {
		// Bounds the whole discovery, independently of each exchange's deadline.
		int discoveryTimeoutMs = 60000;
		// The medium's name in error text, as in "TCP exchange timed out".
		QString medium;
		// Whether the device lists the profiles it serves (a serial line): under a
		// nonzero session, session.bin when it lists it, else the session its
		// read-many.bin names (the older epoch profile), else the Descriptor
		// alone. False admits the optional profiles TCP serves.
		bool deviceListsProfiles = false;
		Texts texts{};
		// One line for every connection, one after another (a serial port): the
		// device may still be sending to the host before, its pushes or a last
		// reply, when this one opens. Until this connection has a session, such
		// Encoded frames are dropped; for a connection of its own they are a
		// broken stream. Needs frames that carry their own boundaries.
		bool sharedLine = false;
	};

	// Both link and framer are required and owned from here on.
	LinkTransport(std::unique_ptr<Link> link,
	              std::unique_ptr<telemetry::integration::link::Framer> framer, Options options,
	              QObject* parent = nullptr);
	~LinkTransport() override;
	QByteArray readManyCapability() const override;
	QByteArray batchCapability() const override;
	void close() override;
	bool ready() const noexcept override;
	bool canStage() const noexcept override;
	bool stage(telemetry::client::Packet packet) override;
	QString refusal(const telemetry::client::Packet& packet) const override;
	// Whether the device chose the session (read-many.bin named it); meaningful
	// once ready().
	bool epochSession() const noexcept override;
	bool sendStaged() override;
	void discardStaged() override;
	bool locallyQuiescent() const noexcept override;
	QString peerAddress() const override;
	void setWriteChunkBytes(int bytes) noexcept override;
	void setTimeout(int milliseconds) noexcept override;
	// Discovery listed the device's files correctly but found no usable
	// descriptor: telemetry is refused, and only Resource requests are staged,
	// for the files. ready() stays false; discoveryRefusal() says why.
	bool filesOnly() const noexcept override;
	// Narrows a discovered connection to files only, when its descriptor was
	// read but the session cannot use it. False unless the stream is settled.
	bool restrictToFiles() noexcept override;
	DescriptorBootstrap::Refusal discoveryRefusal() const noexcept override;
	// The paths discovery listed, at most DescriptorBootstrap::maxPaths.
	QStringList discoveredPaths() const override;
	// The descriptor's size when its size refused it.
	quint64 refusedDescriptorSize() const noexcept override;
	// Every LinkTransport frames Resource replies through its framer.
	bool supportsResourceReplies() const noexcept override;
	bool gaveUp() const noexcept override;

protected:
	// What an exchange that was given up was for, when the device answers and the line lost the
	// answer each time. May still change.
	enum class Lost {
		Nothing,
		Value,
		Values,
		File,
		Pushes
	};

	Link& link() noexcept;
	Lost lost() const noexcept;
	// Whether the device has answered nothing since this request went out, as long as it takes
	// to be given up, whatever the caller's own limit says; pushes are no answer. May still change.
	bool silent() const noexcept;
	// Says anew what the constructor was given, for a medium whose words and times
	// depend on where it connects. The texts and the medium's name count from then on
	// and may change at any time, as what a failure means may depend on what the
	// device has said; the rest, how the medium is opened and read, is said before
	// discover(). May still change.
	void setOptions(Options options);
	// Close whatever is open, open the link and discover what opening asks for:
	// the Descriptor alone, or also the Encoded profile under its session.
	// Encoded under session zero is refused with transportError().
	void discover(Opening opening);
	// Closes, and reports reason through transportError() once the caller's
	// turn has ended, as a failure of the connection would.
	void reportLater(QString reason);
	// The deadline of one exchange as the medium's rule gives it: for the
	// Resource request of discovery, requestBytes long (its reply may be as
	// large as the medium allows), and for a packet about to be staged. Minus
	// one, the default, leaves it to setTimeout(). For a packet, zero refuses
	// it and stage() returns false.
	virtual int discoveryExchangeTimeoutMs(std::size_t requestBytes) const noexcept;
	virtual int packetTimeoutMs(const telemetry::client::Packet& packet) const noexcept;
	// After how long without its answer a request is doubted, on a medium that loses
	// frames: how long this request and the longest answer to it are on the line, a push
	// of pushBytes that may be there first, and some time for the program. Too short a
	// time costs a probe and nothing else. Zero, the default, never doubts: a medium
	// that repeats what it lost by itself. May still change.
	virtual int doubtMs(std::size_t requestBytes, std::size_t replyBytes,
	                    std::size_t pushBytes) const noexcept;
	// Goes before whatever is sent once a request was doubted: it ends a frame whose end
	// the line has damaged, which would take the next one with it. May still change.
	virtual QByteArray frameBreak() const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};
} // namespace telemetry::integration::qt
#endif
