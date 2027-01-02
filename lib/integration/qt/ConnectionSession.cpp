/*
 * @file ConnectionSession.cpp
 * @brief One Qt transport/session owner with explicit same-peer recovery.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 */
#include <integration/encoded/ListSubscriber.hpp>
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/DescriptionChanges.hpp>
#include <integration/qt/DeviceTypes.hpp>
#include <integration/qt/TcpTransport.hpp>
#include <integration/qt/detail/TypedDevice.hpp>
#include <wire/IdentityWire.hpp>
#include <wire/ModbusMapWire.hpp>
#include <wire/SubscribeWire.hpp>
#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtNetwork/QHostAddress>
#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <string_view>
#include <vector>

namespace telemetry::integration::qt {
struct ConnectionSession::Impl {
	QPointer<ConnectionSession> owner;
	StorageFactory factory;
	QTimer timer;
	std::shared_ptr<ConnectionStorage> current, retired;
	std::shared_ptr<FilesOnlyStorage> filesOnly;
	std::unique_ptr<SessionTransport> transport;
	ConnectionSession::Limitation limitation = ConnectionSession::Limitation::None;
	QStringList discoveredPaths;
	// The mistakes that are in Qt's log already, path and words (sayMistake()).
	QSet<QString> mistakes;
	QString limitationText;
	quint64 refusedDescriptorSize = 0, descriptorReceived = 0, descriptorTotal = 0;
	// Where the transport connects (SessionTransport::target()), and the one a
	// session to recover is with.
	QString target, peerAddress, retiredTarget, retiredAddress, error;
	quint32 lastSession = 0;
	quint64 generation = 0;
	// Zero leaves the exchange timeout to the transport: the serial line's follows
	// its baud rate. The bound of an exchange that carries a request is the request's.
	int writeChunk = 0, exchangeTimeout = 0;
	static constexpr int defaultExchangeTimeoutMs = 10000;
	bool connected = false, opening = false, terminal = false, working = false;
	// One process() already queued for the owner loop's next turn.
	bool pumpQueued = false;
	bool retiring = false, closeRequested = false, nativeActive = false;
	// A transport error that came while a pass was running (a nested event
	// loop in a completion delivers it): the pass retires with it when it ends.
	QString deferredError;

	// The types a connection is held to, and the device refused for them.
	struct Types {
		QString name;
		// setTypes() was called; name counts then, "" included.
		bool said = false;
		// The description this connection must have; empty when it is held to none.
		QByteArray required;
		// A device is being refused: its identity is read, so that the refusal can
		// name it, on a connection that is nobody else's. It still counts as connecting.
		bool refusing = false;
		ConnectionSession::RefusedDevice device;
		QString unread;
		std::optional<ConnectionSession::RefusedDevice> refused;
	} types;

	// The device's identity file: Stat, then Read until its end, one request
	// at a time. Completions only record; progress() submits the next step,
	// since a queue refuses submissions from inside its own completions.
	struct IdentityRead {
		enum class Step : std::uint8_t {
			Idle,
			Stat,
			Read,
			Done
		};
		Step step = Step::Idle;
		quint64 epoch = 0; // the connection it belongs to
		::resource::FileIndex index = 0;
		::resource::Cursor cursor = 0;
		::resource::FileSize size = 0;
		::resource::FileFlags flags = ::resource::FileFlag::None; // from its Stat
		unsigned idlePieces = 0;
		QByteArray bytes;
		bool due = false, inFlight = false, changed = false;
	} identityRead;

	ConnectionSession::IdentityState identityState = ConnectionSession::IdentityState::Absent;
	QString identityId, identityName, identityModel, identityFirmware, identityProblem;
	// The UTF-8 bytes of the id, the model and the firmware: a rename writes
	// them back with the name.
	std::size_t identityRestBytes = 0;

	// The device's Modbus map, /telemetry/modbus.bin: Stat, then Read until its
	// end like the identity, submitted only while the identity is not being
	// read, then checked against the connection's descriptor.
	struct MapRead {
		enum class Step : std::uint8_t {
			Idle,
			Stat,
			Read,
			Done
		};
		Step step = Step::Idle;
		quint64 epoch = 0; // the connection it belongs to
		::resource::FileIndex index = 0;
		::resource::Cursor cursor = 0;
		unsigned idlePieces = 0;
		QByteArray bytes;
		bool due = false, inFlight = false, changed = false;
	} mapRead;

	ConnectionSession::ModbusMapState mapState = ConnectionSession::ModbusMapState::Absent;
	QByteArray mapBytes;
	QString mapProblem;

	// While set, a WRITE or SAVE to one of the SDK's own files is let through:
	// only the session's own requests (the rename) set it.
	bool protocolWriteAllowed = false;

	struct ProtocolWrite {
		Impl& state;

		explicit ProtocolWrite(Impl& owner) noexcept : state(owner)
		{
			state.protocolWriteAllowed = true;
		}

		~ProtocolWrite()
		{
			state.protocolWriteAllowed = false;
		}

		ProtocolWrite(const ProtocolWrite&) = delete;
		ProtocolWrite& operator=(const ProtocolWrite&) = delete;
	};

	// Renaming: one WRITE of the whole identity file, SAVE step by step after
	// a clean WRITE when its Stat says Savable, then the file read back - after
	// every ending of the WRITE but a clean refusal.
	struct IdentityRename {
		enum class Step : std::uint8_t {
			Idle,
			Write,
			Save,
			ReadBack,
			Ended
		};
		Step step = Step::Idle;
		quint64 epoch = 0;
		QByteArray bytes;
		// The name before; why the WRITE's answer is unclear; why a name
		// taken is not kept; the ending's problem.
		QString oldName, unclear, unsaved, problem;
		std::array<std::byte, ::resource::protocol::wire::writeRequestHeaderSize +
		                          ::telemetry::protocol::identity::writtenBytes>
		    scratch{};
		::resource::Cursor saveCursor = 0;
		unsigned saveSteps = 0;
		ConnectionSession::RenameResult result = ConnectionSession::RenameResult::NotRenamed;
		// queued: the WRITE was handed to the queue; clean: it was taken whole.
		bool due = false, inFlight = false, queued = false, clean = false, saved = false;

		bool running() const noexcept
		{
			return step == Step::Write || step == Step::Save || step == Step::ReadBack;
		}
	} identityRename;

	// What a watch asks for: ids of a device built before SDK 1.8.0, items of one that
	// offers lists.
	struct Wanted {
		::telemetry::protocol::encoded::subscribe::Subscription settings;
		std::vector<std::uint32_t> ids;
		std::vector<::telemetry::protocol::encoded::lists::Item> items;
		// What the program wrote for each item, where it wrote a path.
		QStringList names = {};
	};

	// One push that was taken, in the form its device speaks. It borrows the frame.
	struct TakenPush {
		encoded::PushEvent event; // ids
		encoded::ListPushEvent list;
		::telemetry::protocol::encoded::lists::Held held;
		encoded::PushStatus status = encoded::PushStatus::NotOurs;
	};

	using WatchTaker = std::function<void(const TakenPush&, qint64 arrivalNs)>;

	// The one watch of a connection: a list that is agreed once, or a subscription by ids.
	// Everything around it is the same for both.
	class OneWatch {
		static constexpr auto most = ConnectionSession::maxWatchedItems;
		using Lists = ::telemetry::protocol::encoded::lists::Capability;

	public:
		bool start(const Wanted& wanted, quint32 session, ::resource::FileIndex file,
		           const std::optional<Lists>& offered)
		{
			using Mode = ::telemetry::protocol::encoded::lists::Mode;
			inList_ = offered.has_value();
			const auto& settings = wanted.settings;
			if (!inList_)
				return ids_.start(settings, wanted.ids, session, file);
			return list_.start({.mode = static_cast<Mode>(settings.mode),
			                    .periodMs = settings.periodMs,
			                    .heartbeatMs = settings.heartbeatMs,
			                    .leaseMs = settings.leaseMs},
			                   wanted.items, session, file, *offered);
		}

		void stop() noexcept
		{
			inList_ ? list_.stop() : ids_.stop();
		}

		// The write that went last was answered. ofThis: it was one of this watch, and not of
		// the one before it or its stop.
		void answered(bool good, bool ofThis) noexcept
		{
			if (inList_)
				good ? list_.accepted() : list_.refused();
			else if (ofThis && !good)
				ids_.refused();
		}

		// Nothing can be sent any more.
		void drop() noexcept
		{
			inList_ ? list_.drop() : ids_.refused();
		}

		bool running() const noexcept
		{
			return inList_ ? list_.running() : ids_.running();
		}

		// The device has the whole of it.
		bool agreed() const noexcept
		{
			return inList_ ? list_.agreed() : ids_.running();
		}

		// A write of a list waits to be sent: its next piece, or the list once more.
		bool pending() const noexcept
		{
			return inList_ && list_.pending();
		}

		quint32 session() const noexcept
		{
			return inList_ ? list_.session() : ids_.session();
		}

		std::span<const std::byte> due(std::uint32_t now) noexcept
		{
			return inList_ ? list_.due(now) : ids_.due(now);
		}

		void sent(std::uint32_t now) noexcept
		{
			inList_ ? list_.sent(now) : ids_.sent(now);
		}

		TakenPush onPush(std::span<const std::byte> frame) noexcept
		{
			TakenPush taken;
			if (inList_) {
				taken.list = list_.onPush(frame);
				taken.held = list_.held();
				taken.status = taken.list.status;
			} else {
				taken.event = ids_.onPush(frame);
				taken.status = taken.event.status;
			}
			return taken;
		}

	private:
		encoded::BasicSubscriber<most> ids_;
		encoded::BasicListSubscriber<most> list_;
		bool inList_ = false;
	};

	// Device-pushed values: subscribe.bin's capability, read once as the
	// connection becomes ready, and the one watch on it. Completions only
	// record; advancePush() submits and publishes, from the owner loop.
	struct Push {
		quint64 epoch = 0; // the connection it belongs to
		::resource::FileIndex index = 0;
		bool due = false, inFlight = false;
		std::optional<::telemetry::protocol::encoded::subscribe::Capability> capability;
		// Why there is no capability, in words.
		QString without =
		    QStringLiteral("the device does not push values (it lists no subscribe.bin)");
		// Of a device that offers lists; capability then says the same of it as far as that
		// form can.
		std::optional<::telemetry::protocol::encoded::lists::Capability> lists;
		std::unique_ptr<OneWatch> subscriber;
		WatchTaker callback;
		ConnectionSession::WatchState state = ConnectionSession::WatchState::Off;
		QString problem;
		// Which watch a write belongs to: a reply to a replaced or stopped
		// one changes nothing.
		quint64 watch = 0;
		std::uint32_t leaseMs = 0, lastWriteMs = 0;
		// stopping: a mode-0 write is due or on its way.
		bool writeInFlight = false, stopping = false, admissionChanged = false,
		     stateChanged = false;

		// A watch that replaces another waits for the other's stop to be
		// answered: every push of the old one comes before that answer on the
		// stream, so none reaches the new callback as its own.
		struct Next {
			Wanted wanted;
			WatchTaker callback;
		};

		std::optional<Next> next;
	} push;

	// SUB-2: pushes this session did not ask for - handed on, and counted on
	// this connection.
	ConnectionSession::UnsolicitedPushCallback unsolicited;
	quint64 unsolicitedCount = 0;
	// Answers that the line lost on this connection, and when the last was noticed.
	quint64 lostAnswers = 0;
	QDateTime lastLostAnswer;

	QElapsedTimer clock = [] {
		QElapsedTimer started;
		started.start();
		return started;
	}();

	std::uint32_t nowMs() const noexcept
	{
		return static_cast<std::uint32_t>(clock.elapsed());
	}

	// The timer is a backstop, not the engine: every request, cancel, handover
	// and reply already queues a pass. It runs every backstopMs while anything
	// is pending, since deadlines are checked only in a pass. An idle session
	// keeps only a heartbeat that looks for a request submitted past it without
	// wake() and does nothing else.
	static constexpr int backstopMs = 100;
	static constexpr int heartbeatMs = 1000;

	Impl(ConnectionSession& target, StorageFactory value)
	    : owner(&target), factory(std::move(value))
	{
		QObject::connect(&timer, &QTimer::timeout, &target, [&target] {
			const auto state = target.d;
			if (state->hasWork())
				state->progress();
			else
				state->rearm();
		});
	}

	// Whether a pass has anything to do: a request queued or on its way, a
	// reply or a handover to record, or an identity or rename step to take.
	bool hasWork() const noexcept
	{
		if (current && (current->inspector.pending() != 0 || !current->replies.empty() ||
		                current->remoteAccepted))
			return true;
		if (filesOnly && (filesOnly->client.pending() != 0 || !filesOnly->replies.empty() ||
		                  filesOnly->remoteAccepted))
			return true;
		return identityRead.due || identityRead.inFlight || mapRead.due || mapRead.inFlight ||
		       identityRename.running() || identityRename.step == IdentityRename::Step::Ended ||
		       push.due || push.inFlight || push.writeInFlight || renewalNear() ||
		       (push.subscriber && push.subscriber->pending());
	}

	// The watch's renewal falls before the next heartbeat would look.
	bool renewalNear() const noexcept
	{
		return push.subscriber && push.subscriber->running() && !push.writeInFlight &&
		       nowMs() - push.lastWriteMs + heartbeatMs >= push.leaseMs / 2;
	}

	// The backstop while there is work, the heartbeat while there is none, and
	// nothing while not connected. A running timer is left alone unless its
	// period changes, so a busy session does not re-register it on every pass.
	void rearm()
	{
		if (!owner || !connected || retiring) {
			timer.stop();
			return;
		}
		const int period = hasWork() ? backstopMs : heartbeatMs;
		if (!timer.isActive() || timer.interval() != period)
			timer.start(period);
	}

	void notify()
	{
		if (owner)
			Q_EMIT owner->stateChanged();
	}

