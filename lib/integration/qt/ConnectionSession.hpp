/*
 * @file ConnectionSession.hpp
 * @brief Optional Qt owner for the named Resource/TCP bootstrap profile.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 */
#ifndef TELEMETRY_INTEGRATION_QT_CONNECTION_SESSION_HPP
#define TELEMETRY_INTEGRATION_QT_CONNECTION_SESSION_HPP
#pragma once

#include <integration/read_many/Watch.hpp>
#include <integration/encoded/Subscriber.hpp>
#include <integration/qt/Answer.hpp>
#include <integration/qt/ConnectionStorage.hpp>
#include <integration/qt/SessionTransport.hpp>
#include <integration/qt/Values.hpp>
#include <integration/qt/detail/Answering.hpp>
#include <integration/workbench/Operations.hpp>
#include <QtCore/QDateTime>
#include <QtCore/QPointer>
#include <integration/read_many/Workbench.hpp>
#include <integration/batch/Workbench.hpp>
#include <integration/files/Workbench.hpp>
#include <QtCore/QStringList>
#include <functional>
#include <memory>
#include <optional>

namespace telemetry::integration::qt {
namespace detail {
struct TypedCalls;

#ifdef TELEMETRY_DEVICE_TYPES
// telemetry_device_types() says it to the code of its target. The types are the
// linker's to bring in, and nothing in a program that works by name calls them;
// should they be left out, no connection begins without a word (DeviceTypes.hpp).
bool expectDeviceTypes() noexcept;
[[maybe_unused]] static const bool builtWithTypes = expectDeviceTypes();
#endif
} // namespace detail

// Host-only convenience owner. TCP here means the documented, exclusive
// Resource bootstrap + Encoded stream reference profile, not an arbitrary TCP
// server inferred from its URL. Reconnect is explicit and never replays I/O.
class ConnectionSession final : public QObject {
	Q_OBJECT
	Q_PROPERTY(bool ready READ ready NOTIFY stateChanged)
	Q_PROPERTY(bool connecting READ connecting NOTIFY stateChanged)
	Q_PROPERTY(bool recoveryRequired READ recoveryRequired NOTIFY stateChanged)
	Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
	Q_PROPERTY(bool readManySupported READ readManySupported NOTIFY admissionChanged)
	Q_PROPERTY(bool batchSupported READ batchSupported NOTIFY admissionChanged)
	Q_PROPERTY(bool pushSupported READ pushSupported NOTIFY admissionChanged)
	Q_PROPERTY(WatchState watchState READ watchState NOTIFY watchChanged)
	Q_PROPERTY(QString watchProblem READ watchProblem NOTIFY watchChanged)
	Q_PROPERTY(bool busy READ busy NOTIFY progressed)
	Q_PROPERTY(quint64 lostAnswers READ lostAnswers NOTIFY answerLost)
	Q_PROPERTY(QDateTime lastLostAnswer READ lastLostAnswer NOTIFY answerLost)
	Q_PROPERTY(bool filesOnly READ filesOnly NOTIFY stateChanged)
	Q_PROPERTY(Limitation limitation READ limitation NOTIFY stateChanged)
	Q_PROPERTY(QString limitationText READ limitationText NOTIFY stateChanged)
	Q_PROPERTY(QStringList discoveredPaths READ discoveredPaths NOTIFY stateChanged)
	Q_PROPERTY(quint64 descriptorReceived READ descriptorReceived NOTIFY discoveryProgressed)
	Q_PROPERTY(quint64 descriptorTotal READ descriptorTotal NOTIFY discoveryProgressed)
	Q_PROPERTY(IdentityState identityState READ identityState NOTIFY identityChanged)
	Q_PROPERTY(QString deviceId READ deviceId NOTIFY identityChanged)
	Q_PROPERTY(QString deviceName READ deviceName NOTIFY identityChanged)
	Q_PROPERTY(QString deviceModel READ deviceModel NOTIFY identityChanged)
	Q_PROPERTY(QString deviceFirmware READ deviceFirmware NOTIFY identityChanged)
	Q_PROPERTY(QString identityProblem READ identityProblem NOTIFY identityChanged)
	Q_PROPERTY(bool renamable READ renamable NOTIFY identityChanged)
	Q_PROPERTY(bool keepsName READ keepsName NOTIFY identityChanged)
	Q_PROPERTY(int maxNameBytes READ maxNameBytes NOTIFY identityChanged)
	Q_PROPERTY(ModbusMapState modbusMapState READ modbusMapState NOTIFY modbusMapChanged)
	Q_PROPERTY(QString modbusMapProblem READ modbusMapProblem NOTIFY modbusMapChanged)
public:
	// Why a connection carries the device's files only. The program words it;
	// limitationText() holds an English description of the same. lastError()
	// keeps its meaning - why a connection failed or ended - and stays empty
	// while a files-only connection is open.
	enum class Limitation {
		None,
		// The device's file list has no /telemetry/descriptor.bin.
		NoDescriptor,
		// The device refused to stat or read the descriptor.
		DescriptorUnreadable,
		// The descriptor's size is outside what a client accepts.
		DescriptorSize,
		// The descriptor was read but could not be parsed or admitted.
		DescriptorRejected,
		// A ReadMany, Batch or session file is missing, malformed or does not match.
		Capability
	};
	Q_ENUM(Limitation)

	// The device's identity file, /telemetry/identity.bin (wire/IdentityWire.hpp):
	// read once a connection is ready or files only, never needed for either.
	enum class IdentityState {
		// Not connected, or the device lists no identity file or serves it empty.
		Absent,
		// Listed and being read; already so when ready() or filesOnly() turns true.
		Reading,
		// Read: deviceId() and the others hold it.
		Known,
		// Listed, but not readable or not an identity: identityProblem() says why.
		Unreadable
	};
	Q_ENUM(IdentityState)

