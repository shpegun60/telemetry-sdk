// What subscribe.bin offers is what the device takes, and a name it has no room
// for is refused before it is sent. DeviceServers of 512 and 128 bytes that push more
// Fields than one request can name, and an identity a client may
// rename, over TCP: the largest watch and the longest name go through, one more
// Field and one more byte are refused in words by the ConnectionSession - and the
// connection stays open through all of it. Every failure is printed, so a run on
// another version says what differs. MIT.
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/DeviceListener.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <integration/telemetry/v3/IdentityFile.hpp>
#include <resource/FileSystem.hpp>
#include <telemetry/Telemetry.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <array>
#include <cstdio>
#include <functional>
#include <memory>
#include <numeric>
#include <utility>
#include <vector>
namespace qt = telemetry::integration::qt;
namespace tcp = telemetry::integration::tcp;
namespace encoded = telemetry::integration::encoded;
using Session = qt::ConnectionSession;

namespace {
unsigned checks = 0, failures = 0;
std::size_t rxNow = 0;

void check(bool ok, const char* what)
{
	++checks;
	if (!ok) {
		++failures;
		std::printf("Offers %zu: FAILED: %s\n", rxNow, what);
	}
}

bool await(const std::function<bool()>& done, int milliseconds = 5000)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return done();
}

constexpr std::size_t groupSize = 32, groups = 5, fieldCount = groupSize * groups;
std::array<std::uint8_t, groupSize> row{};
constexpr std::array<const char*, groupSize> names{
    "0",  "1",  "2",  "3",  "4",  "5",  "6",  "7",  "8",  "9",  "10", "11", "12", "13", "14", "15",
    "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31"};

template<std::size_t... I>
constexpr auto rows(const char* name, std::index_sequence<I...>) noexcept
{
	return telemetry::group(name, telemetry::field(names[I], row[I])...);
}

constexpr auto each = std::make_index_sequence<groupSize>{};
constexpr telemetry::Model model{rows("a", each), rows("b", each), rows("c", each), rows("d", each),
                                 rows("e", each)};

std::vector<std::uint32_t> first(std::size_t count)
{
	std::vector<std::uint32_t> ids;
	for (std::uint32_t i = 0; i < count; ++i)
		ids.push_back((i / groupSize) << 16 | (i % groupSize));
	return ids;
}

// Of the Model's 160; a list of them goes in as many pieces as the receive buffer needs.
constexpr std::uint16_t most = 150;
static_assert(most < fieldCount); // one more is a Field, too

// Its name is a client's to change.
struct Identity : resource::telemetry::v3::IdentityFile {
	[[nodiscard]] resource::WriteResult write(resource::Cursor cursor, resource::Input bytes,
	                                          bool final) noexcept
	{
		std::string_view name;
		if (cursor != 0 || !final || check(bytes, name) != resource::Status::Ok || !rename(name))
			return {resource::Status::InvalidData, cursor};
		const auto size = static_cast<std::uint32_t>(bytes.size());
		return {resource::Status::Ok, size, size, true};
	}
};

template<std::size_t RxBytes>
using Server =
    tcp::DeviceServer<model,
                      {.rxBytes = RxBytes, .files = 1, .pushFields = most, .pushBytes = 2048}>;

// The server and how many connections it accepted.
template<std::size_t RxBytes>
struct Device : Server<RxBytes> {
	using Base = Server<RxBytes>;
	using Base::Base;
	unsigned accepted = 0;

	void accept() noexcept
	{
		Base::accept();
		++accepted;
	}
};

template<std::size_t RxBytes>
struct Bench {
	Identity identity;
	std::unique_ptr<Device<RxBytes>> device;
	std::unique_ptr<qt::DeviceListener> listener;
	Session session;

	explicit Bench(const QByteArray& id, const QByteArray& model = {},
	               const QByteArray& firmware = {})
	{
		rxNow = RxBytes;
		check(
		    identity.set(id.toStdString(), "Old name", model.toStdString(), firmware.toStdString()),
		    "the identity is one");
		device = std::make_unique<Device<RxBytes>>(
		    resource::file(telemetry::protocol::identity::path, identity));
		listener = std::make_unique<qt::DeviceListener>(*device);
		check(device->fault() == tcp::DeviceServerFault::None && listener->listen() &&
		          session.connectTcpReference(QStringLiteral("127.0.0.1"), listener->port()) &&
		          await([&] {
			          return session.ready() &&
			                 session.identityState() == Session::IdentityState::Known;
		          }),
		      "the connection opens and the identity is read");
	}