	// The program's own mistake, in Qt's log once on a connection.
	void sayMistake(const QString& path, const QString& why)
	{
		// One that names a value of its own may be another at every turn.
		constexpr qsizetype most = 200;
		const auto mistake = path + QLatin1Char('\n') + why;
		if (mistakes.size() >= most || mistakes.contains(mistake))
			return;
		mistakes.insert(mistake);
		detail::warn(path, why);
		if (mistakes.size() == most)
			detail::warn(path, QStringLiteral("so many mistakes on one connection: no more of them "
			                                  "are written here"));
	}

	void publishProgress()
	{
		if (owner && !types.refusing)
			Q_EMIT owner->progressed();
	}

	void closeNative()
	{
		if (transport) {
			transport->close();
			if (!transport->locallyQuiescent())
				qFatal("ConnectionSession transport did not release local TX/RX storage");
		}
		if (current)
			current->closeAndDrain();
		if (filesOnly)
			filesOnly->closeAndDrain();
	}

	void retire()
	{
		if (retiring)
			return;
		retiring = true;
		if (!deferredError.isEmpty())
			error = std::move(deferredError);
		deferredError.clear();
		timer.stop();
		++generation;
		connected = opening = types.refusing = false;
		if (current && owner)
			Q_EMIT owner->aboutToRetire();
		closeNative();
		if (current) {
			publishProgress();
			if (current->inspector.recoveryRequired()) {
				if (retired)
					qFatal("A previous session still requires recovery");
				retired = current;
				retiredTarget = target;
				retiredAddress = peerAddress;
			}
			current.reset();
		}
		// A files-only connection never needs same-peer recovery: it holds no
		// session to recover, so a new connection is all a later one needs.
		// What a lost WRITE or SAVE did to a file is not known either way.
		filesOnly.reset();
		// The limitation describes the live connection; the paths stay until the
		// next connection, for naming a typo after this one has gone.
		limitation = ConnectionSession::Limitation::None;
		limitationText.clear();
		transport.reset();
		// The identity is the connected device's; a completion still drained
		// carries the old epoch and is ignored.
		const bool hadIdentity = identityState != ConnectionSession::IdentityState::Absent;
		forgetIdentity();
		const bool hadMap = mapState != ConnectionSession::ModbusMapState::Absent;
		forgetMap();
		// The device ends a subscription with its session: nothing to send.
		const bool hadWatch = push.state != ConnectionSession::WatchState::Off;
		forgetPush();
		retiring = false;
		if (owner)
			Q_EMIT owner->admissionChanged();
		notify();
		if (hadIdentity && owner)
			Q_EMIT owner->identityChanged();
		if (hadWatch && owner)
			Q_EMIT owner->watchChanged();
		if (hadMap && owner)
			Q_EMIT owner->modbusMapChanged();
		// A rename the disconnect cut short ends now, not on a later connection.
		if (identityRename.step == IdentityRename::Step::Ended)
			endRename();
	}

	// Says how the rename ended, once: renamable() is true again first.
	void endRename()
	{
		auto& rename = identityRename;
		rename.step = IdentityRename::Step::Idle;
		const auto result = rename.result;
		const auto problem = rename.problem;
		rename.bytes.clear();
		if (owner) {
			Q_EMIT owner->identityChanged();
			if (owner)
				Q_EMIT owner->renameFinished(result, problem);
		}
	}

	void endRename(ConnectionSession::RenameResult result, QString problem = {})
	{
		identityRename.step = IdentityRename::Step::Ended;
		identityRename.result = result;
		identityRename.problem = std::move(problem);
		identityRename.due = false;
		identityRename.inFlight = false;
	}

	void forgetIdentity()
	{
		// A rename of the identity forgotten ends with it: nothing was sent, or
		// what the device did is not known (queued and sent cannot be told
		// apart once the connection has gone).
		if (identityRename.running()) {
			if (identityRename.step == IdentityRename::Step::Write && !identityRename.queued)
				endRename(ConnectionSession::RenameResult::NotRenamed,
				          QStringLiteral("the connection ended before the request was sent"));
			else
				endRename(ConnectionSession::RenameResult::Unconfirmed,
				          QStringLiteral("the connection ended before the name could be checked"));
		}
		identityRead = {};
		identityState = ConnectionSession::IdentityState::Absent;
		identityId.clear();
		identityName.clear();
		identityModel.clear();
		identityFirmware.clear();
		identityRestBytes = 0;
		identityProblem.clear();
	}

	// Called as a connection becomes ready or files only, before it says so:
	// a listed identity file is then already Reading when a client looks.
	void beginIdentity()
	{
		forgetIdentity();
		identityRead.epoch = generation;
		identityRead.step = IdentityRead::Step::Done;
		const auto at = discoveredPaths.indexOf(QString::fromLatin1(
		    ::telemetry::protocol::identity::path.data(),
		    static_cast<qsizetype>(::telemetry::protocol::identity::path.size())));
		// discoveredPaths holds the device's list in its order, so a position
		// is the file's index.
		if (at < 0)
			return;
		identityRead.index = static_cast<::resource::FileIndex>(at);
		identityRead.step = IdentityRead::Step::Stat;
		identityRead.due = true;
		identityState = ConnectionSession::IdentityState::Reading;
		identityRead.changed = true;
	}

	void forgetMap()
	{
		mapRead = {};
		mapState = ConnectionSession::ModbusMapState::Absent;
		mapBytes.clear();
		mapProblem.clear();
	}

	// Called as a connection becomes ready, before it says so: a listed map is
	// then already Reading when a client looks. Files-only connections have no
	// descriptor to check it against.
	void beginMap()
	{
		forgetMap();
		mapRead.epoch = generation;
		mapRead.step = MapRead::Step::Done;
		const auto at = discoveredPaths.indexOf(QString::fromLatin1(
		    ::telemetry::protocol::modbus_map::path.data(),
		    static_cast<qsizetype>(::telemetry::protocol::modbus_map::path.size())));
		if (at < 0)
			return;
		mapRead.index = static_cast<::resource::FileIndex>(at);
		mapRead.step = MapRead::Step::Stat;
		mapRead.due = true;
		mapState = ConnectionSession::ModbusMapState::Reading;
		mapRead.changed = true;
	}

	void mapFailed(QString reason)
	{
		mapRead.step = MapRead::Step::Done;
		mapRead.due = false;
		mapRead.bytes.clear();
		mapState = ConnectionSession::ModbusMapState::Unreadable;
		mapProblem = std::move(reason);
		mapRead.changed = true;
	}

	void mapStatted(quint64 epoch, const files::StatResult& result) noexcept
	{
		if (epoch != generation || mapRead.epoch != epoch || mapRead.step != MapRead::Step::Stat)
			return;
		mapRead.inFlight = false;
		if (!result.succeeded())
			return mapFailed(QStringLiteral("the device did not answer for it"));
		if (!::resource::has(result.reply.flags, ::resource::FileFlag::Readable))
			return mapFailed(QStringLiteral("the device does not let it be read"));
		if (result.reply.size > ::telemetry::protocol::modbus_map::maxBytes)
			return mapFailed(
			    QStringLiteral("it is %1 bytes, more than a map has").arg(result.reply.size));
		mapRead.cursor = 0;
		mapRead.step = MapRead::Step::Read;
		mapRead.due = true;
	}

	void mapPiece(quint64 epoch, const files::ReadResult& result) noexcept
	{
		if (epoch != generation || mapRead.epoch != epoch || mapRead.step != MapRead::Step::Read)
			return;
		mapRead.inFlight = false;
		if (!result.succeeded())
			return mapFailed(QStringLiteral("the device did not let it be read"));
		const auto& piece = result.reply.data;
		if (static_cast<std::size_t>(mapRead.bytes.size()) + piece.size() >
		    ::telemetry::protocol::modbus_map::maxBytes)
			return mapFailed(QStringLiteral("it is longer than a map can be"));
		if (!piece.empty())
			mapRead.bytes.append(reinterpret_cast<const char*>(piece.data()),
			                     static_cast<qsizetype>(piece.size()));
		if (!result.reply.eof) {
			if (piece.empty() && (result.reply.next == mapRead.cursor || ++mapRead.idlePieces > 64))
				return mapFailed(QStringLiteral("the device stopped sending it"));
			mapRead.cursor = result.reply.next;
			mapRead.due = true;
			return;
		}
		mapRead.step = MapRead::Step::Done;
		// Read whole and empty: no map, not a broken one (doc/ModbusMap.md).
		if (mapRead.bytes.isEmpty()) {
			mapState = ConnectionSession::ModbusMapState::Absent;
			mapRead.changed = true;
			return;
		}
		mapChecked();
	}

	// The bytes read whole: the map's own checks, then the descriptor's - its
	// fingerprint, and a Field for every entry.
	void mapChecked()
	{
		namespace map = ::telemetry::protocol::modbus_map;
		const std::span<const std::byte> bytes{
		    reinterpret_cast<const std::byte*>(mapRead.bytes.constData()),
		    static_cast<std::size_t>(mapRead.bytes.size())};
		map::Header header;
		if (const auto problem = map::parse(bytes, header); problem != map::Problem::None) {
			const auto words = map::words(problem);
			return mapFailed(
			    QString::fromLatin1(words.data(), static_cast<qsizetype>(words.size())));
		}
		if (!current || !current->schema.valid())
			return mapFailed(
			    QStringLiteral("the connection has no descriptor to check it against"));
		const auto& schema = current->schema;
		if (header.fingerprint != schema.fingerprint())
			return mapFailed(
			    QStringLiteral(
			        "it was made for another descriptor (fingerprint %1, the descriptor's %2)")
			        .arg(header.fingerprint, 16, 16, QLatin1Char('0'))
			        .arg(schema.fingerprint(), 16, 16, QLatin1Char('0')));
		// Every entry names an endpoint of its own kind: a Field's value, or a
		// part of a Command or a Service (MB-1d), whose ids may be a Field's too.
		std::array<std::vector<std::uint32_t>, 3> ids;
		const descriptor::Category kinds[3] = {descriptor::Category::Field,
		                                       descriptor::Category::Command,
		                                       descriptor::Category::Service};
		for (std::size_t k = 0; k < 3; ++k) {
			for (const auto& endpoint : schema.endpoints(kinds[k]))
				ids[k].push_back(endpoint.id);
			std::sort(ids[k].begin(), ids[k].end());
		}
		for (std::uint32_t i = 0; i < header.entryCount; ++i) {
			const auto entry = map::entryAt(bytes, i);
			const auto k = static_cast<std::size_t>(entry.category) - 1;
			if (!std::binary_search(ids[k].begin(), ids[k].end(), entry.packedId)) {
				static const char* const names[3] = {"Field", "Command", "Service"};
				return mapFailed(QStringLiteral("it names %1 0x%2, which the descriptor lacks")
				                     .arg(QLatin1String(names[k]))
				                     .arg(entry.packedId, 8, 16, QLatin1Char('0')));
			}
		}
		mapBytes = std::move(mapRead.bytes);
		mapRead.bytes = {};
		mapState = ConnectionSession::ModbusMapState::Known;
		mapProblem.clear();
		mapRead.changed = true;
	}

	// Submits the map's next request when one is due, never beside the
	// identity's, and says when it changed; from the owner loop only.
	void advanceMap()
	{
		if (!owner || working || retiring || !connected)
			return;
		auto& read = mapRead;
		if (read.due && !read.inFlight && read.epoch == generation && !identityRead.due &&
		    !identityRead.inFlight) {
			struct Step {
				std::weak_ptr<Impl> state;
				quint64 epoch;

				void operator()(const files::StatResult& result) noexcept
				{
					if (const auto value = state.lock())
						value->mapStatted(epoch, result);
				}

				void operator()(const files::ReadResult& result) noexcept
				{
					if (const auto value = state.lock())
						value->mapPiece(epoch, result);
				}
			};

			const Step step{owner->d, read.epoch};
			const auto submitted = read.step == MapRead::Step::Stat
			                           ? files::stat(*owner, read.index, step)
			                           : files::read(*owner, read.index, read.cursor, step);
			if (submitted) {
				read.due = false;
				read.inFlight = true;
			} else if (!retryable(submitted.status)) {
				mapFailed(QStringLiteral("the connection could not ask for it"));
			}
		}
		if (read.changed && owner) {
			read.changed = false;
			Q_EMIT owner->modbusMapChanged();
		}
	}

	// Called as a connection becomes ready: a listed subscribe.bin is read on
	// the next pass. Files-only connections have no Encoded stream to push on.
	void beginPush()
	{
		forgetPush();
		push.epoch = generation;
		const auto at = discoveredPaths.indexOf(QString::fromLatin1(
		    ::telemetry::protocol::encoded::subscribe::path.data(),
		    static_cast<qsizetype>(::telemetry::protocol::encoded::subscribe::path.size())));
		if (at < 0)
			return;
		push.index = static_cast<::resource::FileIndex>(at);
		push.due = true;
		push.without = QStringLiteral("what the device pushes is not read yet");
	}

	void forgetPush()
	{
		const auto watch = push.watch;
		push = {};
		unsolicitedCount = 0;
		// Replies still drained for an old watch must not match a new one.
		push.watch = watch + 1;
	}

	void setWatch(ConnectionSession::WatchState state, QString problem = {})
	{
		if (push.state == state && push.problem == problem)
			return;
		push.state = state;
		push.problem = std::move(problem);
		push.stateChanged = true;
	}

	void capabilityRead(quint64 epoch, const files::ReadResult& result) noexcept
	{
		if (epoch != generation || push.epoch != epoch)
			return;
		push.inFlight = false;
		// No usable capability: the device is polled, as one without the file. admissionChanged()
		// says that no more is to be waited for, and pushProblem() why.
		push.admissionChanged = true;
		push.without = QStringLiteral("the device's subscribe.bin could not be read");
		if (!result.succeeded())
			return;
		if (::telemetry::protocol::encoded::lists::Capability offered;
		    ::telemetry::protocol::encoded::lists::readCapability(result.reply.data, offered)) {
			push.lists = offered;
			push.capability = {.maxItems = offered.maxItems,
			                   .minPeriodMs = offered.minPeriodMs,
			                   .minLeaseMs = offered.minLeaseMs,
			                   .maxLeaseMs = offered.maxLeaseMs,
			                   .pushBytes = offered.pushBytes,
			                   .modes = offered.modes};
			return;
		}
		if (!result.reply.eof)
			return;
		push.without =
		    QStringLiteral("the device pushes values in a form that this program does not "
		                   "know: build it with a newer SDK");
		const auto parsed =
		    ::telemetry::protocol::encoded::subscribe::parseCapability(result.reply.data);
		if (!parsed)
			return;
		push.capability = parsed.capability;
	}