	// The device's Modbus map, /telemetry/modbus.bin (wire/ModbusMapWire.hpp,
	// doc/ModbusMap.md): read once a connection is ready, after the identity,
	// and never needed for it. Files-only connections have no descriptor to
	// join it to, so they leave it Absent.
	enum class ModbusMapState {
		// Not connected, files only, or the device lists no map or serves it empty.
		Absent,
		// Listed and being read; already so when ready() turns true.
		Reading,
		// Read and checked: modbusMap() holds it.
		Known,
		// Listed, but not readable, not a map, made for another descriptor, or
		// naming a value the descriptor lacks: modbusMapProblem() says why.
		Unreadable
	};
	Q_ENUM(ModbusMapState)

	// How a rename ended (renameFinished).
	enum class RenameResult {
		// Read back with the new name, and the device keeps it across a restart.
		Renamed,
		// Read back with the new name; the device keeps names only until it
		// restarts (its identity has no save()).
		RenamedUntilRestart,
		// Read back with the new name, but the device did not keep it, or was
		// not asked to: the problem says which.
		RenamedNotKept,
		// The device refused it, or still serves the old name.
		NotRenamed,
		// What the device did is not known: the connection ended after the
		// request was queued, or the name could not be read back.
		Unconfirmed
	};
	Q_ENUM(RenameResult)

	// Where the session's watch stands (watch()).
	enum class WatchState {
		// No watch: none was asked for, it was stopped, or the connection ended.
		Off,
		// Its subscribe.bin write is on its way; no push has come yet.
		Starting,
		// The device took it and pushes.
		Running,
		// The device refused it, or its write could not be sent: watchProblem()
		// says which. Nothing is pushed; the host may watch() again.
		Refused
	};
	Q_ENUM(WatchState)

	// The most Fields one watch holds on this side; the device's own limit,
	// pushCapability()->maxItems, may be lower.
	static constexpr std::size_t maxWatchedItems = 1024;

	// How the device pushes the watched Fields.
	struct WatchOptions {
		// Every: all of them each period. Changed: only those whose value
		// changed, checked each period, and all of them heartbeatMs after the last
		// push that had all: so long an old value may stand when a push was lost. A
		// device built before SDK 1.8.0 sends an empty push instead, when nothing
		// changed for so long, and what was lost stands until it changes again.
		protocol::encoded::subscribe::Mode mode = protocol::encoded::subscribe::Mode::Every;
		std::uint32_t periodMs = 100;
		// Changed only: at least the period; 0 picks ten periods, at least 1 s.
		std::uint32_t heartbeatMs = 0;
		// The device ends a subscription not renewed within it; the session
		// renews at half. At least 3 s, as the session renews on its heartbeat.
		std::uint32_t leaseMs = 10000;

		// Every Field each periodMs:  session.watch(paths, WatchOptions::every(100), ...)
		[[nodiscard]] static constexpr WatchOptions every(std::uint32_t periodMs) noexcept
		{
			return {protocol::encoded::subscribe::Mode::Every, periodMs};
		}

		// Only the Fields that changed, looked at each periodMs, and a heartbeat
		// each heartbeatMs (0: ten periods, at least 1 s).
		[[nodiscard]] static constexpr WatchOptions changed(std::uint32_t periodMs,
		                                                    std::uint32_t heartbeatMs = 0) noexcept
		{
			return {protocol::encoded::subscribe::Mode::Changed, periodMs, heartbeatMs};
		}
	};

	// One push of the watch, on the owner thread: its Fields as ReadMany items
	// (borrowing the frame for the call), the pushes missed since the last one,
	// whether it was a heartbeat, and when its last byte arrived
	// (steadyNowNs()). It must not throw; it may call watch() or stopWatching().
	using WatchCallback = std::function<void(const encoded::PushEvent&, qint64 arrivalNs)>;

	// One push of a watch by paths, decoded, on the owner thread:
	//   for (const auto& item : values) show(paths[item.index], item.value.get<float>());
	// Each value carries the position of its path; Every holds them all,
	// Changed those that changed. The values borrow the push
	// for the call. It must not throw; it may call watch() or stopWatching().
	using WatchValuesCallback =
	    std::function<void(const read_many::WatchValues& values, qint64 arrivalNs)>;

	// A push this session did not ask for (SUB-2): another session's, or one a
	// device sends on its own - no watch of this session behind it. Only of a device built
	// before SDK 1.8.0: a push of a list names nothing that could be handed on. Its
	// session and sequence as the frame says them, and its Fields as ReadMany
	// items with their ids, borrowing the frame for the call:
	//   for (const auto item : push.items) show(item.id, item.status, item.payload);
	struct UnsolicitedPush {
		std::uint32_t session = 0, sequence = 0;
		protocol::encoded::subscribe::ItemsResult items{};
	};

	using UnsolicitedPushCallback =
	    std::function<void(const UnsolicitedPush& push, qint64 arrivalNs)>;

	using StorageFactory = std::function<std::shared_ptr<ConnectionStorage>(QByteArray)>;
	explicit ConnectionSession(QObject* parent = nullptr);
	// Advanced seam for an existing host's outcome slots. The factory supplies
	// storage only; this session remains the sole admission/progress owner.
	explicit ConnectionSession(StorageFactory factory, QObject* parent = nullptr);
	~ConnectionSession() override;
	Q_INVOKABLE bool connectTcpReference(const QString& host, quint16 port);
	// Any medium (SessionTransport.hpp): a TcpTransport or a SerialTransport
	// given its target, taken and opened here. A session that must be
	// recovered is recovered only with the same target. False, with
	// lastError() saying why, when nothing was opened.
	bool connectTransport(std::unique_ptr<SessionTransport> transport);

