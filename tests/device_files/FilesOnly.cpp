// A device whose files are readable but whose descriptor is missing, too
// small or broken connects files only: telemetry is refused with the reason,
// the listed paths are kept for naming a typo, and the files are still read.
// A device that does not speak the protocol is a plain failure. MIT.
#include <integration/qt/ConnectionSession.hpp>
#include <integration/telemetry/v3/IdentityFile.hpp>
#include <resource/BytesFile.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include "Served.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <vector>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace files = telemetry::integration::files;
namespace cl = telemetry::client;
using Limitation = qt::ConnectionSession::Limitation;

namespace {
unsigned checks = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Files-only check %u failed at line %d\n", checks, line);
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

bool await(const std::function<bool()>& done, int milliseconds = 10000)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return done();
}

// Runs the owner loop, without sleeping, until done or 10 s: what it times is
// the session's own, not a polling loop's.
bool runUntil(const std::function<bool()>& done)
{
	QEventLoop loop;
	QTimer poll, limit;
	QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
		if (done())
			loop.quit();
	});
	QObject::connect(&limit, &QTimer::timeout, &loop, &QEventLoop::quit);
	poll.start(0);
	limit.setSingleShot(true);
	limit.start(10000);
	if (!done())
		loop.exec();
	return done();
}

struct Device {
	std::uint32_t read() noexcept
	{
		return 42;
	}
} device;

constexpr telemetry::Model model{
    telemetry::group("test", telemetry::field<&Device::read>("Value", device))};

// Lists 200 bytes, then ends after 100: a broken descriptor file.
struct ShortFile {
	[[nodiscard]] resource::FileSize size() const noexcept
	{
		return 200;
	}

	[[nodiscard]] resource::ReadResult read(resource::Cursor cursor,
	                                        resource::Output output) const noexcept
	{
		constexpr resource::Cursor total = 100;
		if (cursor > total)
			return {resource::Status::InvalidCursor, cursor};
		if (cursor == total)
			return {resource::Status::Ok, cursor, 0, true};
		const auto count = std::min<resource::Cursor>(output.size(), total - cursor);
		std::fill_n(output.begin(), count, std::byte{0x11});
		return {resource::Status::Ok, cursor + count, static_cast<std::uint32_t>(count),
		        cursor + count == total};
	}
};

// Listed and readable by its flags, but every read fails on the device.
struct FailingFile {
	[[nodiscard]] resource::FileSize size() const noexcept
	{
		return 128;
	}

	[[nodiscard]] resource::ReadResult read(resource::Cursor cursor,
	                                        resource::Output) const noexcept
	{
		return {resource::Status::InternalError, cursor};
	}
};

std::array<std::byte, 300> logBytes{};
std::array<std::byte, 10> tinyBytes{};
std::array<std::byte, 128> brokenBytes{};
const resource::BytesFile logFile{logBytes};
const resource::BytesFile tinyFile{tinyBytes};
const resource::BytesFile brokenFile{brokenBytes};
// The owner's case: the descriptor's name is mistyped in the firmware.
const auto typo = resource::filesystem(resource::file("/telemetry/descripter.bin", brokenFile),
                                       resource::file("/logs/events.csv", logFile));
const auto tiny = resource::filesystem(resource::file("/telemetry/descriptor.bin", tinyFile),
                                       resource::file("/logs/events.csv", logFile));
const ShortFile shortFile{};
const FailingFile failingFile{};
const auto shortened = resource::filesystem(resource::file("/telemetry/descriptor.bin", shortFile),
                                            resource::file("/logs/events.csv", logFile));
const auto failing = resource::filesystem(resource::file("/telemetry/descriptor.bin", failingFile),
                                          resource::file("/logs/events.csv", logFile));
const auto broken = resource::filesystem(resource::file("/telemetry/descriptor.bin", brokenFile),
                                         resource::file("/logs/events.csv", logFile));

// A device's identity a client may rename and that keeps it: write() through
// check(), save() at once.
struct RenamableIdentity : resource::telemetry::v3::IdentityFile {
	unsigned saves = 0;

	[[nodiscard]] resource::WriteResult write(resource::Cursor cursor, resource::Input bytes,
	                                          bool final) noexcept
	{
		std::string_view name;
		if (cursor != 0 || !final || check(bytes, name) != resource::Status::Ok || !rename(name))
			return {resource::Status::InvalidData, cursor};
		const auto size = static_cast<std::uint32_t>(bytes.size());
		return {resource::Status::Ok, size, size, true};
	}

