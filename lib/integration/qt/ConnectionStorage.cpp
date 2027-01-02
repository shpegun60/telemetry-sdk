/*
 * @file ConnectionStorage.cpp
 * @brief Descriptor ownership, guarded TX and deadline-ordered RX for Qt sessions.
 * @author Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT
 */
#include <integration/qt/ConnectionStorage.hpp>
#include <wire/BatchWire.hpp>
#include <wire/EncodedWire.hpp>
#include <cstdlib>

namespace telemetry::integration::qt {
ConnectionStorage::ConnectionStorage(QByteArray bytes) : descriptor(std::move(bytes))
{
	elapsed.start();
}

ConnectionStorage::~ConnectionStorage()
{
	closeAndDrain();
}

quint32 ConnectionStorage::now() const noexcept
{
	return static_cast<quint32>(elapsed.elapsed());
}

client::Input ConnectionStorage::input() const noexcept
{
	return {reinterpret_cast<const std::byte*>(descriptor.constData()),
	        static_cast<std::size_t>(descriptor.size())};
}

QString ConnectionStorage::initialize(quint32 session, bool admit)
{
	if (storage)
		return QStringLiteral("Connection storage cannot be initialized twice");
	runtime::RuntimeSchemaWorkspace sizing{{}, {}, {}, {}, {}};
	const auto required = runtime::RuntimeSchema::parse(input(), sizing);
	if (!required && required.status != runtime::Status::Capacity)
		return QStringLiteral("Descriptor rejected (status %1, error %2)")
		    .arg(static_cast<unsigned>(required.status))
		    .arg(static_cast<unsigned>(required.error));
	types.resize(required.requirements.types);
	members.resize(required.requirements.members);
	enums.resize(required.requirements.enumEntries);
	catalogs.resize(required.requirements.catalogs);
	endpoints.resize(required.requirements.endpoints);
	storage = std::make_unique<runtime::RuntimeSchemaWorkspace>(types, members, enums, catalogs,
	                                                            endpoints);
	const auto parsed = runtime::RuntimeSchema::parse(input(), *storage);
	if (!parsed)
		return QStringLiteral("Descriptor rejected (status %1, error %2)")
		    .arg(static_cast<unsigned>(parsed.status))
		    .arg(static_cast<unsigned>(parsed.error));
	schema = parsed.schema;
	return admit ? admitSession(session) : QString{};
}

QString ConnectionStorage::admitSession(quint32 session)
{
	const auto status = inspector.admit(schema, input().first(64), session);
	return status == client::Status::Ok
	           ? QString{}
	           : QStringLiteral("Admission refused (status %1)").arg(static_cast<unsigned>(status));
}

client::Packet ConnectionStorage::progressTransport(DeviceTransport* transport)
{
	// Nothing will come any more: the request need not wait for its own limit.
	if (transport && transport->gaveUp())
		backend.cancel(client::Status::Timeout);
	inspector.process(now());
	if (remoteAccepted) {
		remoteAccepted = false;
		(void)inspector.onSendAccepted(inspector.session(), remoteRequestId);
	}
	const auto packet = inspector.nextPacket();
	if (transport && packet && transport->canStage()) {
		// A packet the medium can never carry is not sent and not kept waiting:
		// its request ends here, and the ones behind it go on.
		if (!transport->refusal(packet).isEmpty()) {
			backend.cancel(client::Status::Unsupported);
			inspector.process(now());
			return packet;
		}
	}
	if (transport && packet && transport->canStage() && transport->stage(packet)) {
		if (inspector.prepareHandoff(packet.session, packet.requestId)) {
			// A Resource Write or Save is raw Resource bytes, not an Encoded packet.
			const auto parsed = protocol::encoded::parse(packet.bytes);
			if (packet.mayExecute &&
			    (packet.reply == client::ReplyFrame::Resource ||
			     (parsed && parsed.header.operation != protocol::encoded::Operation::FieldRead &&
			      parsed.header.operation != protocol::encoded::Operation::ReadMany &&
			      !(parsed.header.operation == protocol::encoded::Operation::Batch &&
			        protocol::encoded::batch::onlyReads(parsed.payload)))))
				mutationAuthorized = true;
			remoteRequestId = packet.requestId;
			if (!transport->sendStaged())
				inspector.invalidate();
		} else
			transport->discardStaged();
	}
	return packet;
}

void ConnectionStorage::settleReplies()
{
	const auto time = now();
	for (auto it = replies.begin(); it != replies.end();) {
		if (!client::expired(time, it->due)) {
			++it;
			continue;
		}
		deliveringArrivalNs = it->arrivalNs;
		(void)inspector.onReply(it->bytes, it->session, it->id);
		deliveringArrivalNs = 0;
		it = replies.erase(it);
	}
	inspector.process(time);
}

bool ConnectionStorage::acceptPacket(quint32 session, quint32 id) noexcept
{
	if (session != inspector.session() || id != remoteRequestId)
		return false;
	remoteAccepted = true;
	return true;
}

bool ConnectionStorage::receivePacket(const QByteArray& bytes, quint32 session, quint32 id,
                                      qint64 arrivalNs)
{
	if (session != inspector.session() || id != remoteRequestId || !replies.empty() ||
	    bytes.size() < 0 || static_cast<std::size_t>(bytes.size()) > rx.size())
		return false;
	const auto* first = reinterpret_cast<const std::byte*>(bytes.constData());
	replies.push_back({{first, first + bytes.size()}, session, id, now(), arrivalNs});
	return true;
}

void ConnectionStorage::closeAndDrain()
{
	// Once: a completion callback that deletes its session reaches this again
	// from inside the drain it runs in, where nothing could progress.
	if (closed)
		return;
	closed = true;
	// Never progress TX here. onReply enforces the existing absolute deadline;
	// queued readback from a successful Write is closed before another handoff.
	for (const auto& reply : replies)
		if (client::expired(now(), reply.due)) {
			deliveringArrivalNs = reply.arrivalNs;
			(void)inspector.onReply(reply.bytes, reply.session, reply.id);
			deliveringArrivalNs = 0;
		}
	replies.clear();
	inspector.close();
	for (unsigned i = 0; i < 16 && !inspector.drained(); ++i)
		inspector.process(now());
	if (!inspector.drained())
		std::abort();
}

FilesOnlyStorage::FilesOnlyStorage()
{
	elapsed.start();
}

FilesOnlyStorage::~FilesOnlyStorage()
{
	closeAndDrain();
}

quint32 FilesOnlyStorage::now() const noexcept
{
	return static_cast<quint32>(elapsed.elapsed());
}

bool FilesOnlyStorage::admit() noexcept
{
	return client.admit({}, 1) == client::Status::Ok;
}

// A twin of ConnectionStorage::progressTransport and settleReplies, kept apart
// for the files-only queue. Two deliberate
// differences: replies settle at once here, since nothing is due-ordered on a
// files-only queue, and a refused send revokes the client's admission
// (invalidate) where the Workbench's own invalidate() is used there.
void FilesOnlyStorage::progressTransport(DeviceTransport* transport)
{
	client.process(now());
	if (remoteAccepted) {
		remoteAccepted = false;
		(void)client.onSendAccepted(client.session(), remoteRequestId);
	}
	const auto packet = client.nextPacket();
	if (transport && packet && transport->canStage()) {
		if (!transport->refusal(packet).isEmpty()) {
			backend.cancel(client::Status::Unsupported);
			client.process(now());
			return;
		}
	}
	if (transport && packet && transport->canStage() && transport->stage(packet)) {
		if (client.prepareHandoff(packet.session, packet.requestId)) {
			remoteRequestId = packet.requestId;
			if (!transport->sendStaged())
				client.invalidate();
		} else
			transport->discardStaged();
	}
}

void FilesOnlyStorage::settleReplies()
{
	for (const auto& reply : replies) {
		deliveringArrivalNs = reply.arrivalNs;
		(void)client.onReply(reply.bytes, reply.session, reply.id);
		deliveringArrivalNs = 0;
	}
	replies.clear();
	client.process(now());
}

bool FilesOnlyStorage::acceptPacket(quint32 session, quint32 id) noexcept
{
	if (session != client.session() || id != remoteRequestId)
		return false;
	remoteAccepted = true;
	return true;
}

bool FilesOnlyStorage::receivePacket(const QByteArray& bytes, quint32 session, quint32 id,
                                     qint64 arrivalNs)
{
	if (session != client.session() || id != remoteRequestId || !replies.empty() ||
	    static_cast<std::size_t>(bytes.size()) > rx.size())
		return false;
	const auto* first = reinterpret_cast<const std::byte*>(bytes.constData());
	replies.push_back({{first, first + bytes.size()}, session, id, now(), arrivalNs});
	return true;
}

void FilesOnlyStorage::closeAndDrain()
{
	if (closed)
		return;
	closed = true;
	// Replies already owned complete their requests; nothing new is sent.
	for (const auto& reply : replies) {
		deliveringArrivalNs = reply.arrivalNs;
		(void)client.onReply(reply.bytes, reply.session, reply.id);
		deliveringArrivalNs = 0;
	}
	replies.clear();
	client.close();
	for (unsigned i = 0; i < 16 && !client.drained(); ++i)
		client.process(now());
	if (!client.drained())
		std::abort();
}
} // namespace telemetry::integration::qt