	// The types of the device (DeviceTypes.hpp). In a program that was built with
	// them every connection, the first and each one after it, begins with the
	// device's description held against the one the types were made from. When the
	// two are not the same the device is refused as a whole: ready() stays false, and
	// no value was read or written, no Command or Service called and nothing
	// subscribed to. What such a device has been asked for is its list of files,
	// its description, its capability files, its identity, and to take the
	// session's number. The session does not connect again by itself, and there
	// is no switch to go on all the same.
	//
	// Which set, for a program that has several: its name. A program with one set
	// need not say it: every connection takes that one. With two or more
	// connecting is refused until it is said. "" is none, on purpose: a device
	// used by its names beside one with types. A connection keeps what was said
	// when it began. A program without types compares nothing; one that was built
	// with them and has none, since its linker left them out, is refused until "" is
	// said. May still change.
	void setTypes(const QString& name);
	// The set's name: the one said, or the program's only one; empty otherwise.
	// May still change.
	QString types() const;

	// The device the last connection was refused for, since it is not the one the
	// types were made for. May still change.
	struct RefusedDevice {
		// Its description, whole, to compare (DescriptionChanges.hpp) or to keep.
		// Empty when it has none that can be read: lastError() says so.
		QByteArray descriptor;
		// From its identity; each empty when the device does not say it.
		QString name, model, firmware;
		// Another product, not another firmware of the same one
		// (DescriptionChanges::otherDevice).
		bool otherDevice = false;
	};

	// There from the moment that connection has ended, with lastError() saying the
	// same in English, until the next one is asked for. Whoever connects again
	// after an error does not while this has a value: the device would be refused
	// again. May still change.
	std::optional<RefusedDevice> refusedDevice() const;

	Q_INVOKABLE void disconnect();
	Q_INVOKABLE void close();
	bool ready() const;
	bool connecting() const;
	// The last connection ended with a request on its way. The next one is with the same
	// target then, whose opening shows that the request is over there.
	bool recoveryRequired() const;
	// Any device may be connected next: call it when a person connects, whatever to, and not
	// from code that tries again by itself, which looks for the device that went. Every
	// outcome was told as that connection ended, once, and no session has the number of
	// another, so nothing of the first device reaches the next. What a write, a Command or a
	// Service without an answer did on the first one stays not known, and is never sent
	// again. Nothing where nothing is owed. May still change.
	Q_INVOKABLE void giveUpRecovery();
	// Where the last connection was asked for, as its transport says it (SessionTransport::target()):
	// "tcp:10.0.0.5:5577", "serial:COM6"; empty before the first. An address, and not which
	// device is there: that is deviceId(). May still change.
	Q_INVOKABLE QString target() const;
	QString lastError() const;
	bool busy() const noexcept;
	bool readManySupported() const noexcept;
	std::optional<read_many::wire::Capability> readManyCapability() const noexcept;
	bool batchSupported() const noexcept;
	std::optional<batch::wire::Capability> batchCapability() const noexcept;
	// Device-pushed values (doc/DevicePushedValues.md): whether the device lists
	// /telemetry/subscribe.bin with a capability this side reads. It is read as
	// the connection becomes ready, so it turns true a little after ready(),
	// with admissionChanged().
	bool pushSupported() const noexcept;
	std::optional<protocol::encoded::subscribe::Capability> pushCapability() const noexcept;
	// Why pushSupported() is false, as a clause that fits after a colon; empty when it is true:
	// "the device pushes values in a form that this program does not know: build it with a newer
	// SDK". admissionChanged() comes when it is known. May still change.
	QString pushProblem() const;
	// The same of a device that offers lists (SDK 1.8.0), nothing of one before: with it
	// lists::mostPushBytes() says how many values one watch may hold. May still change.
	std::optional<protocol::encoded::lists::Capability> listCapability() const noexcept;
	// Asks the device to push these Fields instead of being polled for them:
	// the session writes subscribe.bin, renews it at half the lease, and ends it
	// with stopWatching(), another watch() (which replaces it) or the
	// connection. One watch at a time; callback runs for each of its pushes.
	// False, with nothing sent and a watch already running left as it is, when
	// push is not supported, callback is empty, or the watch is not one the
	// device's capability takes: no id, more than its maxItems or
	// maxWatchedItems, an id twice, a mode it does not offer, a period,
	// heartbeat or lease outside it; problem, when given, says which in
	// English, as a clause that fits after a colon. The device may still
	// refuse a Field it cannot push (one that is not a scalar): watchState()
	// says so.
	bool watch(std::span<const std::uint32_t> ids, const WatchOptions& options,
	           WatchCallback callback, QString* problem = nullptr);
	// The same by the Fields' paths, with each push decoded:
	//   QString problem;
	//   if (!session.watch({"adc/Ua", "adc/Ub"}, WatchOptions::every(100),
	//                      [](const read_many::WatchValues& values, qint64) { ... }, &problem))
	//       qWarning() << "Cannot watch:" << problem;
	// Each path a number, a bool or an enum, none twice: a Field of its own, or a member or an
	// element within one, "scope/Samples[3]" (of a device built before SDK 1.8.0 whole Fields
	// only). A misspelt path, a Command, a whole struct or array is refused here,
	// before anything is sent, with problem naming the path.
	bool watch(const QStringList& paths, const WatchOptions& options, WatchValuesCallback callback,
	           QString* problem = nullptr);
	// Ends the watch: the device is told to stop, and no callback runs after this.
	void stopWatching();
	// Runs for each push this session did not ask for, on the owner thread,
	// from the next one on; empty stops it. A push that is not well formed is
	// not handed on. It must not throw. The values were dropped before SUB-2.
	void setUnsolicitedPushCallback(UnsolicitedPushCallback callback);
	// How many such pushes came on this connection, well formed; a new
	// connection starts at 0. unsolicitedPushed() says when it moves.
	quint64 unsolicitedPushes() const noexcept;
	// How many answers the line lost on this connection, which the session asked for again
	// without a word: what was read came some hundred milliseconds later, and nothing that
	// changes the device was sent twice. Only a serial line loses any. A new connection
	// starts at 0, and when it is over the count stays until the next one. For telling a
	// person that the cable or its baud rate is not good; answerLost() says when it moves.
	// May still change.
	quint64 lostAnswers() const noexcept;
	// When the last of them was noticed; not valid while there is none. May still change.
	QDateTime lastLostAnswer() const;
	WatchState watchState() const noexcept;
	// Why the watch was Refused, in English, as a clause that fits after a
	// colon; empty otherwise.
	QString watchProblem() const;
	// Whether the device's files can be read on this connection: it is ready,
	// or connected files only, and its transport frames Resource replies.
	bool filesSupported() const noexcept;
	// Connected to a device that lists its files correctly but offers no usable
	// descriptor: telemetry is unavailable (ready() is false), its files are not.
	bool filesOnly() const noexcept;
	Limitation limitation() const noexcept;
	QString limitationText() const;
	// The paths the device listed while connecting, in its order; empty when
	// discovery did not get that far. For naming a mistyped descriptor.
	QStringList discoveredPaths() const;
	// The descriptor's size when DescriptorSize limited the connection.
	quint64 refusedDescriptorSize() const noexcept;
	// Reading the descriptor while connecting, for a progress bar: bytes so far
	// of its size; both zero until the device has said how big it is.
	quint64 descriptorReceived() const noexcept;
	quint64 descriptorTotal() const noexcept;