	[[nodiscard]] resource::SaveResult save(resource::Cursor cursor) noexcept
	{
		++saves;
		return {resource::Status::Ok, cursor, true};
	}
};

using Peer = ServedPeer<model>;

struct Sink {
	std::vector<std::byte>* into;

	bool operator()(cl::Input piece) noexcept
	{
		into->insert(into->end(), piece.begin(), piece.end());
		return true;
	}
};

using Reader = files::FileReader<qt::ConnectionSession, Sink>;

bool connected(qt::ConnectionSession& session, Peer& peer)
{
	CHECK(session.connectTcpReference(QStringLiteral("127.0.0.1"), peer.listener.port()));
	return await([&] {
		return session.ready() || session.filesOnly() ||
		       (!session.connecting() && !session.lastError().isEmpty());
	});
}

// The file at index in the device's list, read whole through the session.
std::vector<std::byte> readWhole(qt::ConnectionSession& session, resource::FileIndex index)
{
	std::vector<std::byte> bytes;
	Reader reader{session, Sink{&bytes}};
	CHECK(reader.start(index) == cl::Status::Ok);
	CHECK(await([&] {
		(void)reader.poll();
		return reader.finished();
	}));
	CHECK(reader.state() == files::ReadState::Complete);
	return bytes;
}

void filesStillWork(qt::ConnectionSession& session)
{
	CHECK(!session.ready() && session.filesOnly() && session.filesSupported());
	// lastError() is for a failed connection; this one is open, with a reason.
	CHECK(session.lastError().isEmpty() && !session.limitationText().isEmpty() &&
	      !session.recoveryRequired());
	// This Session branch captures callbacks too; it must refuse a null one
	// without leaving work for a later event-loop turn to invoke.
	std::array<std::byte, resource::protocol::wire::listRequestSize> request{};
	CHECK(resource::protocol::client::makeList(request, 0).status ==
	      resource::protocol::client::BuildStatus::Ok);
	void (*nullCompletion)(const cl::ResultView&) noexcept = nullptr;
	const auto refusedFile = session.submitResource(request, files::maxReplyBytes, nullCompletion);
	CHECK(!refusedFile && refusedFile.status == cl::Status::InvalidArgument && !session.busy());
	// Telemetry is refused; the files are not.
	const auto refused = session.readFieldValue(
	    0, [](const telemetry::integration::dynamic::DynamicResult&) noexcept {
	    });
	CHECK(!refused);
	const auto log = readWhole(session, 1);
	CHECK(log.size() == logBytes.size() &&
	      std::equal(logBytes.begin(), logBytes.end(), log.begin()));
}

void noDescriptor()
{
	Peer peer{typo.view()};
	qt::ConnectionSession session;
	CHECK(connected(session, peer));
	CHECK(session.limitation() == Limitation::NoDescriptor);
	CHECK((session.discoveredPaths() == QStringList{QStringLiteral("/telemetry/descripter.bin"),
	                                                QStringLiteral("/logs/events.csv")}));
	filesStillWork(session);
	// The mistyped file itself can be read for inspection.
	CHECK(readWhole(session, 0).size() == brokenBytes.size());
	session.disconnect();
	CHECK(!session.filesOnly() && !session.filesSupported() &&
	      session.limitation() == Limitation::None);
}

void descriptorTooSmall()
{
	Peer peer{tiny.view()};
	qt::ConnectionSession session;
	CHECK(connected(session, peer));
	CHECK(session.limitation() == Limitation::DescriptorSize &&
	      session.refusedDescriptorSize() == 10);
	filesStillWork(session);
	CHECK(readWhole(session, 0).size() == tinyBytes.size());
}

void descriptorBroken()
{
	for (std::size_t i = 0; i < brokenBytes.size(); ++i)
		brokenBytes[i] = std::byte(0xc3 ^ i);
	Peer peer{broken.view()};
	qt::ConnectionSession session;
	CHECK(connected(session, peer));
	// Read whole, then rejected by the parser: still files only.
	CHECK(session.limitation() == Limitation::DescriptorRejected);
	CHECK(session.limitationText().startsWith(QStringLiteral("Telemetry is not available: ")));
	filesStillWork(session);
	const auto descriptorBytes = readWhole(session, 0);
	CHECK(descriptorBytes.size() == brokenBytes.size() &&
	      std::equal(brokenBytes.begin(), brokenBytes.end(), descriptorBytes.begin()));
}