	// The same connection, never opened again.
	bool open() const
	{
		return session.ready() && listener->connected() && device->accepted == 1;
	}

	bool renamed(const QString& name)
	{
		bool ended = false;
		const auto watching = QObject::connect(&session, &Session::renameFinished, &session, [&] {
			ended = true;
		});
		const bool started = session.rename(name);
		(void)await(
		    [&] {
			    return !started || ended || !session.ready();
		    },
		    3000);
		QObject::disconnect(watching);
		return started && identity.name() == name.toStdString() && session.deviceName() == name;
	}
};

template<std::size_t RxBytes>
void watches()
{
	Bench<RxBytes> bench(QByteArrayLiteral("EMU-1"));
	const auto capability = bench.session.pushCapability();
	check(capability && capability->maxItems == most,
	      "subscribe.bin offers what the device has room for, whatever one request can name");
	QString problem;
	std::size_t values = 0;
	const auto pushed = [&](const encoded::PushEvent& event, qint64) {
		values = event.items.count;
	};
	const auto all = first(most);
	check(bench.session.watch(all, Session::WatchOptions::every(20), pushed, &problem) &&
	          await([&] {
		          return values == most;
	          }) &&
	          bench.open(),
	      "a watch of exactly that many runs");
	bench.session.stopWatching();
	const auto more = first(most + 1u);
	const bool sent = bench.session.watch(more, Session::WatchOptions::every(20), pushed, &problem);
	// Whatever was sent has reached the device by now.
	(void)await(
	    [&] {
		    return !bench.open();
	    },
	    300);
	check(!sent && problem.contains(QString::number(most)), "one Field more is refused in words");
	check(bench.open(), "and the connection is the first one");
}

// Every text of 64 bytes: the largest rename there is, 292 bytes.
void largestRename()
{
	Bench<512> bench(QByteArray(64, 'i'), QByteArray(64, 'm'), QByteArray(64, 'f'));
	check(bench.session.maxNameBytes() == 64, "a name of 64 bytes fits 512");
	check(bench.renamed(QString(64, QLatin1Char('n'))) && bench.open(),
	      "the largest rename goes through");
	check(bench.session.nameProblem(QString(65, QLatin1Char('n'))) ==
	          QStringLiteral("too long: 65 of at most 64 bytes"),
	      "65 bytes are no name at all");
}

// 16 + 12 + 4 * 2 bytes and the id, the model and the firmware leave 32 of 128.
void smallRename()
{
	Bench<128> bench(QByteArray(30, 'i'), QByteArray(20, 'm'), QByteArray(10, 'f'));
	check(bench.session.maxNameBytes() == 32, "the limit is what the request leaves for the name");
	check(bench.session.nameProblem(QString(32, QLatin1Char('n'))).isEmpty() &&
	          bench.renamed(QString(32, QLatin1Char('n'))) && bench.open(),
	      "a name that fills the buffer goes through");
	const auto problem = bench.session.nameProblem(QString(33, QLatin1Char('x')));
	check(problem == QStringLiteral("too long for this device: 33 of at most 32 bytes"),
	      "one byte more is refused in words");
	check(!bench.renamed(QString(33, QLatin1Char('x'))) && bench.open() &&
	          bench.identity.name() == std::string(32, 'n'),
	      "and is not sent: the connection and the name stay");
	// Two bytes a letter: the limit is of bytes.
	check(!bench.session.nameProblem(QString(17, QChar(0x0416))).isEmpty() &&
	          bench.session.nameProblem(QString(16, QChar(0x0416))).isEmpty(),
	      "the limit counts UTF-8 bytes");
	bench.session.disconnect();
	check(bench.session.maxNameBytes() == 64, "without a device the limit is the format's");
}

// The rest of the identity alone fills the request: no name can be sent.
void noRename()
{
	Bench<128> bench(QByteArray(64, 'i'), QByteArray(64, 'm'));
	check(bench.session.maxNameBytes() == 0 &&
	          bench.session.nameProblem(QStringLiteral("n")) ==
	              QStringLiteral("this device takes no request long enough for a name"),
	      "no room for a name is said as such");
	check(!bench.renamed(QStringLiteral("n")) && bench.open(), "and nothing is sent");
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	watches<512>();
	watches<128>();
	largestRename();
	smallRename();
	noRename();
	std::printf("Offers: %u checks, %u failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