	IdentityState identityState() const noexcept;
	// The unit's id, which never changes ([A-Za-z0-9._-], at most 64 bytes),
	// and the name its user gave it (may be empty); empty unless Known.
	QString deviceId() const;
	QString deviceName() const;
	QString deviceModel() const;
	QString deviceFirmware() const;
	// Why the identity file is Unreadable, in English; empty otherwise.
	QString identityProblem() const;
	// Whether the device can be renamed now: its identity is Known, its Stat
	// says Writable, and no rename is running.
	bool renamable() const noexcept;
	// Whether the device keeps a new name across a restart: its identity's Stat
	// says Savable. Known before a rename, for what a dialog says.
	bool keepsName() const noexcept;
	// The most bytes of UTF-8 a name holds: 64, or fewer when the device takes
	// no request long enough for that beside the rest of its identity (0: for
	// any name). 64 without a device.
	int maxNameBytes() const noexcept;
	// Renames the device: writes its identity file whole with the new name
	// (the id, model and firmware as read), saves it when keepsName(), then
	// reads it back; renameFinished says how it ended. Renamed means the file
	// reads back with another name than before - the device decides what it
	// serves. False, with no signal, when it cannot start: not renamable(),
	// the name it already has, or one an identity cannot hold or the device
	// has no room for (nameProblem()).
	Q_INVOKABLE bool rename(const QString& name);
	// Why a name cannot be a device's name, in English, as a clause that fits
	// after a colon; empty when it can.
	Q_INVOKABLE QString nameProblem(const QString& name) const;

	ModbusMapState modbusMapState() const noexcept;
	// The bytes of modbus.bin once Known, checked: modbus_map::parse() takes
	// them, their fingerprint is this connection's descriptor's, and every entry
	// names one of its endpoints of the entry's category - a Field, or a
	// Command or Service whose part it is (MB-1d). Read entries with
	// modbus_map::entryAt() and join them to the descriptor for paths, types
	// and units. Empty unless Known.
	QByteArray modbusMap() const;
	// Why the map is Unreadable, in English; empty otherwise.
	QString modbusMapProblem() const;

	// Whether path names one of the SDK's own files (descriptor.bin, values.bin,
	// identity.bin, session.bin, read-many.bin, batch.bin, subscribe.bin,
	// modbus.bin under /telemetry/): submitResource refuses a WRITE or SAVE to
	// it, whatever its Stat says. A program uses it not to offer such a write.
	Q_INVOKABLE bool protocolFile(const QString& path) const noexcept;

	// Cancels a request of this session's queue that has not been sent yet; its
	// callback then reports Cancelled on the owner loop's next turn. False when
	// there is nothing to cancel, and for a request already handed to the
	// transport: it completes or times out, and no connection goes into
	// recovery because of a cancel.
	bool cancel(client::RequestHandle handle) noexcept;

	// A raw Resource List, Stat, Read, Write or Save on this session's one
	// queue. This makes the session a files client: files::list, stat, read,
	// write, save, FileReader and FileWriter take it directly. Here a WRITE or
	// SAVE to one of the SDK's own files (descriptor.bin, values.bin,
	// identity.bin, session.bin, read-many.bin, batch.bin, subscribe.bin,
	// modbus.bin under /telemetry/) is refused with ReadOnly - those are the protocol's; the
	// identity changes only through rename(), a subscription only through
	// watch(). An RPC mailbox such as /telemetry/rpc.bin is
	// written through here by its client. doc/DeviceFileConventions.md lists
	// every file. The reply view ends at callback return.
	template<class F>
	client::Submission submitResource(client::Input request, std::uint32_t replyBytes, F&& callback,
	                                  std::uint32_t timeoutMs = 30000) noexcept
	{
		static_assert(
		    std::is_nothrow_invocable_v<std::decay_t<F>&, const client::ResultView&>,
		    "The callback must be noexcept: add noexcept to the lambda, [&](const auto& result) noexcept { ... }");
		static_assert(
		    std::is_nothrow_constructible_v<std::decay_t<F>, F&&>,
		    "The callback must be moved in without throwing: capture what it needs by reference or by noexcept-movable values");
		if (writeRefused(request))
			return {client::Status::ReadOnly, {}};
		client::Status status;
		if (const auto files = filesOnlyStorage(status)) {
			if (!filesSupported())
				return {client::Status::Unsupported, {}};
			// Reject before retention hides the pointer from the client's preflight.
			if constexpr (std::is_pointer_v<std::remove_reference_t<F>>)
				if (!callback)
					return {client::Status::InvalidArgument, {}};
			return pumpAfter(files->client.submitResource(
			    request, replyBytes,
			    [files, callable = std::forward<F>(callback)](
			        const client::ResultView& result) mutable noexcept {
				    callable(result);
			    },
			    timeoutMs));
		}
		if (status != client::Status::Ok)
			return {status, {}};
		auto owner = operationStorage(status);
		if (!owner)
			return {status, {}};
		if (!filesSupported())
			return {client::Status::Unsupported, {}};
		if constexpr (std::is_pointer_v<std::remove_reference_t<F>>)
			if (!callback)
				return {client::Status::InvalidArgument, {}};
		return pumpAfter(files::Submitter<HostWorkbench>::submit(
		    owner->inspector, request, replyBytes,
		    [owner, callable = std::forward<F>(callback)](
		        const client::ResultView& result) mutable noexcept {
			    callable(result);
		    },
		    timeoutMs));
	}