	// What both watch() come to: the settings judged, and the watch made, or put behind the
	// stop of the one before.
	bool watch(Wanted wanted, const ConnectionSession::WatchOptions& options, WatchTaker callback,
	           QString* problem);

	// Starts the watch that waited for a stop: its write goes on this pass.
	void startNext() noexcept
	{
		auto next = std::move(*push.next);
		push.next.reset();
		if (!push.subscriber->start(next.wanted, lastSession, push.index, push.lists))
			return setWatch(ConnectionSession::WatchState::Refused,
			                QStringLiteral("the subscription could not be made"));
		push.callback = std::move(next.callback);
		push.leaseMs = next.wanted.settings.leaseMs;
	}

	void subscriptionWritten(quint64 epoch, quint64 watch, std::size_t bytes, bool stopping,
	                         const client::ResultView& result) noexcept
	{
		if (epoch != generation || push.epoch != epoch)
			return;
		push.writeInFlight = false;
		const auto reply = ::resource::protocol::client::parseWrite(result.payload, bytes);
		const bool written = result.succeeded() && reply;
		const bool good = written && reply.response.status == ::resource::Status::Ok;
		const bool ofThis =
		    !stopping && watch == push.watch && push.subscriber && push.subscriber->running();
		if (push.subscriber)
			push.subscriber->answered(good, ofThis);
		if (stopping) {
			// Answered or not, the old pushes are behind this point.
			push.stopping = false;
			if (push.next && push.subscriber)
				startNext();
			return;
		}
		if (!ofThis)
			return;
		if (push.subscriber->running()) {
			// Not so while a list goes out in pieces, or once more: the device had forgotten it.
			if (push.state == ConnectionSession::WatchState::Starting && push.subscriber->agreed())
				setWatch(ConnectionSession::WatchState::Running);
			return;
		}
		setWatch(ConnectionSession::WatchState::Refused,
		         written
		             ? fileRefused(reply.response.status,
		                           QStringLiteral("the device refused the subscription (code %1)"))
		             : QStringLiteral("the subscription could not be written"));
	}

	// A push from the transport, on the owner thread outside every pass. One
	// of the watch goes to its callback; one this session did not ask for -
	// with no watch, or another session's - is handed on (SUB-2).
	void pushed(const QByteArray& bytes, qint64 arrivalNs)
	{
		// Values nobody asked for, of a device that is not to be used.
		if (types.refusing)
			return;
		const std::span<const std::byte> frame{
		    reinterpret_cast<const std::byte*>(bytes.constData()),
		    static_cast<std::size_t>(bytes.size())};
		if (!push.subscriber || !push.callback) {
			// The stopped watch's last pushes, sent before the device took the
			// stop: this session's own, not another's.
			if (push.subscriber && push.stopping) {
				const auto parsed = ::telemetry::protocol::encoded::subscribe::parsePush(frame);
				if (parsed && parsed.push.session == push.subscriber->session())
					return;
			}
			unsolicitedPush(frame, arrivalNs);
			return;
		}
		const auto taken = push.subscriber->onPush(frame);
		if (taken.status == encoded::PushStatus::NotOurs) {
			unsolicitedPush(frame, arrivalNs);
			return;
		}
		if (taken.status != encoded::PushStatus::Ok) {
			// Several in a row that are not of the list: it is written once again.
			if (owner && push.subscriber->pending())
				owner->pumpSoon();
			return;
		}
		// A push proves the device took it, even before its write's reply is settled.
		if (push.state == ConnectionSession::WatchState::Starting) {
			setWatch(ConnectionSession::WatchState::Running);
			push.stateChanged = false;
			const auto* const watching = push.subscriber.get();
			const auto number = push.watch;
			const auto epoch = generation;
			if (owner)
				Q_EMIT owner->watchChanged();
			// A slot of the signal may stop, replace or end the watch, or
			// delete the session: what it ended gets no event.
			if (!owner || epoch != generation || number != push.watch ||
			    push.subscriber.get() != watching || !push.callback)
				return;
		}
		// A copy: the callback may replace the watch, and with it this one.
		const auto callback = push.callback;
		callback(taken, arrivalNs);
	}

	// A push this session did not ask for, well formed: counted, said, and given to the
	// host's callback with its items and their ids. One of a list names nothing, so only
	// who wrote the list can read it, and it is passed over.
	void unsolicitedPush(std::span<const std::byte> frame, qint64 arrivalNs)
	{
		namespace sw = ::telemetry::protocol::encoded::subscribe;
		if (push.lists)
			return;
		const auto parsed = sw::parsePush(frame);
		if (!parsed)
			return;
		const auto items = sw::parseAnyItems(parsed.push.body);
		if (!items)
			return;
		++unsolicitedCount;
		QPointer<ConnectionSession> alive(owner);
		if (owner)
			Q_EMIT owner->unsolicitedPushed();
		if (!alive || !unsolicited)
			return;
		// A copy: the callback may set another, or none.
		const auto callback = unsolicited;
		callback(
		    ConnectionSession::UnsolicitedPush{parsed.push.session, parsed.push.sequence, items},
		    arrivalNs);
	}

	// Submits subscribe.bin's read, and the watch's write when one is due (the
	// first, a renewal at half the lease, or the stop), and publishes what
	// changed; from the owner loop only, outside every completion.
	void advancePush()
	{
		if (!owner || working || retiring || !connected || !current || push.epoch != generation)
			return;
		if (push.due && !push.inFlight) {
			struct Read {
				std::weak_ptr<Impl> state;
				quint64 epoch;

				void operator()(const files::ReadResult& result) noexcept
				{
					if (const auto value = state.lock())
						value->capabilityRead(epoch, result);
				}
			};

			const auto submitted = files::read(*owner, push.index, 0, Read{owner->d, push.epoch});
			if (submitted) {
				push.due = false;
				push.inFlight = true;
			} else if (!retryable(submitted.status)) {
				push.due = false;
			}
		}
		if (push.subscriber && !push.writeInFlight) {
			const auto now = nowMs();
			const auto packet = push.subscriber->due(now);
			if (!packet.empty()) {
				struct Written {
					std::weak_ptr<Impl> state;
					quint64 epoch, watch;
					std::size_t bytes;
					bool stopping;

					void operator()(const client::ResultView& result) noexcept
					{
						if (const auto value = state.lock())
							value->subscriptionWritten(epoch, watch, bytes, stopping, result);
					}
				};

				const auto bytes =
				    packet.size() - ::resource::protocol::wire::writeRequestHeaderSize;
				const bool stopping = !push.subscriber->running();
				const ProtocolWrite allowed{*this};
				const auto submitted = owner->submitResource(
				    packet, static_cast<std::uint32_t>(::resource::protocol::wire::writeReplySize),
				    Written{owner->d, push.epoch, push.watch, bytes, stopping},
				    static_cast<std::uint32_t>(exchangeTimeout > 0 ? exchangeTimeout
				                                                   : defaultExchangeTimeoutMs));
				if (submitted) {
					push.subscriber->sent(now);
					push.lastWriteMs = now;
					push.writeInFlight = true;
				} else if (!retryable(submitted.status)) {
					if (stopping) {
						// The stop cannot go: the device lets the lease run out.
						push.subscriber->drop();
						push.stopping = false;
						if (push.next)
							startNext();
					} else {
						push.subscriber->drop();
						setWatch(ConnectionSession::WatchState::Refused,
						         QStringLiteral("the subscription could not be sent"));
					}
				}
			}
		}
		if (push.admissionChanged) {
			push.admissionChanged = false;
			Q_EMIT owner->admissionChanged();
		}
		if (push.stateChanged) {
			push.stateChanged = false;
			Q_EMIT owner->watchChanged();
		}
	}

	void identityFailed(QString reason)
	{
		identityRead.step = IdentityRead::Step::Done;
		identityRead.due = false;
		identityRead.bytes.clear();
		identityState = ConnectionSession::IdentityState::Unreadable;
		identityProblem = std::move(reason);
		identityRead.changed = true;
		if (identityRename.step == IdentityRename::Step::ReadBack)
			endRename(ConnectionSession::RenameResult::Unconfirmed,
			          QStringLiteral("the new name could not be read back"));
	}

	void identityStatted(quint64 epoch, const files::StatResult& result) noexcept
	{
		if (epoch != generation || identityRead.epoch != epoch ||
		    identityRead.step != IdentityRead::Step::Stat)
			return;
		identityRead.inFlight = false;
		if (!result.succeeded())
			return identityFailed(QStringLiteral("the device did not answer for it"));
		if (!::resource::has(result.reply.flags, ::resource::FileFlag::Readable))
			return identityFailed(QStringLiteral("the device does not let it be read"));
		if (result.reply.size > ::telemetry::protocol::identity::maxBytes)
			return identityFailed(
			    QStringLiteral("it is %1 bytes, more than an identity has").arg(result.reply.size));
		identityRead.size = result.reply.size;
		identityRead.flags = result.reply.flags;
		identityRead.cursor = 0;
		identityRead.step = IdentityRead::Step::Read;
		identityRead.due = true;
	}

	void identityPiece(quint64 epoch, const files::ReadResult& result) noexcept
	{
		if (epoch != generation || identityRead.epoch != epoch ||
		    identityRead.step != IdentityRead::Step::Read)
			return;
		identityRead.inFlight = false;
		if (!result.succeeded())
			return identityFailed(QStringLiteral("the device did not let it be read"));
		const auto& piece = result.reply.data;
		if (static_cast<std::size_t>(identityRead.bytes.size()) + piece.size() >
		    ::telemetry::protocol::identity::maxBytes)
			return identityFailed(QStringLiteral("it is longer than an identity can be"));
		if (!piece.empty())
			identityRead.bytes.append(reinterpret_cast<const char*>(piece.data()),
			                          static_cast<qsizetype>(piece.size()));
		if (!result.reply.eof) {
			if (piece.empty() &&
			    (result.reply.next == identityRead.cursor || ++identityRead.idlePieces > 64))
				return identityFailed(QStringLiteral("the device stopped sending it"));
			identityRead.cursor = result.reply.next;
			identityRead.due = true;
			return;
		}
		identityRead.step = IdentityRead::Step::Done;
		// Read whole and empty: a device whose IdentityFile was never set() has
		// none yet. That is no identity, not a broken one - except as the answer
		// to a rename. Decided from the bytes, not from Stat's size.
		if (identityRead.bytes.isEmpty()) {
			if (identityRename.step == IdentityRename::Step::ReadBack)
				return identityFailed(QStringLiteral("it is empty"));
			identityState = ConnectionSession::IdentityState::Absent;
			identityProblem.clear();
			identityRead.changed = true;
			return;
		}
		telemetry::protocol::identity::Identity parsed;
		const auto problem = ::telemetry::protocol::identity::parse(
		    {reinterpret_cast<const std::byte*>(identityRead.bytes.constData()),
		     static_cast<std::size_t>(identityRead.bytes.size())},
		    parsed);
		if (problem != ::telemetry::protocol::identity::Problem::None) {
			const auto words = ::telemetry::protocol::identity::describe(problem);
			return identityFailed(
			    QString::fromLatin1(words.data(), static_cast<qsizetype>(words.size())));
		}
		const auto text = [](std::string_view value) {
			return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
		};
		identityId = text(parsed.id);
		identityName = text(parsed.name);
		identityModel = text(parsed.model);
		identityFirmware = text(parsed.firmware);
		identityRestBytes = parsed.id.size() + parsed.model.size() + parsed.firmware.size();
		identityState = ConnectionSession::IdentityState::Known;
		identityRead.bytes.clear();
		identityRead.changed = true;
		// Read back after a rename: the name the device now serves decides. It
		// may have trimmed or shortened the one sent; another name than before
		// is a rename.
		if (identityRename.step == IdentityRename::Step::ReadBack)
			readBackEnded();
	}

	void readBackEnded()
	{
		using Result = ConnectionSession::RenameResult;
		auto& rename = identityRename;
		const bool keeps = ::resource::has(identityRead.flags, ::resource::FileFlag::Savable);
		if (identityName == rename.oldName)
			endRename(Result::NotRenamed,
			          !rename.unclear.isEmpty()
			              ? rename.unclear
			              : QStringLiteral("the device kept the name \"%1\"").arg(identityName));
		else if (!keeps)
			endRename(Result::RenamedUntilRestart);
		else if (rename.saved)
			endRename(Result::Renamed);
		else if (!rename.clean)
			endRename(Result::RenamedNotKept,
			          QStringLiteral("the device was not asked to keep it"));
		else
			endRename(Result::RenamedNotKept, rename.unsaved);
	}

	static bool knownNumber(::resource::Status status) noexcept
	{
		return status <= ::resource::Status::Busy;
	}

	// Why the device did not take the name.
	static QString nameRefused(::resource::Status status)
	{
		switch (status) {
			case ::resource::Status::NotWritable:
				return QStringLiteral("the device does not let its name be changed");
			case ::resource::Status::InvalidData:
				return QStringLiteral("the device refused the name");
			default:
				return fileRefused(status, QStringLiteral("the device refused it (code %1)"));
		}
	}

	// A file's refusal: the reasons that help, or the number in the words given.
	static QString fileRefused(::resource::Status status, const QString& otherwise)
	{
		if (!knownNumber(status))
			return detail::unknownNumber(static_cast<std::uint8_t>(status));
		return status == ::resource::Status::NoRoom
		           ? QStringLiteral("the device has no room for it")
		       : status == ::resource::Status::Busy
		           ? QStringLiteral("the device cannot take it now: try again in a moment")
		           : otherwise.arg(static_cast<int>(status));
	}