void descriptorShort()
{
	Peer peer{shortened.view()};
	qt::ConnectionSession session;
	CHECK(connected(session, peer));
	// Framing intact, the file broken: files only, and the file is the evidence.
	CHECK(session.limitation() == Limitation::DescriptorRejected);
	filesStillWork(session);
}

void descriptorUnreadable()
{
	Peer peer{failing.view()};
	qt::ConnectionSession session;
	CHECK(connected(session, peer));
	CHECK(session.limitation() == Limitation::DescriptorUnreadable);
	filesStillWork(session);
}

void notTheProtocol()
{
	Peer peer{typo.view()};
	peer.device.garbage = true;
	qt::ConnectionSession session;
	CHECK(connected(session, peer));
	CHECK(!session.ready() && !session.filesOnly() && !session.filesSupported());
	CHECK(session.limitation() == Limitation::None && !session.lastError().isEmpty());
}
} // namespace

// A files-only device is renamed as any other: its identity's WRITE - with a
// 24-character MCU id, longer than a files-only queue once held - goes on the
// files-only queue, then SAVE, then the read-back.
void renamedFilesOnly()
{
	RenamableIdentity identity;
	CHECK(identity.set("0123456789ABCDEF01234567", "Bench analyzer", "PA-3", "1.4.2"));
	const auto table =
	    resource::filesystem(resource::file("/telemetry/descripter.bin", brokenFile),
	                         resource::file(telemetry::protocol::identity::path, identity));
	Peer peer{table.view()};
	qt::ConnectionSession session;
	// Files only, the identity is read by the session's own turns too, never
	// by a timer: well within the 100 ms backstop of the moment it connects.
	QElapsedTimer sinceConnected;
	qint64 identityMs = -1;
	QObject::connect(&session, &qt::ConnectionSession::stateChanged, &session, [&] {
		if (session.filesOnly() && !sinceConnected.isValid())
			sinceConnected.start();
	});
	QObject::connect(&session, &qt::ConnectionSession::identityChanged, &session, [&] {
		if (identityMs < 0 && sinceConnected.isValid() &&
		    session.identityState() == qt::ConnectionSession::IdentityState::Known)
			identityMs = sinceConnected.elapsed();
	});
	CHECK(session.connectTcpReference(QStringLiteral("127.0.0.1"), peer.listener.port()));
	CHECK(runUntil([&] {
		return session.identityState() == qt::ConnectionSession::IdentityState::Known;
	}));
	std::printf("Files-only identity read: Known %lld ms after connecting\n",
	            static_cast<long long>(identityMs));
	CHECK(session.filesOnly() && identityMs >= 0 && identityMs < 80);
	CHECK(session.renamable() && session.keepsName());
	bool finished = false;
	auto result = qt::ConnectionSession::RenameResult::NotRenamed;
	QObject::connect(&session, &qt::ConnectionSession::renameFinished, &session,
	                 [&](qt::ConnectionSession::RenameResult ended, const QString&) {
		                 finished = true;
		                 result = ended;
	                 });
	CHECK(session.rename(QStringLiteral("Bench B")));
	CHECK(await([&] {
		return finished;
	}));
	CHECK(result == qt::ConnectionSession::RenameResult::Renamed &&
	      session.deviceName() == QStringLiteral("Bench B") && identity.name() == "Bench B" &&
	      identity.saves == 1);
	session.disconnect();
}

// A file that takes whatever is written to it.
struct Sponge {
	[[nodiscard]] resource::FileSize size() const noexcept
	{
		return 4096;
	}

	[[nodiscard]] resource::WriteResult write(resource::Cursor cursor, resource::Input bytes,
	                                          bool final) noexcept
	{
		const auto size = static_cast<std::uint32_t>(bytes.size());
		return {resource::Status::Ok, cursor + size, size, final};
	}
};