	struct BatchRequest {
		client::Operation operation;
		std::uint32_t id;
		client::Input payload;
	};

	// One bounded request through the existing FIFO. Explicit invocation is
	// authorization; GUI hosts apply their shared mutation permission first.
	// Request spans end at return; result views end at callback return.
	template<class F>
	client::Submission batch(std::span<const BatchRequest> requests, F&& callback,
	                         std::uint32_t timeoutMs = 30000) noexcept
	{
		static_assert(
		    std::is_nothrow_invocable_v<std::decay_t<F>&, const batch::BatchResult&>,
		    "The callback must be noexcept: add noexcept to the lambda, [&](const auto& result) noexcept { ... }");
		static_assert(
		    std::is_nothrow_constructible_v<std::decay_t<F>, F&&>,
		    "The callback must be moved in without throwing: capture what it needs by reference or by noexcept-movable values");
		client::Status status;
		auto owner = operationStorage(status);
		if (!owner)
			return {status, {}};
		if (!owner->batch)
			return {client::Status::Unsupported, {}};
		if (requests.empty() || requests.size() > batch::wire::maxItems || !timeoutMs ||
		    timeoutMs > client::maxTimeoutMs)
			return {client::Status::InvalidArgument, {}};
		if constexpr (std::is_pointer_v<std::remove_reference_t<F>>)
			if (!callback)
				return {client::Status::InvalidArgument, {}};
		SubmissionScope scope{*this};
		std::array<batch::Endpoint, batch::wire::maxItems> endpoints{};
		std::array<client::Input, batch::wire::maxItems> payloads{};
		bool mutation = false;
		for (std::size_t i = 0; i < requests.size(); ++i) {
			endpoints[i] = {requests[i].operation, requests[i].id};
			payloads[i] = requests[i].payload;
			mutation = mutation || requests[i].operation != client::Operation::FieldRead;
		}
		const auto binding = batch::bindBatch(owner->inspector, owner->backend, *owner->batch,
		                                      std::span{endpoints}.first(requests.size()));
		if (!binding)
			return {binding.status, {}};
		const auto submitted = batch::batch(
		    owner->inspector, binding.binding, std::span{payloads}.first(requests.size()),
		    owner->batchScratch,
		    [owner, callable = std::forward<F>(callback)](
		        const batch::BatchResult& result) mutable noexcept {
			    callable(result);
		    },
		    timeoutMs);
		scope.accepted = bool(submitted);
		scope.mutation = scope.accepted && mutation;
		// Written on the owner loop's next turn, not the timer's next tick.
		return pumpAfter(submitted);
	}

	// Snapshot-preserving operations over the same Workbench/FIFO. Result views
	// borrow storage only during callback; accepted callbacks retain that storage
	// through Session retirement. These guards never advance process()
	// synchronously: an accepted request queues one on the owner loop's next
	// turn (pumpSoon), so it is written then, not on the timer's next tick.
	template<class F>
	client::Submission readMany(std::span<const std::uint32_t> ids, F&& callback,
	                            std::uint32_t timeoutMs = 30000) noexcept
	{
		static_assert(
		    std::is_nothrow_invocable_v<std::decay_t<F>&, const read_many::ReadManyResult&>,
		    "The callback must be noexcept: add noexcept to the lambda, [&](const auto& result) noexcept { ... }");
		static_assert(
		    std::is_nothrow_constructible_v<std::decay_t<F>, F&&>,
		    "The callback must be moved in without throwing: capture what it needs by reference or by noexcept-movable values");
		client::Status status;
		auto owner = operationStorage(status);
		if (!owner)
			return {status, {}};
		if (!owner->readMany)
			return {client::Status::Unsupported, {}};
		if (!timeoutMs || timeoutMs > client::maxTimeoutMs)
			return {client::Status::InvalidArgument, {}};
		if constexpr (std::is_pointer_v<std::remove_reference_t<F>>)
			if (!callback)
				return {client::Status::InvalidArgument, {}};
		const auto binding =
		    read_many::bindReadMany(owner->inspector, owner->backend, *owner->readMany, ids, true);
		if (!binding)
			return {binding.status, {}};
		return pumpAfter(read_many::readMany(
		    owner->inspector, binding.binding,
		    [owner, callable = std::forward<F>(callback)](
		        const read_many::ReadManyResult& result) mutable noexcept {
			    callable(result);
		    },
		    timeoutMs, true));
	}

	template<class F>
	client::Submission readFieldValue(std::uint32_t id, F&& callback,
	                                  std::uint32_t timeoutMs = 30000) noexcept
	{
		static_assert(
		    std::is_nothrow_invocable_v<std::decay_t<F>&, const dynamic::DynamicResult&>,
		    "The callback must be noexcept: add noexcept to the lambda, [&](const auto& result) noexcept { ... }");
		static_assert(
		    std::is_nothrow_constructible_v<std::decay_t<F>, F&&>,
		    "The callback must be moved in without throwing: capture what it needs by reference or by noexcept-movable values");
		client::Status status;
		auto owner = operationStorage(status);
		if (!owner)
			return {status, {}};
		if (!timeoutMs || timeoutMs > client::maxTimeoutMs)
			return {client::Status::InvalidArgument, {}};
		if constexpr (std::is_pointer_v<std::remove_reference_t<F>>)
			if (!callback)
				return {client::Status::InvalidArgument, {}};
		const auto binding = owner->inspector.bindField(id);
		if (!binding)
			return {binding.status, {}};
		return pumpAfter(read_many::readFieldValue(
		    owner->inspector, binding.endpoint,
		    [owner, callable = std::forward<F>(callback)](
		        const dynamic::DynamicResult& result) mutable noexcept {
			    callable(result);
		    },
		    timeoutMs, true));
	}