	// The WRITE of the renamed file answered.
	void renameWritten(quint64 epoch, const files::WriteResult& result) noexcept
	{
		if (epoch != generation || identityRename.epoch != epoch ||
		    identityRename.step != IdentityRename::Step::Write)
			return;
		auto& rename = identityRename;
		rename.inFlight = false;
		using Result = ConnectionSession::RenameResult;
		if (result.succeeded() && result.reply.complete &&
		    result.reply.consumed == static_cast<std::uint32_t>(rename.bytes.size())) {
			rename.clean = true;
			if (::resource::has(identityRead.flags, ::resource::FileFlag::Savable)) {
				rename.step = IdentityRename::Step::Save;
				rename.saveCursor = 0;
				rename.saveSteps = 0;
				rename.due = true;
				return;
			}
			readBack();
			return;
		}
		// A clean refusal changed nothing: no read-back. Of a number without a name
		// here nobody knows what it changed.
		const bool answered = result.operation.status == client::Status::Ok && result.parsed;
		if (answered && result.reply.status != ::resource::Status::Ok &&
		    knownNumber(result.reply.status)) {
			endRename(Result::NotRenamed, nameRefused(result.reply.status));
			return;
		}
		// Unclear: the name it serves now says what happened.
		rename.unclear = result.operation.status != client::Status::Ok
		                     ? QStringLiteral("the device did not reply")
		                 : !result.parsed ? QStringLiteral("the device's reply could not be read")
		                 : !knownNumber(result.reply.status)
		                     ? nameRefused(result.reply.status)
		                     : QStringLiteral("the device stopped partway through");
		readBack();
	}

	// Read it again: the device decides what it serves.
	void readBack() noexcept
	{
		identityRename.step = IdentityRename::Step::ReadBack;
		identityRead.step = IdentityRead::Step::Stat;
		identityRead.cursor = 0;
		identityRead.size = 0;
		identityRead.idlePieces = 0;
		identityRead.bytes.clear();
		identityRead.due = true;
	}

	// A SAVE step of the renamed file answered: complete, or the next step. A
	// save that fails leaves the name taken but not kept; it is read back
	// either way.
	void renameSaved(quint64 epoch, const files::SaveResult& result) noexcept
	{
		auto& rename = identityRename;
		if (epoch != generation || rename.epoch != epoch ||
		    rename.step != IdentityRename::Step::Save)
			return;
		rename.inFlight = false;
		if (result.succeeded() && result.reply.complete) {
			rename.saved = true;
			readBack();
			return;
		}
		if (result.succeeded() && result.reply.next != rename.saveCursor &&
		    ++rename.saveSteps <= 4096) {
			rename.saveCursor = result.reply.next;
			rename.due = true;
			return;
		}
		rename.unsaved =
		    result.operation.status != client::Status::Ok
		        ? QStringLiteral("the device did not confirm it keeps the name after a restart")
		    : !result.parsed ? QStringLiteral("its reply about keeping the name could not be read")
		    : result.reply.status == ::resource::Status::Ok
		        ? QStringLiteral("the device did not finish saving the name")
		    : result.reply.status == ::resource::Status::NoRoom
		        ? QStringLiteral(
		              "the device has no room to save it, so keeps it only until it restarts")
		    : result.reply.status == ::resource::Status::Busy
		        ? QStringLiteral("the device could not save it just now, so keeps it only until it "
		                         "restarts: rename it again in a moment")
		    : !knownNumber(result.reply.status)
		        ? nameRefused(result.reply.status) +
		              QStringLiteral(", so whether it keeps the name after a restart is not known")
		        : QStringLiteral(
		              "the device could not save it (code %1), so keeps it only until it "
		              "restarts")
		              .arg(static_cast<int>(result.reply.status));
		readBack();
	}

	// A submission refused for now: the queue or its shared payload pool is
	// full; asked again on the next pass.
	static bool retryable(client::Status status) noexcept
	{
		return status == client::Status::Busy || status == client::Status::QueueFull ||
		       status == client::Status::PayloadFull;
	}

	// Submits the identity's next request when one is due, and says when it
	// changed; from the owner loop only, outside every completion.
	void advanceIdentity()
	{
		if (!owner || working || retiring || !connected)
			return;
		auto& read = identityRead;
		if (read.due && !read.inFlight && read.epoch == generation) {
			struct Step {
				std::weak_ptr<Impl> state;
				quint64 epoch;

				void operator()(const files::StatResult& result) noexcept
				{
					if (const auto value = state.lock())
						value->identityStatted(epoch, result);
				}

				void operator()(const files::ReadResult& result) noexcept
				{
					if (const auto value = state.lock())
						value->identityPiece(epoch, result);
				}
			};

			const Step step{owner->d, read.epoch};
			// Of a device being refused past the session, which lets nobody through.
			const auto ask = [&](auto& files, std::uint32_t timeoutMs) {
				return read.step == IdentityRead::Step::Stat
				           ? files::stat(files, read.index, step, timeoutMs)
				           : files::read(files, read.index, read.cursor, step, timeoutMs);
			};
			const auto submitted =
			    types.refusing
			        ? ask(filesOnly->client,
			              static_cast<std::uint32_t>(
			                  exchangeTimeout > 0 ? exchangeTimeout : defaultExchangeTimeoutMs))
			        : ask(*owner, 30000);
			if (submitted && types.refusing)
				owner->pumpSoon();
			if (submitted) {
				read.due = false;
				read.inFlight = true;
			} else if (!retryable(submitted.status)) {
				identityFailed(QStringLiteral("the connection could not ask for it"));
			}
		}
		// The rename's WRITE or SAVE, never while the identity is being read.
		auto& rename = identityRename;
		if (rename.step == IdentityRename::Step::Save && rename.due && !rename.inFlight &&
		    !read.inFlight && rename.epoch == generation) {
			struct Saved {
				std::weak_ptr<Impl> state;
				quint64 epoch;

				void operator()(const files::SaveResult& result) noexcept
				{
					if (const auto value = state.lock())
						value->renameSaved(epoch, result);
				}
			};

			const ProtocolWrite allowed{*this};
			const auto submitted =
			    files::save(*owner, read.index, rename.saveCursor, Saved{owner->d, rename.epoch});
			if (submitted) {
				rename.due = false;
				rename.inFlight = true;
			} else if (!retryable(submitted.status)) {
				rename.unsaved = QStringLiteral("the save request could not be sent");
				readBack();
			}
		}
		if (rename.step == IdentityRename::Step::Write && rename.due && !rename.inFlight &&
		    !read.inFlight && rename.epoch == generation) {
			struct Written {
				std::weak_ptr<Impl> state;
				quint64 epoch;

				void operator()(const files::WriteResult& result) noexcept
				{
					if (const auto value = state.lock())
						value->renameWritten(epoch, result);
				}
			};

			const ProtocolWrite allowed{*this};
			const auto submitted = files::write(
			    *owner, ::resource::Output{rename.scratch.data(), rename.scratch.size()},
			    read.index, 0,
			    client::Input{reinterpret_cast<const std::byte*>(rename.bytes.constData()),
			                  static_cast<std::size_t>(rename.bytes.size())},
			    true, Written{owner->d, rename.epoch});
			if (submitted) {
				rename.due = false;
				rename.inFlight = true;
				rename.queued = true;
			} else if (!retryable(submitted.status)) {
				endRename(ConnectionSession::RenameResult::NotRenamed,
				          QStringLiteral("the request could not be sent"));
			}
		}
		if (read.changed && owner && !types.refusing) {
			read.changed = false;
			Q_EMIT owner->identityChanged();
		}
		if (rename.step == IdentityRename::Step::Ended && owner)
			endRename();
	}

	void fail(QString reason)
	{
		// Lost while it was being refused: it is refused all the same.
		error = types.refusing ? refusal() : std::move(reason);
		retire();
	}

	// The description the next connection must have, empty for none, or why none
	// may be opened.
	QString required(QByteArray& descriptor) const
	{
		const auto sets = deviceTypes();
		if (!types.said && sets.isEmpty() && detail::deviceTypesExpected())
			return QStringLiteral(
			    "This program was built with the types of its device, and they did not come into "
			    "it, so the device cannot be compared with them. Link the library that has them "
			    "by its CMake target, or call telemetry_device_types() for the program itself; "
			    "types \"\" is for a device used by its names");
		if (types.said ? types.name.isEmpty() : sets.isEmpty())
			return {};
		QStringList names;
		qsizetype found = 0;
		for (const auto& set : sets) {
			names.append(set.name);
			if (types.said ? set.name == types.name : sets.size() == 1) {
				descriptor = set.descriptor;
				++found;
			}
		}
		if (found == 1)
			return {};
		const auto all = names.join(QStringLiteral(", "));
		if (found > 1)
			return QStringLiteral("This program has two sets of types called \"%1\": give one of "
			                      "them another name")
			    .arg(types.name);
		if (!types.said)
			return QStringLiteral("This program has the types of several devices: %1. Say which of "
			                      "them this connection is for (types), or \"\" for a device used "
			                      "by its names")
			    .arg(all);
		return names.isEmpty()
		           ? QStringLiteral("This program has no types called \"%1\": it was built "
		                            "without any")
		                 .arg(types.name)
		           : QStringLiteral("This program has no types called \"%1\", it has: %2")
		                 .arg(types.name, all);
	}

	// Not the device the types were made for. bytes is its description; unread, when
	// given, says why it has none to compare. The connection never becomes ready: one
	// more file is read, the identity, and it ends (refusal()).
	void refuse(QByteArray bytes, QString unread = {})
	{
		types.device = {};
		types.unread = std::move(unread);
		if (types.unread.isEmpty()) {
			const auto changes = descriptionChanges(types.required, bytes);
			types.unread = changes.problem;
			types.device.otherDevice = changes.otherDevice;
			if (changes.problem.isEmpty())
				types.device.descriptor = std::move(bytes);
		}
		// The number offered may be the device's session by now: never offer it again.
		if (lastSession != std::numeric_limits<quint32>::max())
			++lastSession;
		auto storage = std::make_shared<FilesOnlyStorage>();
		const bool readable = storage->admit() && transport && transport->restrictToFiles() &&
		                      transport->supportsResourceReplies();
		types.refusing = true;
		if (readable) {
			filesOnly = std::move(storage);
			connected = true;
			opening = false;
			beginIdentity();
		}
		if (!readable || identityState != ConnectionSession::IdentityState::Reading) {
			fail({});
			return;
		}
		rearm();
		if (owner)
			owner->pumpSoon();
	}

	// The device refused is known as far as it told: keeps it, and says it in words.
	QString refusal()
	{
		auto& device = types.device;
		device.name = identityName;
		device.model = identityModel;
		device.firmware = identityFirmware;
		types.refused = device;
		// What was read for the refusal was never the session's to show.
		identityRead = {};
		identityState = ConnectionSession::IdentityState::Absent;
		if (!types.unread.isEmpty())
			return QStringLiteral(
			           "This program was built with the types of its device, and this one "
			           "has no description to compare them with: ") +
			       types.unread;
		auto who = device.name;
		if (who.isEmpty())
			who = device.model.isEmpty()
			          ? QStringLiteral("a device without a name")
			          : QStringLiteral("a device without a name (%1)").arg(device.model);
		if (!device.firmware.isEmpty())
			who += QStringLiteral(", firmware ") + device.firmware;
		return (device.otherDevice
		            ? QStringLiteral("This is another device: ")
		            : QStringLiteral("This program was built for another firmware. Connected: ")) +
		       who;
	}

	static QString describe(ConnectionSession::Limitation limitation, quint64 size)
	{
		using L = ConnectionSession::Limitation;
		switch (limitation) {
			case L::NoDescriptor:
				return QStringLiteral(
				    "Not a Telemetry device: its file list has no /telemetry/descriptor.bin");
			case L::DescriptorUnreadable:
				return QStringLiteral(
				    "Telemetry is not available: the device refused to read /telemetry/descriptor.bin");
			case L::DescriptorSize:
				return QStringLiteral(
				           "Telemetry is not available: /telemetry/descriptor.bin is %1 bytes")
				    .arg(size);
			case L::DescriptorRejected:
				return QStringLiteral("Telemetry is not available: the descriptor was rejected");
			case L::Capability:
				return QStringLiteral(
				    "Telemetry is not available: a ReadMany, Batch or session file does not match");
			case L::None:
				break;
		}
		return {};
	}

	// Telemetry is impossible but the files were listed correctly: stay
	// connected for them. detail, when given, replaces the generic wording.
	void enterFilesOnly(ConnectionSession::Limitation reason, QString detail = {})
	{
		auto storage = std::make_shared<FilesOnlyStorage>();
		if (!storage->admit()) {
			fail(QStringLiteral("The files-only client could not be admitted"));
			return;
		}
		// Both ways in leave the transport carrying Resource requests only.
		if (transport)
			transport->restrictToFiles();
		limitation = reason;
		refusedDescriptorSize = transport ? transport->refusedDescriptorSize() : 0;
		limitationText =
		    detail.isEmpty() ? describe(reason, refusedDescriptorSize) : std::move(detail);
		// The offered session number may already be written to the device's
		// session file; never offer it again.
		if (lastSession != std::numeric_limits<quint32>::max())
			++lastSession;
		filesOnly = std::move(storage);
		connected = true;
		opening = false;
		// lastError() keeps meaning why a connection failed or ended.
		error.clear();
		beginIdentity();
		// The identity's first request is submitted by a pass: queue one now.
		rearm();
		if (owner)
			owner->pumpSoon();
		if (owner)
			Q_EMIT owner->admissionChanged();
		notify();
	}