// A request that was sent and answered after its own timeout leaves a
// files-only connection needing recovery that it does not do: the connection
// ends, with words, and a new one works (A2 F5).
void lostRequestEndsTheConnection()
{
	Peer peer{typo.view()};
	qt::ConnectionSession session;
	CHECK(connected(session, peer));
	CHECK(session.filesOnly());
	peer.device.hold = true;
	bool done = false;
	cl::Status status = cl::Status::Ok;
	CHECK(files::stat(
	    session, 1,
	    [&](const files::StatResult& result) noexcept {
		    done = true;
		    status = result.operation.status;
	    },
	    150));
	CHECK(await([&] {
		return done;
	}));
	CHECK(status == cl::Status::Timeout);
	// The reply comes late and is taken; the connection is still said to be open.
	peer.device.hold = false;
	CHECK(await(
	    [&] {
		    return !session.filesOnly() && !session.connecting();
	    },
	    3000));
	CHECK(!session.lastError().isEmpty() && !session.filesSupported());
	CHECK(connected(session, peer));
	CHECK(session.filesOnly());
	filesStillWork(session);
}

// A request handed to the transport cannot be cancelled on a files-only
// connection either; one still queued can (A2 F4, files only).
void cancelOfASentRequestFilesOnly()
{
	Peer peer{typo.view()};
	qt::ConnectionSession session;
	CHECK(connected(session, peer));
	CHECK(session.filesOnly());
	peer.device.silent = true;
	bool firstDone = false, secondDone = false;
	cl::Status first = cl::Status::Ok, second = cl::Status::Ok;
	const auto sent = files::stat(
	    session, 1,
	    [&](const files::StatResult& result) noexcept {
		    firstDone = true;
		    first = result.operation.status;
	    },
	    600);
	CHECK(sent);
	CHECK(await([&] {
		return peer.device.received == 1;
	}));
	const auto queued = files::stat(session, 1, [&](const files::StatResult& result) noexcept {
		secondDone = true;
		second = result.operation.status;
	});
	CHECK(queued);
	CHECK(!session.cancel(sent.handle));
	CHECK(session.cancel(queued.handle));
	CHECK(await([&] {
		return secondDone;
	}));
	CHECK(second == cl::Status::Cancelled && !firstDone);
	CHECK(await([&] {
		return firstDone;
	}));
	CHECK(first == cl::Status::Timeout);
}

// The identity's first request meets a request pool another request has just
// filled: it is asked again, not given up (A2 F10).
void identityRetriesAFullPool()
{
	RenamableIdentity identity;
	CHECK(identity.set("0123456789ABCDEF01234567", "Bench analyzer", "PA-3", "1.4.2"));
	Sponge sponge;
	const auto table =
	    resource::filesystem(resource::file("/telemetry/descripter.bin", brokenFile),
	                         resource::file(telemetry::protocol::identity::path, identity),
	                         resource::file("/logs/sponge.bin", sponge));
	Peer peer{table.view()};
	qt::ConnectionSession session;
	bool filled = false, written = false;
	QObject::connect(&session, &qt::ConnectionSession::stateChanged, &session, [&] {
		if (!session.filesOnly() || filled)
			return;
		filled = true;
		// The whole pool: a WRITE's header and the rest in payload.
		std::array<std::byte, qt::filesRequestBytes> request{};
		std::array<std::byte,
		           qt::filesRequestBytes - resource::protocol::wire::writeRequestHeaderSize>
		    data{};
		const auto built = resource::protocol::client::makeWrite(request, 2, 0, data, true);
		CHECK(built.status == resource::protocol::client::BuildStatus::Ok &&
		      built.written == request.size());
		CHECK(session.submitResource(request, 64, [&](const cl::ResultView&) noexcept {
			written = true;
		}));
	});
	CHECK(session.connectTcpReference(QStringLiteral("127.0.0.1"), peer.listener.port()));
	CHECK(await([&] {
		return session.identityState() == qt::ConnectionSession::IdentityState::Known ||
		       session.identityState() == qt::ConnectionSession::IdentityState::Unreadable;
	}));
	CHECK(filled && session.identityState() == qt::ConnectionSession::IdentityState::Known &&
	      session.deviceName() == QStringLiteral("Bench analyzer"));
	CHECK(await([&] {
		return written;
	}));
}

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	for (std::size_t i = 0; i < logBytes.size(); ++i)
		logBytes[i] = std::byte('a' + i % 26);
	noDescriptor();
	descriptorTooSmall();
	descriptorBroken();
	descriptorShort();
	descriptorUnreadable();
	notTheProtocol();
	renamedFilesOnly();
	lostRequestEndsTheConnection();
	cancelOfASentRequestFilesOnly();
	identityRetriesAFullPool();
	std::printf("Files-only connection: %u checks, 0 failures\n", checks);
	return 0;
}