	// A Field, a Command or a Service by its path, resolved once against this
	// connection: group/.../name, then .member and [i] for part of a Field.
	// Its calls go through the session, so nothing waits for wake():
	//   const auto gain = session.endpoint("adc/Config.Gain");   // reads a member
	//   session.endpoint("adc/Rate").write(1000, done);           // a number, or "1000"
	//   session.endpoint("adc/Mode").write("Run", done);          // an enum by name
	//   session.endpoint("adc/Reset").call(done);                 // a Command without a request
	// Values take the shapes of toVariant() (qt/Values.hpp): a number, a bool,
	// an enum's name, text for any of them, a QVariantMap for a struct and a
	// QVariantList for an array. An Endpoint resolved on one connection is
	// refused (NotAdmitted) on the next; resolve it again.
	class Endpoint {
	public:
		Endpoint() noexcept = default;

		// Resolved: problem() is empty.
		[[nodiscard]] bool valid() const noexcept
		{
			return status_ == dynamic::PathStatus::Ok;
		}

		[[nodiscard]] explicit operator bool() const noexcept
		{
			return valid();
		}

		[[nodiscard]] dynamic::PathStatus status() const noexcept
		{
			return status_;
		}

		// Why the path did not resolve, in English, naming the path; empty when
		// it did. A write or a call says why it is refused through its own
		// problem argument.
		[[nodiscard]] QString problem() const
		{
			return problem_;
		}

		[[nodiscard]] QString path() const
		{
			return path_;
		}

		[[nodiscard]] std::uint32_t id() const noexcept
		{
			return id_;
		}

		[[nodiscard]] descriptor::Category category() const noexcept
		{
			return category_;
		}

		// Part of a Field (.member or [i]): readable, not writable on its own.
		[[nodiscard]] bool member() const noexcept
		{
			return member_;
		}

		// A whole Field the device lets a host write.
		[[nodiscard]] bool writable() const noexcept
		{
			return valid() && category_ == descriptor::Category::Field && !member_ &&
			       (capabilities_ & static_cast<std::uint8_t>(descriptor::Capability::Writable));
		}

		// Reads the Field; a member's path gives the member's value. The
		// callback gets a DynamicResult; toVariant(result.value) is the value
		// in Qt's shapes. A read is never refused because a write or a call is
		// still out. Refused before anything is sent, problem says why.
		template<class F>
		    requires(!detail::AskerPointer<F>)
		client::Submission read(F&& callback, std::uint32_t timeoutMs = 30000,
		                        QString* problem = nullptr) const noexcept
		{
			client::Status status;
			auto owner = current(status);
			if (!owner)
				return refused(status, problem);
			if (category_ != descriptor::Category::Field)
				return refusedPath(dynamic::PathStatus::WrongKind, "read", problem);
			if (!member_)
				return explained(
				    session_->readFieldValue(id_, std::forward<F>(callback), timeoutMs), problem,
				    false);
			return explained(
			    session_->readFieldValue(
			        id_,
			        [owner, leaf = leaf_, offset = offset_, size = size_,
			         fn = std::forward<F>(callback)](
			            const dynamic::DynamicResult& whole) mutable noexcept {
				        dynamic::DynamicResult part{whole.operation, whole.valueStatus, {}};
				        if (whole.hasValue()) {
					        const auto bytes = whole.value.bytes();
					        const auto view =
					            bytes && offset + size <= bytes.value.size()
					                ? owner->schema.view(leaf, bytes.value.subspan(offset, size))
					                : runtime::Result<runtime::DynamicValueView>{
					                      runtime::Status::InvalidPayload, {}};
					        part.valueStatus = view ? dynamic::ValueStatus::Ok
					                                : dynamic::ValueStatus::InvalidPayload;
					        if (view)
						        part.value = view.value;
				        }
				        fn(part);
			        },
			        timeoutMs),
			    problem, false);
		}

		// Writes the whole Field from value. Refused before anything is sent -
		// InvalidArgument, or ReadOnly for a Field the device does not let a
		// host write - with problem saying why: a Command, a member, a value
		// that does not fit the Field's type. One change is out at a time: a
		// second write or call is refused with Busy ("another change is still
		// on its way") until the first has completed.
		template<class F>
		client::Submission write(const QVariant& value, F&& callback,
		                         std::uint32_t timeoutMs = 30000, QString* problem = nullptr) const
		{
			client::Status status;
			auto owner = current(status);
			if (!owner)
				return refused(status, problem);
			const auto kind = category_ != descriptor::Category::Field
			                      ? dynamic::PathStatus::WrongKind
			                  : member_     ? dynamic::PathStatus::MemberWrite
			                  : !writable() ? dynamic::PathStatus::ReadOnly
			                                : dynamic::PathStatus::Ok;
			if (kind != dynamic::PathStatus::Ok)
				return refusedPath(kind, "write", problem);
			QByteArray bytes;
			if (!encodeValue(owner->schema, type_, value, bytes, problem))
				return {client::Status::InvalidArgument, {}};
			return explained(session_->submitOperation(owner, client::Operation::FieldWrite, id_,
			                                           bytes, std::forward<F>(callback), timeoutMs),
			                 problem, true);
		}