	void filesOnlyDiscovered(quint64 epoch)
	{
		if (epoch != generation || !opening || !transport || !transport->filesOnly())
			return;
		if (working) {
			// The transport has stopped its discovery deadline; nothing else
			// would end this attempt, so come back once the owner is free.
			if (!owner)
				return;
			QTimer::singleShot(0, owner, [target = owner.data(), epoch] {
				target->d->filesOnlyDiscovered(epoch);
			});
			return;
		}
		using R = DescriptorBootstrap::Refusal;
		using L = ConnectionSession::Limitation;
		discoveredPaths = transport->discoveredPaths();
		auto reason = L::None;
		QString detail;
		switch (transport->discoveryRefusal()) {
			case R::NoDescriptor:
				reason = L::NoDescriptor;
				break;
			case R::DescriptorUnreadable:
				reason = L::DescriptorUnreadable;
				break;
			case R::DescriptorSize:
				reason = L::DescriptorSize;
				break;
			case R::DescriptorLength:
				reason = L::DescriptorRejected;
				detail = QStringLiteral("Telemetry is not available: /telemetry/descriptor.bin "
				                        "did not have the length the device listed");
				break;
			case R::Capability:
				reason = L::Capability;
				break;
			case R::None:
			case R::Protocol:
				fail(QStringLiteral("Invalid Descriptor discovery reply"));
				return;
		}
		// Nothing was compared, so with types nothing of the device is open, its files neither.
		if (types.required.isEmpty())
			enterFilesOnly(reason, std::move(detail));
		else
			refuse({}, detail.isEmpty() ? describe(reason, transport->refusedDescriptorSize())
			                            : std::move(detail));
	}

	// Of the address: which device is there nobody has looked.
	static QString elsewhere()
	{
		return QStringLiteral(
		    "The last connection ended with a request on its way, and this is not where it "
		    "was: connect there again, or call giveUpRecovery() first");
	}

	// The session to recover is over once its peer has gone through a new
	// opening. This named server profile serializes each client and completes
	// old native work before allowing the next full Resource transcript; TCP
	// closure alone never supplies this remote supersession proof. Says why
	// that cannot be taken as shown.
	QString supersedeRetired()
	{
		if (!retired)
			return {};
		if (target != retiredTarget || transport->peerAddress() != retiredAddress)
			return elsewhere();
		if (!retired->inspector.confirmQuiescence({retired->inspector.session(), true, true, true}))
			return QStringLiteral("Previous session recovery could not be confirmed");
		retired.reset();
		retiredTarget.clear();
		retiredAddress.clear();
		return {};
	}

	void descriptor(quint64 epoch, QByteArray bytes)
	{
		if (epoch != generation || !opening || !transport || !transport->ready() || working)
			return;
		working = true;
		discoveredPaths = transport->discoveredPaths();
		if (!types.required.isEmpty() && bytes != types.required) {
			// The device itself went through the opening: what was lost with the
			// session before is over, and another device may be connected next.
			(void)supersedeRetired();
			working = false;
			if (!owner || closeRequested)
				retire();
			else
				refuse(std::move(bytes));
			return;
		}
		std::shared_ptr<ConnectionStorage> candidate;
		QString failure;
		// A failure of the device's own files leaves its files readable.
		auto limited = ConnectionSession::Limitation::None;
		try {
			candidate = factory(std::move(bytes));
		} catch (const std::exception& exception) {
			failure = QStringLiteral("Connection storage preparation failed: %1")
			              .arg(QString::fromUtf8(exception.what()));
		} catch (...) {
			failure = QStringLiteral("Connection storage preparation failed");
		}
		// A user factory can reenter or destroy its QObject owner. Never touch
		// the transport/candidate admission after that ownership boundary.
		if (!owner || closeRequested || !transport || epoch != generation) {
			working = false;
			retire();
			return;
		}
		if (failure.isEmpty() && !candidate)
			failure = QStringLiteral("The connection storage factory returned no storage");
		else if (failure.isEmpty()) {
			failure = candidate->initialize(lastSession + 1, false);
			if (!failure.isEmpty())
				limited = ConnectionSession::Limitation::DescriptorRejected;
		}
		if (failure.isEmpty()) {
			const auto bytes = transport->readManyCapability();
			if (!bytes.isEmpty()) {
				const auto parsed = read_many::wire::parseCapability(
				    {reinterpret_cast<const std::byte*>(bytes.constData()),
				     static_cast<std::size_t>(bytes.size())});
				if (!parsed || parsed.value.session != lastSession + 1 ||
				    parsed.value.fingerprint != candidate->schema.fingerprint()) {
					// The device chose its own session (the epoch profile, serial
					// only): this session does not open that profile.
					failure =
					    transport->epochSession()
					        ? QStringLiteral("The session does not open a serial device of the "
					                         "epoch profile (one that chooses its own session "
					                         "and lists no session.bin)")
					        : QStringLiteral("ReadMany capability does not match the "
					                         "requested session and Descriptor");
					limited = ConnectionSession::Limitation::Capability;
				} else
					candidate->readMany = parsed.value;
			}
		}
		if (failure.isEmpty()) {
			const auto bytes = transport->batchCapability();
			if (!bytes.isEmpty()) {
				const auto parsed = batch::wire::parseCapability(
				    {reinterpret_cast<const std::byte*>(bytes.constData()),
				     static_cast<std::size_t>(bytes.size())});
				if (!parsed || parsed.value.session != lastSession + 1 ||
				    parsed.value.fingerprint != candidate->schema.fingerprint()) {
					failure = QStringLiteral(
					    "Batch capability does not match the requested session and Descriptor");
					limited = ConnectionSession::Limitation::Capability;
				} else
					candidate->batch = parsed.value;
			}
		}
		if (failure.isEmpty())
			failure = supersedeRetired();
		if (failure.isEmpty())
			failure = candidate->admitSession(lastSession + 1);
		if (!failure.isEmpty() && limited != ConnectionSession::Limitation::None && owner &&
		    !closeRequested && transport->supportsResourceReplies()) {
			candidate.reset();
			working = false;
			enterFilesOnly(limited, QStringLiteral("Telemetry is not available: ") + failure);
			return;
		}
		if (!failure.isEmpty() || !owner || closeRequested) {
			working = false;
			fail(failure.isEmpty() ? QStringLiteral("Connection closed during admission")
			                       : std::move(failure));
			return;
		}
		++lastSession;
		peerAddress = transport->peerAddress();
		current = std::move(candidate);
		connected = true;
		opening = false;
		error.clear();
		beginIdentity();
		beginPush();
		beginMap();
		// The identity's first request is submitted by a pass: queue one now.
		rearm();
		if (owner)
			owner->pumpSoon();
		// The connection is ready, and a slot of the signals below may ask
		// for requests - the pattern the documentation shows. None is running,
		// so they are taken and sent by the pass queued above.
		working = false;
		if (owner)
			Q_EMIT owner->admissionChanged();
		notify();
		if (closeRequested || !owner)
			retire();
	}

	// One pass, then the timer set for what is left.
	void progress()
	{
		pass();
		rearm();
	}

	// What one pass did, judged from before and after it.
	struct Moved {
		// A reply was settled, or a request completed (pending() changed).
		bool settled = false, completed = false;
		// A packet was handed to the transport.
		bool sent = false;

		bool any() const noexcept
		{
			return settled || completed || sent;
		}
	};