		// Calls the Command or the Service with request (nothing for one that
		// takes none); a Service's callback gets its response as the result's value.
		template<class F>
		client::Submission call(const QVariant& request, F&& callback,
		                        std::uint32_t timeoutMs = 30000, QString* problem = nullptr) const
		{
			client::Status status;
			auto owner = current(status);
			if (!owner)
				return refused(status, problem);
			if (category_ == descriptor::Category::Field)
				return refusedPath(dynamic::PathStatus::WrongKind, "call", problem);
			QByteArray bytes;
			if (!encodeValue(owner->schema, type_, request, bytes, problem))
				return {client::Status::InvalidArgument, {}};
			return explained(session_->submitOperation(owner,
			                                           category_ == descriptor::Category::Command
			                                               ? client::Operation::Command
			                                               : client::Operation::Service,
			                                           id_, bytes, std::forward<F>(callback),
			                                           timeoutMs),
			                 problem, true);
		}

		template<class F>
		    requires(!detail::AskerPointer<F>)
		client::Submission call(F&& callback, std::uint32_t timeoutMs = 30000,
		                        QString* problem = nullptr) const
		{
			return call(QVariant{}, std::forward<F>(callback), timeoutMs, problem);
		}

		// The same three with the asker first, usually this, and one shape of
		// answer (Answer.hpp): its value or the reason there is none, a refusal
		// before anything is sent included.
		//   limit.read<float>(this, [this, limit](const auto& now) {
		//       if (!now) return say(now.problem());
		//       limit.write(this, now.value() + 0.5F, [this](const auto& answer) {
		//           say(answer ? "done" : answer.problem());
		//       });
		//   });
		// The callback runs once for each request, whatever becomes of it, on a
		// turn of the event loop of its own: it may ask for the next thing at
		// once, and need not be noexcept. It does not run once the asker, an
		// object of the session's thread, is gone; the request goes on. Nothing
		// is ever sent twice. What the program has wrong - a path this device
		// does not have, a T the value is not, a value that does not fit - is
		// also said in Qt's log, once for each path on a connection.
		// May still change.

		// The Field's value, or a member's, as T: a number (a real one takes a
		// whole one too), bool, QString (an enum's name, a number's text),
		// QVariantMap for a struct, QVariantList for an array; without <T>,
		// QVariant, whatever it is. Another T is refused before anything is sent.
		template<class T = QVariant, detail::Asker A, detail::Hears<T> F>
		void read(A* asker, F&& done, std::uint32_t timeoutMs = 30000) const
		{
			ask<T>(detail::Verb::Read, asker, std::forward<F>(done), {}, timeoutMs);
		}

		// Writes the whole Field from a bool, a number, text, an enum's name, a
		// QVariantMap or a QVariantList. Without done, a write that was not done
		// is said in Qt's log.
		template<detail::Asker A, class V = QVariant, detail::Hears<void> F = detail::Unheard>
		void write(A* asker, V&& value, F&& done = {}, std::uint32_t timeoutMs = 30000) const
		{
			ask<void>(detail::Verb::Write, asker, std::forward<F>(done),
			          detail::given(std::forward<V>(value)), timeoutMs);
		}

		// Calls the Command or the Service, one that takes nothing or with its
		// request; call<T>() gives a Service's response as T, as read<T>() does.
		// Without done, a call that was not done is said in Qt's log.
		template<class T = void, detail::Asker A, detail::Hears<T> F = detail::Unheard>
		void call(A* asker, F&& done = {}, std::uint32_t timeoutMs = 30000) const
		{
			ask<T>(detail::Verb::Call, asker, std::forward<F>(done), {}, timeoutMs);
		}

		template<class T = void, detail::Asker A, class V = QVariant,
		         detail::Hears<T> F = detail::Unheard>
		    requires(!detail::Hears<V, T>)
		void call(A* asker, V&& request, F&& done = {}, std::uint32_t timeoutMs = 30000) const
		{
			ask<T>(detail::Verb::Call, asker, std::forward<F>(done),
			       detail::given(std::forward<V>(request)), timeoutMs);
		}

	private:
		friend class ConnectionSession;

		// The connection's storage while it is the one this was resolved on.
		std::shared_ptr<ConnectionStorage> current(client::Status& status) const noexcept;
		client::Submission refused(client::Status status, QString* problem) const;
		client::Submission refusedPath(dynamic::PathStatus status, std::string_view method,
		                               QString* problem) const;
		// A refusal of the session itself, with words when problem is empty:
		// change is a write or a call.
		client::Submission explained(client::Submission submitted, QString* problem,
		                             bool change) const;

		template<class T, class F>
		void ask(detail::Verb verb, const QObject* asker, F&& done, const QVariant& value,
		         std::uint32_t timeoutMs) const
		{
			constexpr auto shape = detail::shapeOf<T>();
			static_assert(shape != detail::Shape::Unknown,
			              "read<T>() and call<T>() give a bool, a number, QString (an enum's "
			              "name), QVariantMap (a struct), QVariantList (an array) or QVariant");
			ask(verb, shape, value, timeoutMs,
			    std::make_shared<detail::Asked<T, std::decay_t<F>>>(asker, std::forward<F>(done),
			                                                        path_));
		}

		// Sends it through the calls above, which carry no template of the caller's here.
		void ask(detail::Verb verb, detail::Shape shape, const QVariant& value,
		         std::uint32_t timeoutMs, const std::shared_ptr<detail::Request>& request) const;
		// Why this endpoint's value cannot be taken in shape; empty when it can,
		// or when the request itself will be refused with its own reason.
		QString unfit(detail::Shape shape, bool call) const;
		// Whether a refusal is the program's mistake; it is in Qt's log then,
		// once for each path on a connection.
		bool mistaken(client::Status status, const QString& why) const;

		QPointer<ConnectionSession> session_;
		std::weak_ptr<ConnectionStorage> storage_;
		QString path_, problem_;
		dynamic::PathStatus status_ = dynamic::PathStatus::NotAdmitted;
		std::uint32_t id_ = 0, offset_ = 0, size_ = 0;
		TypeId type_ = 0, leaf_ = 0, response_ = 0;
		descriptor::Category category_ = descriptor::Category::Field;
		std::uint8_t capabilities_ = 0;
		bool member_ = false;
	};

	// The endpoint at path on this connection; when it does not resolve,
	// valid() is false and problem() says why, naming the path.
	Endpoint endpoint(const QString& path) const;

	// The session's own storage and Workbench, for hosts that submit to the
	// Workbench directly (a Configurator's refresh or apply). The session runs
	// only when it has work and cannot see a request submitted past it: call
	// wake() after every request accepted there, or it waits for the idle
	// heartbeat - up to a second - before it is written.
	std::shared_ptr<ConnectionStorage> storage() const;
	HostWorkbench* workbench() const;
	// Queues one process() on the owner loop's next turn, coalesced, as the
	// session's own submissions do. For requests submitted past the session
	// through workbench() or storage(). Owner thread only; safe from a
	// completion callback, and nothing when not connected.
	void wake() noexcept;
	// Useful when one host also admits other explicit transport profiles. It
	// cannot lower/reuse a session number and performs no native processing.
	bool reserveSessionsThrough(quint32 lastUsed);
	void setWriteChunkBytes(int bytes);
	// The longest an exchange that carries no request of its own (discovery)
	// waits for its reply. A request's exchange waits as long as the request's
	// own timeoutMs. Zero, the default, leaves it to the transport: 10 s over
	// TCP, and over serial the airtime of the frame at the line's baud rate.
	void setExchangeTimeout(int milliseconds);
	// The session queues this on the owner loop's next turn when a request is
	// accepted or cancelled, when wake() is called, when the transport has
	// handed a packet over or a reply arrives, and again after a pass that
	// settled a reply or completed a request. A backstop timer calls it every
	// 100 ms while anything is pending, for deadlines; an idle session runs
	// nothing but a 1 s heartbeat that only looks for un-woken work. Exposed for
	// controlled owner-loop/test integration; recursive calls do not advance
	// native work.
	void process();
Q_SIGNALS:
	// Synchronous: detach presentation BEFORE closing/draining native work.
	void aboutToRetire();
	void admissionChanged();
	// Accepted mutating batch retired native drafts/snapshots before this signal.
	// Presentation siblings retire their owned caches, without changing admission.
	void dataInvalidated();
	// Only after the core callback stack has returned. Borrowing UI adapters
	// consume owned outcome slots here; no Qt publication occurs inside core.
	// Emitted after a pass that wrote a packet, settled a reply or completed a
	// request, and on an error or retirement; never by an idle session, so it
	// is not a clock.
	void progressed();
	void stateChanged();
	void discoveryProgressed();
	void identityChanged();
	// A rename ended, after identityChanged showed the name read back. The
	// problem is empty for Renamed and RenamedUntilRestart; otherwise one
	// plain clause, in English, that fits after a colon.
	void renameFinished(RenameResult result, const QString& problem);
	// watchState() or watchProblem() changed.
	void watchChanged();
	// A push this session did not ask for came (unsolicitedPushes()).
	void unsolicitedPushed();
	// lostAnswers() and lastLostAnswer() changed. May still change.
	void answerLost();
	// modbusMapState(), modbusMap() or modbusMapProblem() changed.
	void modbusMapChanged();

private:
	// A generated <name>::Device asks through the same queue (detail/TypedDevice.hpp).
	friend struct detail::TypedCalls;
	// Whether request is a WRITE or SAVE to one of the SDK's own files from outside the session.
	bool writeRefused(client::Input request) const noexcept;
	std::shared_ptr<ConnectionStorage> operationStorage(client::Status& status) const noexcept;
	// The files-only storage when connected files only. Otherwise null, with
	// status Ok when the caller should try the telemetry storage, or the reason.
	std::shared_ptr<FilesOnlyStorage> filesOnlyStorage(client::Status& status) const noexcept;
	// Queues one process() on the owner loop's next turn, coalesced: a reply
	// or an accepted request moves without waiting for the timer's tick.
	void pumpSoon() noexcept;

	client::Submission pumpAfter(client::Submission submitted) noexcept
	{
		if (submitted)
			pumpSoon();
		return submitted;
	}

	// One FieldWrite, Command or Service with payload on the session's FIFO,
	// as a mutation: dataInvalidated() follows an accepted one.
	template<class F>
	client::Submission submitOperation(const std::shared_ptr<ConnectionStorage>& owner,
	                                   client::Operation operation, std::uint32_t id,
	                                   const QByteArray& payload, F&& callback,
	                                   std::uint32_t timeoutMs) noexcept
	{
		static_assert(
		    std::is_nothrow_invocable_v<std::decay_t<F>&, const dynamic::DynamicResult&>,
		    "The callback must be noexcept: add noexcept to the lambda, [&](const auto& result) noexcept { ... }");
		static_assert(
		    std::is_nothrow_constructible_v<std::decay_t<F>, F&&>,
		    "The callback must be moved in without throwing: capture what it needs by reference or by noexcept-movable values");
		if (!timeoutMs || timeoutMs > client::maxTimeoutMs)
			return {client::Status::InvalidArgument, {}};
		if constexpr (std::is_pointer_v<std::remove_reference_t<F>>)
			if (!callback)
				return {client::Status::InvalidArgument, {}};
		SubmissionScope scope{*this};
		const auto binding = workbench::bindOperation(owner->inspector, operation, id);
		if (!binding)
			return {binding.status, {}};
		const auto submitted = workbench::submitOperation(
		    owner->inspector, binding.endpoint,
		    client::Input{reinterpret_cast<const std::byte*>(payload.constData()),
		                  static_cast<std::size_t>(payload.size())},
		    [owner, callable = std::forward<F>(callback)](
		        const dynamic::DynamicResult& result) mutable noexcept {
			    callable(result);
		    },
		    timeoutMs);
		scope.accepted = scope.mutation = bool(submitted);
		return pumpAfter(submitted);
	}
	struct Impl;

	struct SubmissionScope {
		std::shared_ptr<Impl> state;
		bool mutation = false, accepted = false;
		explicit SubmissionScope(ConnectionSession&) noexcept;
		~SubmissionScope();
	};

	std::shared_ptr<Impl> d;
};
} // namespace telemetry::integration::qt
#endif