	// Advances native work once. progressed() is published only when the pass
	// moved something, and on the way out; a session waiting for a reply
	// publishes nothing. After a reply was settled or a request completed it
	// queues one more pass: a request queued behind it is sent on the next
	// turn, and DeviceClient::process() completes one request per call, so a
	// run of cancelled or timed-out requests completes on consecutive turns. A
	// pass that moves nothing queues none, so the session never spins.
	void pass()
	{
		if (!working && !retiring && connected && filesOnly && transport) {
			working = nativeActive = true;
			const auto files = filesOnly;
			const auto sentBefore = files->remoteRequestId;
			const auto pendingBefore = files->client.pending();
			files->progressTransport(transport.get());
			Moved moved;
			moved.settled = !files->replies.empty();
			files->settleReplies();
			nativeActive = false;
			moved.completed = files->client.pending() != pendingBefore;
			moved.sent = files->remoteRequestId != sentBefore;
			// A request lost after it was sent leaves its queue in recovery. A
			// files-only connection holds no session to recover: it ends, and a
			// new one is all a later request needs.
			const bool lost = files->client.recoveryRequired();
			if (moved.any() || lost || closeRequested)
				publishProgress();
			working = false;
			if (closeRequested || !owner) {
				retire();
			} else if (lost) {
				const auto why = transport->unanswered();
				fail(why.isEmpty()
				         ? QStringLiteral(
				               "A request to the device was lost on the connection; connect again")
				         : why);
			} else {
				advanceIdentity();
				if (types.refusing && identityState != ConnectionSession::IdentityState::Reading) {
					fail({});
					return;
				}
				if ((moved.settled || moved.completed) && owner)
					owner->pumpSoon();
			}
			return;
		}
		if (working || retiring || !connected || !current || !transport)
			return;
		working = true;
		const auto state = current;
		const auto sentBefore = state->remoteRequestId;
		const auto pendingBefore = state->inspector.pending();
		nativeActive = true;
		(void)state->progressTransport(transport.get());
		Moved moved;
		moved.settled = !state->replies.empty();
		state->settleReplies();
		nativeActive = false;
		moved.completed = state->inspector.pending() != pendingBefore;
		moved.sent = state->remoteRequestId != sentBefore;
		const bool lost = !state->inspector.isCurrent() || state->inspector.recoveryRequired();
		if (moved.any() || lost || closeRequested)
			publishProgress();
		working = false;
		if (closeRequested || !owner) {
			retire();
		} else if (lost) {
			const auto why = transport->unanswered();
			fail(why.isEmpty()
			         ? QStringLiteral("Session is no longer current; reconnect explicitly")
			         : why);
		} else {
			advanceIdentity();
			advancePush();
			advanceMap();
			if ((moved.settled || moved.completed) && owner)
				owner->pumpSoon();
		}
	}
};

ConnectionSession::ConnectionSession(QObject* parent)
    : ConnectionSession(
          [](QByteArray bytes) {
	          return std::make_shared<ConnectionStorage>(std::move(bytes));
          },
          parent)
{}

ConnectionSession::SubmissionScope::SubmissionScope(ConnectionSession& owner) noexcept
    : state(owner.d)
{
	state->working = state->nativeActive = true;
}

ConnectionSession::SubmissionScope::~SubmissionScope()
{
	state->nativeActive = false;
	if (mutation && state->owner)
		Q_EMIT state->owner->dataInvalidated();
	state->working = false;
	if (state->closeRequested || !state->owner)
		state->retire();
	else if (accepted)
		// Only an accepted request changes what a slot looks at; a refused one
		// must not say so, or a slot that submits would be called again by it.
		state->notify();
}

ConnectionSession::ConnectionSession(StorageFactory factory, QObject* parent)
    : QObject(parent), d(std::make_shared<Impl>(*this, std::move(factory)))
{
	if (!d->factory)
		qFatal("ConnectionSession requires a storage factory");
}

ConnectionSession::~ConnectionSession()
{
	const auto state = d;
	state->owner.clear();
	state->terminal = state->closeRequested = true;
	state->timer.stop();
	if (!state->nativeActive) {
		// A model reset triggered by aboutToRetire may delete its Session.
		// Drain before QObject destroys the presentation registry children;
		// the original retirement stack retains Impl and finishes bookkeeping.
		if (state->retiring)
			state->closeNative();
		else
			state->retire();
	}
}

bool ConnectionSession::connectTcpReference(const QString& inputHost, quint16 inputPort)
{
	Q_ASSERT(thread() == QThread::currentThread());
	const auto state = d;
	if (state->terminal || state->working || state->retiring)
		return false;
	auto normalized = inputHost.trimmed().toLower();
	QHostAddress numeric;
	if (numeric.setAddress(normalized))
		normalized = numeric.toString().toLower();
	if (normalized.isEmpty() || !inputPort) {
		state->types.refused.reset();
		state->error = QStringLiteral("A host, nonzero port and unused session ID are required");
		state->notify();
		return false;
	}
	auto transport = std::make_unique<TcpTransport>();
	transport->setTarget(normalized, inputPort);
	return connectTransport(std::move(transport));
}

bool ConnectionSession::connectTransport(std::unique_ptr<SessionTransport> given)
{
	Q_ASSERT(thread() == QThread::currentThread());
	const auto state = d;
	if (state->terminal || state->working || state->retiring)
		return false;
	state->types.refused.reset();
	const auto target = given ? given->target() : QString{};
	QByteArray required;
	auto refusal =
	    target.isEmpty() || state->lastSession == std::numeric_limits<quint32>::max()
	        ? QStringLiteral("A transport with a target and an unused session ID are required")
	        : state->required(required);
	if (!refusal.isEmpty()) {
		state->error = std::move(refusal);
		state->notify();
		return false;
	}
	state->closeRequested = false;
	state->working = true;
	state->retire();
	if (!state->owner || state->terminal || state->closeRequested) {
		state->working = false;
		return false;
	}
	if (state->retired && target != state->retiredTarget) {
		state->working = false;
		state->error = Impl::elsewhere();
		state->notify();
		return false;
	}
	state->target = target;
	state->types.required = std::move(required);
	state->error.clear();
	state->limitation = Limitation::None;
	state->discoveredPaths.clear();
	state->mistakes.clear();
	state->refusedDescriptorSize = 0;
	state->descriptorReceived = state->descriptorTotal = 0;
	state->lostAnswers = 0;
	state->lastLostAnswer = {};
	state->opening = true;
	state->transport = std::move(given);
	state->transport->setWriteChunkBytes(state->writeChunk);
	state->transport->setTimeout(state->exchangeTimeout);
	const auto epoch = state->generation;
	const std::weak_ptr<Impl> weak = state;
	QObject::connect(
	    state->transport.get(), &DeviceTransport::descriptorReceived, this,
	    [weak, epoch](QByteArray bytes) {
		    if (const auto value = weak.lock())
			    value->descriptor(epoch, std::move(bytes));
	    },
	    Qt::QueuedConnection);
	QObject::connect(
	    state->transport.get(), &DeviceTransport::packetAccepted, this,
	    [this, weak, epoch](quint32 session, quint32 id) {
		    if (const auto value = weak.lock(); value && value->generation == epoch) {
			    if (value->current)
				    (void)value->current->acceptPacket(session, id);
			    else if (value->filesOnly)
				    (void)value->filesOnly->acceptPacket(session, id);
			    // Record the handover on the next turn, not on a timer.
			    pumpSoon();
		    }
	    },
	    Qt::QueuedConnection);
	QObject::connect(
	    state->transport.get(), &DeviceTransport::packetReceived, this,
	    [this, weak, epoch](const QByteArray& bytes, quint32 session, quint32 id,
	                        qint64 arrivalNs) {
		    if (const auto value = weak.lock(); value && value->generation == epoch) {
			    if (value->current)
				    (void)value->current->receivePacket(bytes, session, id, arrivalNs);
			    else if (value->filesOnly)
				    (void)value->filesOnly->receivePacket(bytes, session, id, arrivalNs);
			    // Settle it, and send what waits behind it, without a tick's wait.
			    pumpSoon();
		    }
	    },
	    Qt::QueuedConnection);
	QObject::connect(
	    state->transport.get(), &DeviceTransport::answerLost, this,
	    [this, weak, epoch] {
		    if (const auto value = weak.lock(); value && value->generation == epoch) {
			    ++value->lostAnswers;
			    value->lastLostAnswer = QDateTime::currentDateTime();
			    Q_EMIT answerLost();
		    }
	    },
	    Qt::QueuedConnection);
	QObject::connect(
	    state->transport.get(), &DeviceTransport::pushReceived, this,
	    [weak, epoch](const QByteArray& bytes, qint64 arrivalNs) {
		    if (const auto value = weak.lock(); value && value->generation == epoch)
			    value->pushed(bytes, arrivalNs);
	    },
	    Qt::QueuedConnection);
	QObject::connect(
	    state->transport.get(), &DeviceTransport::transportError, this,
	    [weak, epoch](QString error) {
		    if (const auto value = weak.lock(); value && value->generation == epoch) {
			    // Inside a pass - a completion that runs a nested event loop
			    // delivers this - the replies it is settling and the queue it
			    // drains are not ours to touch: the pass retires when it ends.
			    if (value->working) {
				    if (value->deferredError.isEmpty())
					    value->deferredError =
					        error.isEmpty() ? QStringLiteral("The connection was lost") : error;
				    value->closeRequested = true;
				    return;
			    }
			    // Complete replies are owned before EOF is reported. Never
			    // authorize another TX while settling the error.
			    value->working = value->nativeActive = true;
			    if (value->current)
				    value->current->settleReplies();
			    if (value->filesOnly)
				    value->filesOnly->settleReplies();
			    value->nativeActive = false;
			    // Publish the already-correlated result while its snapshot
			    // is current. Retirement still follows immediately and no
			    // new physical transmission is authorized in between.
			    value->publishProgress();
			    value->working = false;
			    value->fail(std::move(error));
		    }
	    },
	    Qt::QueuedConnection);
	QObject::connect(
	    state->transport.get(), &SessionTransport::discoveryProgressed, this,
	    [weak, epoch](quint64 received, quint64 total) {
		    if (const auto value = weak.lock(); value && value->generation == epoch) {
			    value->descriptorReceived = received;
			    value->descriptorTotal = total;
			    if (value->owner)
				    Q_EMIT value->owner->discoveryProgressed();
		    }
	    },
	    Qt::QueuedConnection);
	QObject::connect(
	    state->transport.get(), &SessionTransport::filesOnlyReached, this,
	    [weak, epoch] {
		    if (const auto value = weak.lock())
			    value->filesOnlyDiscovered(epoch);
	    },
	    Qt::QueuedConnection);
	state->transport->open(Opening::encoded(state->lastSession + 1));
	state->working = false;
	state->notify();
	return true;
}

void ConnectionSession::disconnect()
{
	const auto state = d;
	if (state->working || state->retiring) {
		state->closeRequested = true;
		return;
	}
	state->retire();
}

void ConnectionSession::close()
{
	const auto state = d;
	state->terminal = true;
	disconnect();
}

bool ConnectionSession::ready() const
{
	return d->connected && d->current && d->current->inspector.isCurrent();
}

bool ConnectionSession::connecting() const
{
	return d->opening || d->types.refusing;
}

void ConnectionSession::setTypes(const QString& name)
{
	d->types.name = name;
	d->types.said = true;
}

QString ConnectionSession::types() const
{
	if (d->types.said)
		return d->types.name;
	const auto sets = deviceTypes();
	return sets.size() == 1 ? sets.first().name : QString{};
}

std::optional<ConnectionSession::RefusedDevice> ConnectionSession::refusedDevice() const
{
	return d->types.refused;
}

bool ConnectionSession::recoveryRequired() const
{
	return bool(d->retired) || (d->current && d->current->inspector.recoveryRequired());
}

void ConnectionSession::giveUpRecovery()
{
	Q_ASSERT(thread() == QThread::currentThread());
	const auto state = d;
	if (!state->retired)
		return;
	// It was closed and drained as its connection ended.
	state->retired.reset();
	state->retiredTarget.clear();
	state->retiredAddress.clear();
	if (state->error == Impl::elsewhere())
		state->error.clear();
	state->notify();
}

QString ConnectionSession::target() const
{
	return d->target;
}

QString ConnectionSession::lastError() const
{
	return d->error;
}

bool ConnectionSession::busy() const noexcept
{
	return d->current && d->current->inspector.pending() != 0;
}

bool ConnectionSession::readManySupported() const noexcept
{
	return ready() && bool(d->current->readMany);
}

std::optional<read_many::wire::Capability> ConnectionSession::readManyCapability() const noexcept
{
	return readManySupported() ? d->current->readMany : std::nullopt;
}

bool ConnectionSession::batchSupported() const noexcept
{
	return ready() && bool(d->current->batch);
}

std::optional<batch::wire::Capability> ConnectionSession::batchCapability() const noexcept
{
	return batchSupported() ? d->current->batch : std::nullopt;
}

bool ConnectionSession::pushSupported() const noexcept
{
	return ready() && d->push.capability.has_value();
}

std::optional<protocol::encoded::subscribe::Capability>
ConnectionSession::pushCapability() const noexcept
{
	return pushSupported() ? d->push.capability : std::nullopt;
}

QString ConnectionSession::pushProblem() const
{
	return pushSupported() ? QString{}
	       : ready()       ? d->push.without
	                       : QStringLiteral("not connected to a device");
}

std::optional<protocol::encoded::lists::Capability>
ConnectionSession::listCapability() const noexcept
{
	return ready() ? d->push.lists : std::nullopt;
}

namespace {
// What only a list can be refused for: how large its push would be, and a part of a Field that is
// larger than the device cuts parts of.
QString listRefusal(const protocol::encoded::lists::Capability& lists,
                    const runtime::RuntimeSchema& schema,
                    std::span<const protocol::encoded::lists::Item> items, const QStringList& names,
                    const protocol::encoded::subscribe::Subscription& settings)
{
	namespace lw = protocol::encoded::lists;
	std::size_t values = 0;
	for (std::size_t i = 0; i < items.size(); ++i) {
		const auto& item = items[i];
		values += item.bytes;
		const auto* field = schema.endpoint(descriptor::Category::Field, item.field);
		const auto* type = field ? schema.type(field->typeId) : nullptr;
		if (type && item.bytes != type->wireBytes && type->wireBytes > lists.partBytes)
			return QStringLiteral(
			           "\"%1\" is a part of a Field of %2 bytes: the device pushes parts "
			           "only of Fields up to %3 (DeviceServerOptions::partBytes)")
			    .arg(names.value(qsizetype(i)))
			    .arg(type->wireBytes)
			    .arg(lists.partBytes);
	}
	const auto push = lw::mostPushBytes(static_cast<lw::Mode>(settings.mode), items.size(), values);
	if (push > lists.pushBytes)
		return QStringLiteral("these values take a push of %1 bytes: the device's largest has %2 "
		                      "(DeviceServerOptions::pushBytes)")
		    .arg(push)
		    .arg(lists.pushBytes);
	return {};
}

// Why a watch cannot start, as a clause that fits after a colon; empty when it can.
QString watchRefusal(const std::optional<protocol::encoded::subscribe::Capability>& capability,
                     const QString& without, const protocol::encoded::lists::Capability* lists,
                     const runtime::RuntimeSchema* schema, bool ready,
                     std::span<const std::uint32_t> ids,
                     std::span<const protocol::encoded::lists::Item> items,
                     const QStringList& names, const ConnectionSession::WatchOptions& options,
                     const protocol::encoded::subscribe::Subscription& settings, bool callback)
{
	namespace sw = protocol::encoded::subscribe;
	if (!ready)
		return QStringLiteral("not connected to a device");
	if (!capability)
		return without;
	if (!callback)
		return QStringLiteral("no callback to give the values to");
	if (ids.empty())
		return QStringLiteral("no Field to watch");
	const auto limit =
	    std::min<std::size_t>(capability->maxItems, ConnectionSession::maxWatchedItems);
	if (ids.size() > limit)
		return QStringLiteral("%1 %2: the device pushes at most %3 in one watch")
		    .arg(ids.size())
		    .arg(lists ? QStringLiteral("values") : QStringLiteral("Fields"))
		    .arg(limit);
	const bool every = options.mode == sw::Mode::Every;
	if (!every && options.mode != sw::Mode::Changed)
		return QStringLiteral("a watch pushes Every period or what Changed");
	if ((capability->modes & (every ? sw::modeEvery : sw::modeChanged)) == 0)
		return every ? QStringLiteral("the device does not push Every period")
		             : QStringLiteral("the device does not push only what Changed");
	if (options.periodMs < std::max<std::uint32_t>(1, capability->minPeriodMs))
		return QStringLiteral("a period of %1 ms: the device's shortest is %2 ms")
		    .arg(options.periodMs)
		    .arg(std::max<std::uint32_t>(1, capability->minPeriodMs));
	if (!every && settings.heartbeatMs < options.periodMs)
		return QStringLiteral("a heartbeat of %1 ms: it is at least the period, %2 ms")
		    .arg(settings.heartbeatMs)
		    .arg(options.periodMs);
	const auto shortest = std::max<std::uint32_t>(3000, capability->minLeaseMs);
	if (options.leaseMs < shortest || options.leaseMs > capability->maxLeaseMs)
		return QStringLiteral("a lease of %1 ms: it is %2 to %3 ms here")
		    .arg(options.leaseMs)
		    .arg(shortest)
		    .arg(capability->maxLeaseMs);
	// Of paths it was looked at as they were resolved.
	for (std::size_t i = 0; names.isEmpty() && i < ids.size(); ++i)
		for (std::size_t j = 0; j < i; ++j)
			if (ids[i] == ids[j])
				return QStringLiteral("Field %1 is named twice").arg(ids[i]);
	if (lists)
		return listRefusal(*lists, *schema, items, names, settings);
	if (!sw::wellFormed(settings, ids))
		return QStringLiteral("the device cannot take this watch");
	return {};
}
} // namespace

bool ConnectionSession::Impl::watch(Wanted wanted, const WatchOptions& options, WatchTaker callback,
                                    QString* problem)
{
	namespace sw = protocol::encoded::subscribe;
	auto& session = *owner;
	auto heartbeat = std::uint32_t{0};
	if (options.mode == sw::Mode::Changed)
		heartbeat = options.heartbeatMs != 0
		                ? options.heartbeatMs
		                : std::max<std::uint32_t>(1000, options.periodMs > 0xffffffffu / 10
		                                                    ? 0xffffffffu
		                                                    : options.periodMs * 10);
	wanted.settings = {options.mode, options.periodMs, heartbeat, options.leaseMs};
	const auto refusal =
	    watchRefusal(session.pushCapability(), push.without, push.lists ? &*push.lists : nullptr,
	                 current ? &current->schema : nullptr, session.ready(), wanted.ids,
	                 wanted.items, wanted.names, options, wanted.settings, bool(callback));
	if (problem)
		*problem = refusal;
	if (!refusal.isEmpty())
		return false;
	if (!push.subscriber)
		push.subscriber = std::make_unique<OneWatch>();
	++push.watch;
	if (push.subscriber->running() || push.stopping) {
		// Replacing a watch: stop it first, start this one once that is answered.
		if (push.subscriber->running()) {
			push.subscriber->stop();
			push.stopping = true;
		}
		push.callback = nullptr;
		push.next = Push::Next{std::move(wanted), std::move(callback)};
	} else {
		if (!push.subscriber->start(wanted, lastSession, push.index, push.lists)) {
			if (problem)
				*problem = QStringLiteral("the session has no device session to watch on");
			return false;
		}
		push.callback = std::move(callback);
		push.leaseMs = options.leaseMs;
	}
	setWatch(WatchState::Starting);
	push.stateChanged = false;
	// A slot of the signal may delete the session: nothing of it after.
	const QPointer<ConnectionSession> guard(&session);
	Q_EMIT session.watchChanged();
	if (guard)
		guard->pumpSoon();
	return true;
}

bool ConnectionSession::watch(std::span<const std::uint32_t> ids, const WatchOptions& options,
                              WatchCallback callback, QString* problem)
{
	namespace sw = protocol::encoded::subscribe;
	namespace lw = protocol::encoded::lists;
	Impl::Wanted wanted{{}, {ids.begin(), ids.end()}, {}, {}};
	Impl::WatchTaker taker;
	if (!callback || !ready() || !d->push.lists) {
		if (callback)
			taker = [callback = std::move(callback)](const Impl::TakenPush& taken,
			                                         qint64 arrivalNs) {
				callback(taken.event, arrivalNs);
			};
		return d->watch(std::move(wanted), options, std::move(taker), problem);
	}
	// A list says how many bytes of each Field it takes. The callback gets the values with their
	// ids and statuses, as from any device.
	for (const auto id : ids) {
		const auto* field = d->current->schema.endpoint(descriptor::Category::Field, id);
		const auto* type = field ? d->current->schema.type(field->typeId) : nullptr;
		if (!type || !read_many::pushable(*type)) {
			if (problem)
				*problem = (field ? QStringLiteral("Field %1 is not a number, a bool or an enum")
				                  : QStringLiteral("the device has no Field %1"))
				               .arg(id);
			return false;
		}
		wanted.items.push_back({id, 0, type->wireBytes});
	}
	taker = [callback = std::move(callback), known = wanted.ids](const Impl::TakenPush& taken,
	                                                             qint64 arrivalNs) {
		using Status = protocol::encoded::read_many::ItemStatus;
		const auto& push = taken.list.push;
		std::vector<std::byte> body(2);
		body.reserve(push.frame.size() + 8 * push.there);
		sw::detail::store<std::uint16_t>(body, 0, static_cast<std::uint16_t>(push.there));
		for (const auto item : lw::PushItems(push, taken.held)) {
			const bool good = item.state == lw::State::Ok;
			const auto at = body.size();
			body.resize(at + 8);
			sw::detail::store<std::uint32_t>(body, at, known[item.index]);
			body[at + 4] = std::byte(good                                   ? Status::Ok
			                         : item.state == lw::State::Unavailable ? Status::Unavailable
			                                                                : Status::ReadError);
			sw::detail::store<std::uint16_t>(
			    body, at + 6, static_cast<std::uint16_t>(good ? item.bytes.size() : 0));
			if (good)
				body.insert(body.end(), item.bytes.begin(), item.bytes.end());
		}
		encoded::PushEvent event;
		event.status = encoded::PushStatus::Ok;
		event.items = sw::parseItems(body, known, sw::Mode::Changed);
		event.sequence = push.sequence;
		event.missed = taken.list.missed;
		callback(event, arrivalNs);
	};
	return d->watch(std::move(wanted), options, std::move(taker), problem);
}

bool ConnectionSession::watch(const QStringList& paths, const WatchOptions& options,
                              WatchValuesCallback callback, QString* problem)
{
	const auto refuse = [problem](QString why) {
		if (problem)
			*problem = std::move(why);
		return false;
	};
	const auto storage = d->current;
	if (!ready() || !storage)
		return refuse(QStringLiteral("not connected to a device"));
	if (!pushCapability())
		return refuse(pushProblem());
	if (!callback)
		return refuse(QStringLiteral("no callback to give the values to"));
	if (paths.isEmpty())
		return refuse(QStringLiteral("no Field to watch"));
	if (static_cast<std::size_t>(paths.size()) > maxWatchedItems)
		return refuse(QStringLiteral("%1 paths: a watch holds at most %2")
		                  .arg(paths.size())
		                  .arg(maxWatchedItems));
	std::vector<QByteArray> utf8;
	utf8.reserve(static_cast<std::size_t>(paths.size()));
	std::vector<std::string_view> views;
	views.reserve(static_cast<std::size_t>(paths.size()));
	for (const auto& path : paths) {
		utf8.push_back(path.toUtf8());
		views.emplace_back(utf8.back().constData(), static_cast<std::size_t>(utf8.back().size()));
	}
	auto resolved = std::make_shared<read_many::BasicWatchPaths<maxWatchedItems>>();
	const bool inList = d->push.lists.has_value();
	const auto found =
	    resolved->resolve(storage->schema, views,
	                      inList ? read_many::WatchOf::PartsToo : read_many::WatchOf::WholeFields);
	if (!found) {
		const auto at = found.index < views.size() ? views[found.index] : std::string_view{};
		// Of a list these two are about a value, and not about its whole Field.
		if (inList && found.status == dynamic::PathStatus::NotPushable)
			return refuse(QStringLiteral("\"%1\" is not pushed: watch() takes a number, a bool or "
			                             "an enum, a Field of its own or within one")
			                  .arg(QString::fromUtf8(at.data(), qsizetype(at.size()))));
		if (inList && found.status == dynamic::PathStatus::Repeated)
			return refuse(QStringLiteral("\"%1\" is in the watch already")
			                  .arg(QString::fromUtf8(at.data(), qsizetype(at.size()))));
		const auto target = storage->schema.resolvePath(at);
		const auto kind =
		    target ? dynamic::kindName(target.value.endpoint->category) : std::string_view{"Field"};
		std::array<char, 512> text{};
		const auto size = dynamic::describePath(found.status, at, kind, "watch", text);
		return refuse(
		    QString::fromUtf8(text.data(), static_cast<qsizetype>(std::min(size, text.size()))));
	}
	Impl::Wanted wanted{{}, {resolved->ids().begin(), resolved->ids().end()}, {}, {}};
	if (inList)
		wanted.items.assign(resolved->items().begin(), resolved->items().end());
	for (std::size_t i = 0; i < wanted.items.size(); ++i)
		wanted.names.push_back(paths[qsizetype(resolved->pathOf(i))]);
	return d->watch(
	    std::move(wanted), options,
	    [storage, resolved, inList, callable = std::move(callback)](const Impl::TakenPush& taken,
	                                                                qint64 arrivalNs) {
		    const auto& event = taken.event;
		    callable(inList ? resolved->values(storage->schema, taken.list.push, taken.held,
		                                       taken.list.missed)
		                    : resolved->values(storage->schema, event.items, event.missed,
		                                       event.heartbeat),
		             arrivalNs);
	    },
	    problem);
}

namespace {
QString pathProblem(dynamic::PathStatus status, std::string_view path, std::string_view kind,
                    std::string_view method)
{
	std::array<char, 512> text{};
	const auto size = dynamic::describePath(status, path, kind, method, text);
	return QString::fromUtf8(text.data(), static_cast<qsizetype>(std::min(size, text.size())));
}
} // namespace

ConnectionSession::Endpoint ConnectionSession::endpoint(const QString& path) const
{
	Endpoint found;
	found.session_ = const_cast<ConnectionSession*>(this);
	found.path_ = path;
	const auto storage = d->current;
	if (!ready() || !storage) {
		found.problem_ = QStringLiteral("not connected to a device");
		return found;
	}
	found.storage_ = storage;
	const auto utf8 = path.toUtf8();
	const std::string_view view{utf8.constData(), static_cast<std::size_t>(utf8.size())};
	const auto target = storage->schema.resolvePath(view);
	if (!target) {
		found.status_ = target.status == runtime::Status::MemberNotFound ||
		                        target.status == runtime::Status::IndexOutOfRange
		                    ? dynamic::PathStatus::NoMember
		                    : dynamic::PathStatus::NoEndpoint;
		found.problem_ = pathProblem(found.status_, view, "Field", "read");
		return found;
	}
	const auto& endpoint = *target.value.endpoint;
	const auto leaf = target.value.handle.leafType();
	found.member_ = leaf != endpoint.typeId;
	if (found.member_ && endpoint.category != descriptor::Category::Field) {
		found.status_ = dynamic::PathStatus::MemberOfCall;
		found.problem_ =
		    pathProblem(found.status_, view, dynamic::kindName(endpoint.category), "call");
		return found;
	}
	const auto* type = storage->schema.type(leaf);
	found.id_ = endpoint.id;
	found.category_ = endpoint.category;
	found.capabilities_ = endpoint.capabilities;
	found.type_ = endpoint.typeId;
	found.leaf_ = leaf;
	found.response_ = endpoint.responseTypeId;
	found.offset_ = target.value.handle.wireOffset();
	found.size_ = type ? type->wireBytes : 0;
	found.status_ = dynamic::PathStatus::Ok;
	return found;
}

std::shared_ptr<ConnectionStorage>
ConnectionSession::Endpoint::current(client::Status& status) const noexcept
{
	if (status_ != dynamic::PathStatus::Ok) {
		status = client::Status::InvalidArgument;
		return {};
	}
	if (!session_) {
		status = client::Status::NotAdmitted;
		return {};
	}
	auto owner = session_->operationStorage(status);
	if (!owner)
		return {};
	if (owner != storage_.lock()) {
		status = client::Status::NotAdmitted;
		return {};
	}
	return owner;
}

namespace {
// Why the session takes no request now, by the status of operationStorage().
QString sessionWords(client::Status status)
{
	switch (status) {
		case client::Status::Busy:
			return QStringLiteral(
			    "the session is delivering a result: ask again on a later turn of the event loop");
		case client::Status::Closed:
			return QStringLiteral("the session is closed");
		case client::Status::RecoveryRequired:
			return QStringLiteral(
			    "the last connection ended with a request on its way: connect again first");
		default:
			return QStringLiteral("not connected to a device");
	}
}

// Why its queue did not take one: change is a write or a call.
QString queueWords(client::Status status, bool change)
{
	switch (status) {
		case client::Status::Busy:
			return change ? QStringLiteral("another change is still on its way")
			              : QStringLiteral("a result is being delivered: ask again on a "
			                               "later turn of the event loop");
		case client::Status::QueueFull:
			return QStringLiteral("the queue of requests is full: ask again when it has room");
		case client::Status::PayloadFull:
			return QStringLiteral("the queue has no room for this request: ask again when it has");
		case client::Status::Unsupported:
			return QStringLiteral("the device does not support it");
		case client::Status::InvalidArgument:
			return QStringLiteral("the request is not valid: a timeout of 0 or past the "
			                      "longest allowed, or no callback");
		default:
			return QStringLiteral("the request was refused (status %1)")
			    .arg(static_cast<unsigned>(status));
	}
}
} // namespace

client::Submission ConnectionSession::Endpoint::refused(client::Status status,
                                                        QString* problem) const
{
	if (problem) {
		if (status_ != dynamic::PathStatus::Ok)
			*problem = problem_;
		else if (status == client::Status::NotAdmitted)
			*problem = QStringLiteral("\"%1\" was resolved on another connection: resolve it again")
			               .arg(path_);
		else
			*problem = sessionWords(status);
	}
	return {status, {}};
}

client::Submission ConnectionSession::Endpoint::explained(client::Submission submitted,
                                                          QString* problem, bool change) const
{
	if (submitted || !problem || !problem->isEmpty())
		return submitted;
	*problem = submitted.status == client::Status::NotAdmitted
	               ? QStringLiteral("\"%1\" was resolved on another connection: resolve it again")
	                     .arg(path_)
	               : queueWords(submitted.status, change);
	return submitted;
}

client::Submission ConnectionSession::Endpoint::refusedPath(dynamic::PathStatus status,
                                                            std::string_view method,
                                                            QString* problem) const
{
	if (problem) {
		const auto utf8 = path_.toUtf8();
		*problem = pathProblem(status, {utf8.constData(), static_cast<std::size_t>(utf8.size())},
		                       dynamic::kindName(category_), method);
	}
	return {status == dynamic::PathStatus::ReadOnly ? client::Status::ReadOnly
	                                                : client::Status::InvalidArgument,
	        {}};
}

void ConnectionSession::Endpoint::ask(detail::Verb verb, detail::Shape shape, const QVariant& value,
                                      std::uint32_t timeoutMs,
                                      const std::shared_ptr<detail::Request>& request) const
{
	const auto completion = [request](const dynamic::DynamicResult& result) noexcept {
		request->complete(result);
	};
	QString why = unfit(shape, verb == detail::Verb::Call);
	client::Submission sent;
	if (why.isEmpty())
		switch (verb) {
			case detail::Verb::Read:
				sent = read(completion, timeoutMs, &why);
				break;
			case detail::Verb::Write:
				sent = write(value, completion, timeoutMs, &why);
				break;
			case detail::Verb::Call:
				sent = call(value, completion, timeoutMs, &why);
				break;
		}
	if (!sent)
		request->refuse(sent.status, why, mistaken(sent.status, why));
}

QString ConnectionSession::Endpoint::unfit(detail::Shape shape, bool call) const
{
	if (status_ == dynamic::PathStatus::NotAdmitted)
		return session_ && session_->ready()
		           ? QStringLiteral("\"%1\" was looked up before the device was connected: call "
		                            "endpoint() again")
		                 .arg(path_)
		           : QStringLiteral("not connected to a device");
	client::Status status;
	const auto owner = current(status);
	if (!owner || shape == detail::Shape::Nothing)
		return {};
	// Read what is called, or the other way round: the request says so itself.
	if (call == (category_ == descriptor::Category::Field))
		return {};
	const auto* type = owner->schema.type(call ? response_ : leaf_);
	if (!type)
		return {};
	if (type->kind == TypeKind::Void)
		return QStringLiteral("\"%1\" gives no value: call it without a type").arg(path_);
	if (shape == detail::Shape::Any)
		return {};
	using detail::Shape;
	const char* gives = nullptr;
	const char* takeAs = nullptr;
	bool fits = false;
	switch (type->kind) {
		case TypeKind::Void:
			break;
		case TypeKind::Enum:
			gives = "one of a list of names";
			takeAs = "QString";
			fits = shape == Shape::Text;
			break;
		case TypeKind::Struct:
			gives = "a struct";
			takeAs = "QVariantMap";
			fits = shape == Shape::Struct;
			break;
		case TypeKind::Array:
			gives = "an array";
			takeAs = "QVariantList";
			fits = shape == Shape::Array;
			break;
		case TypeKind::Scalar:
			switch (type->scalarCode) {
				case ScalarCode::Bool:
					gives = "true or false";
					takeAs = "bool";
					fits = shape == Shape::Bool || shape == Shape::Text;
					break;
				case ScalarCode::F32:
				case ScalarCode::F64:
					gives = "a number with a fraction";
					takeAs = "float or double";
					fits = shape == Shape::Real || shape == Shape::Text;
					break;
				default:
					gives = "a whole number";
					takeAs = "an integer";
					fits = shape == Shape::Whole || shape == Shape::Real || shape == Shape::Text;
					break;
			}
			break;
	}
	if (fits)
		return {};
	return QStringLiteral("\"%1\" gives %2: take it as %3")
	    .arg(path_, QLatin1StringView(gives), QLatin1StringView(takeAs));
}

bool ConnectionSession::Endpoint::mistaken(client::Status status, const QString& why) const
{
	// Without a connection nothing is known of the path; the rest of the
	// refusals are the connection's or the moment's.
	if (!session_ || !session_->ready() ||
	    (status != client::Status::InvalidArgument && status != client::Status::ReadOnly))
		return false;
	session_->d->sayMistake(path_, why);
	return true;
}

namespace detail {
namespace {
// The session's storage when it is connected to the device the types were made
// from; otherwise nothing, with request told why.
std::shared_ptr<ConnectionStorage> held(const QPointer<ConnectionSession>& session,
                                        const std::shared_ptr<ConnectionStorage>& storage,
                                        std::uint64_t fingerprint, client::Status status,
                                        const std::shared_ptr<Request>& request)
{
	if (!session || !storage) {
		request->refuse(status, sessionWords(status), false);
		return {};
	}
	// With setTypes() a connection of another device is not there at all. This is
	// one with types of none, or of another set.
	if (storage->schema.fingerprint() != fingerprint) {
		request->refuse(client::Status::NotAdmitted,
		                QStringLiteral("these types are of another device than the connected one"),
		                false);
		return {};
	}
	return storage;
}
} // namespace

void TypedCalls::read(const QPointer<ConnectionSession>& session, const TypedPlace& place,
                      std::uint64_t fingerprint, std::uint32_t timeoutMs,
                      const std::shared_ptr<Request>& request)
{
	auto status = client::Status::NotAdmitted;
	const auto storage =
	    session ? session->operationStorage(status) : std::shared_ptr<ConnectionStorage>{};
	if (!held(session, storage, fingerprint, status, request))
		return;
	const auto sent = session->readFieldValue(
	    place.id,
	    [request](const dynamic::DynamicResult& result) noexcept {
		    request->complete(result);
	    },
	    timeoutMs);
	if (!sent)
		request->refuse(sent.status, queueWords(sent.status, false), false);
}

void TypedCalls::change(const QPointer<ConnectionSession>& session, const TypedPlace& place,
                        std::uint64_t fingerprint, const QByteArray& bytes, const QString& misfit,
                        std::uint32_t timeoutMs, const std::shared_ptr<Request>& request)
{
	auto status = client::Status::NotAdmitted;
	const auto storage =
	    session ? session->operationStorage(status) : std::shared_ptr<ConnectionStorage>{};
	if (!held(session, storage, fingerprint, status, request))
		return;
	if (!misfit.isEmpty()) {
		const auto path = QString::fromUtf8(place.path);
		session->d->sayMistake(path, misfit);
		request->refuse(client::Status::InvalidArgument, misfit, true);
		return;
	}
	const auto operation = place.kind == TypedPlace::Kind::Command ? client::Operation::Command
	                       : place.kind == TypedPlace::Kind::Service
	                           ? client::Operation::Service
	                           : client::Operation::FieldWrite;
	const auto sent = session->submitOperation(
	    storage, operation, place.id, bytes,
	    [request](const dynamic::DynamicResult& result) noexcept {
		    request->complete(result);
	    },
	    timeoutMs);
	if (!sent)
		request->refuse(sent.status, queueWords(sent.status, true), false);
}
} // namespace detail

void ConnectionSession::stopWatching()
{
	auto& push = d->push;
	push.callback = nullptr;
	push.next.reset();
	if (push.subscriber && push.subscriber->running()) {
		push.subscriber->stop();
		push.stopping = true;
	}
	++push.watch;
	const QPointer<ConnectionSession> guard(this);
	if (push.state != WatchState::Off) {
		d->setWatch(WatchState::Off);
		push.stateChanged = false;
		Q_EMIT watchChanged();
	}
	if (guard)
		guard->pumpSoon();
}

ConnectionSession::WatchState ConnectionSession::watchState() const noexcept
{
	return d->push.state;
}

void ConnectionSession::setUnsolicitedPushCallback(UnsolicitedPushCallback callback)
{
	d->unsolicited = std::move(callback);
}

quint64 ConnectionSession::unsolicitedPushes() const noexcept
{
	return d->unsolicitedCount;
}

quint64 ConnectionSession::lostAnswers() const noexcept
{
	return d->lostAnswers;
}

QDateTime ConnectionSession::lastLostAnswer() const
{
	return d->lastLostAnswer;
}

QString ConnectionSession::watchProblem() const
{
	return d->push.problem;
}

bool ConnectionSession::cancel(client::RequestHandle handle) noexcept
{
	bool cancelled = false;
	if (const auto files = d->filesOnly)
		cancelled = files->client.cancelUnsent(handle);
	else if (const auto owner = d->current)
		cancelled = files::Submitter<HostWorkbench>::cancel(owner->inspector, handle);
	// A pass completes it: report Cancelled on the next turn, not on a timer.
	if (cancelled)
		pumpSoon();
	return cancelled;
}

bool ConnectionSession::filesSupported() const noexcept
{
	if (filesOnly())
		return d->transport->supportsResourceReplies();
	return ready() && d->transport && d->transport->supportsResourceReplies() &&
	       d->current->backend.supportsResource();
}

bool ConnectionSession::filesOnly() const noexcept
{
	return d->connected && d->filesOnly && d->transport && !d->types.refusing;
}

ConnectionSession::Limitation ConnectionSession::limitation() const noexcept
{
	return d->limitation;
}

QString ConnectionSession::limitationText() const
{
	return d->limitationText;
}

QStringList ConnectionSession::discoveredPaths() const
{
	return d->discoveredPaths;
}

quint64 ConnectionSession::refusedDescriptorSize() const noexcept
{
	return d->refusedDescriptorSize;
}

quint64 ConnectionSession::descriptorReceived() const noexcept
{
	return d->descriptorReceived;
}

quint64 ConnectionSession::descriptorTotal() const noexcept
{
	return d->descriptorTotal;
}

std::shared_ptr<FilesOnlyStorage>
ConnectionSession::filesOnlyStorage(client::Status& status) const noexcept
{
	Q_ASSERT(thread() == QThread::currentThread());
	status = client::Status::Ok;
	if (!filesOnly())
		return {};
	if (d->terminal)
		status = client::Status::Closed;
	else if (d->working || d->retiring)
		status = client::Status::Busy;
	else
		return d->filesOnly;
	return {};
}

std::shared_ptr<ConnectionStorage>
ConnectionSession::operationStorage(client::Status& status) const noexcept
{
	Q_ASSERT(thread() == QThread::currentThread());
	if (d->terminal)
		status = client::Status::Closed;
	else if (recoveryRequired())
		status = client::Status::RecoveryRequired;
	else if (!ready())
		status = client::Status::NotAdmitted;
	else if (d->working || d->retiring)
		status = client::Status::Busy;
	else {
		status = client::Status::Ok;
		return d->current;
	}
	return {};
}

std::shared_ptr<ConnectionStorage> ConnectionSession::storage() const
{
	return d->current;
}

HostWorkbench* ConnectionSession::workbench() const
{
	return ready() ? &d->current->inspector : nullptr;
}

void ConnectionSession::wake() noexcept
{
	Q_ASSERT(thread() == QThread::currentThread());
	if (d->connected)
		pumpSoon();
}

bool ConnectionSession::reserveSessionsThrough(quint32 lastUsed)
{
	if (d->working || d->retiring || d->connected || d->opening ||
	    lastUsed == std::numeric_limits<quint32>::max())
		return false;
	d->lastSession = std::max(d->lastSession, lastUsed);
	return true;
}

void ConnectionSession::setWriteChunkBytes(int bytes)
{
	d->writeChunk = std::max(0, bytes);
	if (d->transport)
		d->transport->setWriteChunkBytes(d->writeChunk);
}

void ConnectionSession::setExchangeTimeout(int milliseconds)
{
	d->exchangeTimeout = std::max(0, milliseconds);
	if (d->transport)
		d->transport->setTimeout(d->exchangeTimeout);
}

ConnectionSession::IdentityState ConnectionSession::identityState() const noexcept
{
	return d->identityState;
}

QString ConnectionSession::deviceId() const
{
	return d->identityId;
}

QString ConnectionSession::deviceName() const
{
	return d->identityName;
}

QString ConnectionSession::deviceModel() const
{
	return d->identityModel;
}

QString ConnectionSession::deviceFirmware() const
{
	return d->identityFirmware;
}

QString ConnectionSession::identityProblem() const
{
	return d->identityProblem;
}

QString ConnectionSession::nameProblem(const QString& name) const
{
	const auto utf8 = name.toUtf8();
	const std::string_view text(utf8.constData(), static_cast<std::size_t>(utf8.size()));
	if (name.trimmed().isEmpty())
		return QStringLiteral("a name cannot be empty");
	if (name.trimmed() != name)
		return QStringLiteral("it starts or ends with a space");
	if (static_cast<std::size_t>(utf8.size()) > ::telemetry::protocol::identity::maxText)
		return QStringLiteral("too long: %1 of at most %2 bytes")
		    .arg(utf8.size())
		    .arg(::telemetry::protocol::identity::maxText);
	const int most = maxNameBytes();
	if (most == 0)
		return QStringLiteral("this device takes no request long enough for a name");
	if (utf8.size() > most)
		return QStringLiteral("too long for this device: %1 of at most %2 bytes")
		    .arg(utf8.size())
		    .arg(most);
	if (!::telemetry::protocol::identity::validText(text))
		return QStringLiteral("it holds a tab or other control character");
	return {};
}

bool ConnectionSession::renamable() const noexcept
{
	return d->connected && filesSupported() && d->identityState == IdentityState::Known &&
	       ::resource::has(d->identityRead.flags, ::resource::FileFlag::Writable) &&
	       !d->identityRename.running() &&
	       d->identityRename.step != Impl::IdentityRename::Step::Ended;
}

bool ConnectionSession::keepsName() const noexcept
{
	return d->identityState == IdentityState::Known &&
	       ::resource::has(d->identityRead.flags, ::resource::FileFlag::Savable);
}

int ConnectionSession::maxNameBytes() const noexcept
{
	namespace identity = ::telemetry::protocol::identity;
	const auto batch = batchCapability();
	if (!batch || d->identityState != IdentityState::Known)
		return static_cast<int>(identity::maxText);
	// The identity is written whole in one request. batch.bin says how large a
	// request the device takes, less the frame header that a file WRITE does
	// not have.
	const std::size_t request = batch->requestLimit + ::telemetry::protocol::encoded::headerBytes;
	const std::size_t rest = ::resource::protocol::wire::writeRequestHeaderSize +
	                         identity::headerBytes + identity::texts * sizeof(std::uint16_t) +
	                         d->identityRestBytes;
	return static_cast<int>(rest >= request ? 0 : std::min(request - rest, identity::maxText));
}

ConnectionSession::ModbusMapState ConnectionSession::modbusMapState() const noexcept
{
	return d->mapState;
}

QByteArray ConnectionSession::modbusMap() const
{
	return d->mapBytes;
}

QString ConnectionSession::modbusMapProblem() const
{
	return d->mapProblem;
}

bool ConnectionSession::writeRefused(client::Input request) const noexcept
{
	// Only a WRITE or a SAVE (operations 4 and 5: u8 op, u32 index, ...) names
	// a file to change or keep.
	if (request.size() < 5 || (request[0] != std::byte{4} && request[0] != std::byte{5}) ||
	    d->protocolWriteAllowed)
		return false;
	std::uint32_t index = 0;
	for (int i = 0; i < 4; ++i)
		index |= static_cast<std::uint32_t>(std::to_integer<unsigned>(request[1 + i])) << (8 * i);
	const auto& paths = d->discoveredPaths;
	if (index >= static_cast<std::uint32_t>(paths.size()))
		return false;
	return protocolFile(paths[static_cast<qsizetype>(index)]);
}

bool ConnectionSession::protocolFile(const QString& path) const noexcept
{
	// The SDK's own files are the protocol's, never a host's to rewrite. Named
	// one by one, not by their folder: an RPC mailbox under /telemetry/ is
	// written by its client (doc/DeviceFileConventions.md).
	static const QString protocolFiles[] = {
	    QStringLiteral("/telemetry/descriptor.bin"), QStringLiteral("/telemetry/values.bin"),
	    QStringLiteral("/telemetry/identity.bin"),   QStringLiteral("/telemetry/session.bin"),
	    QStringLiteral("/telemetry/read-many.bin"),  QStringLiteral("/telemetry/batch.bin"),
	    QStringLiteral("/telemetry/subscribe.bin"),  QStringLiteral("/telemetry/modbus.bin")};
	return std::find(std::begin(protocolFiles), std::end(protocolFiles), path) !=
	       std::end(protocolFiles);
}

bool ConnectionSession::rename(const QString& name)
{
	auto& state = *d;
	if (!renamable() || name == state.identityName || !nameProblem(name).isEmpty())
		return false;
	const auto text = [](const QString& value) {
		return value.toUtf8();
	};
	const auto id = text(state.identityId), utf8 = text(name), model = text(state.identityModel),
	           firmware = text(state.identityFirmware);
	const auto view = [](const QByteArray& bytes) {
		return std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size()));
	};
	std::array<std::byte, ::telemetry::protocol::identity::writtenBytes> encoded{};
	const auto written = ::telemetry::protocol::identity::write(
	    {view(id), view(utf8), view(model), view(firmware)}, encoded);
	if (written == 0)
		return false;
	auto& rename = state.identityRename;
	rename = {};
	rename.step = Impl::IdentityRename::Step::Write;
	rename.epoch = state.generation;
	rename.oldName = state.identityName;
	rename.bytes =
	    QByteArray(reinterpret_cast<const char*>(encoded.data()), static_cast<qsizetype>(written));
	rename.due = true;
	// renamable() is false until it ends.
	const QPointer<ConnectionSession> guard(this);
	Q_EMIT identityChanged();
	if (guard)
		guard->pumpSoon();
	return true;
}

void ConnectionSession::process()
{
	const auto state = d;
	state->progress();
}

void ConnectionSession::pumpSoon() noexcept
{
	if (d->pumpQueued)
		return;
	d->pumpQueued = true;
	// The session is the context: nothing runs after it is gone.
	QTimer::singleShot(0, this, [this] {
		d->pumpQueued = false;
		process();
	});
}
} // namespace telemetry::integration::qt
