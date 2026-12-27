// The computer's own port code against a pseudo-terminal: Qt Serial Port opens
// it by its path as it would an ST-LINK's. Linux only. MIT.
#include "Checks.hpp"
#include "MeasuringDevice.hpp"
#include "bench/SerialPeer.hpp"
#include <integration/qt/ConnectionSession.hpp>
#include <integration/qt/SerialLink.hpp>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QTimer>
#include <QtSerialPort/QSerialPort>
#include <fcntl.h>
#include <pty.h>
#include <termios.h>
#include <unistd.h>
#include <array>

namespace {
using namespace serial_bench;

// The end the device holds; the other is a path under /dev/pts.
class Master final : public QIODevice {
public:
	Master()
	{
		int slave = -1;
		char name[128]{};
		if (openpty(&master_, &slave, name, nullptr, nullptr) != 0)
			return;
		termios raw{};
		(void)tcgetattr(slave, &raw);
		cfmakeraw(&raw);
		(void)tcsetattr(slave, TCSANOW, &raw);
		(void)fcntl(master_, F_SETFL, O_NONBLOCK);
		path_ = QString::fromLatin1(name);
		::close(slave);
		QIODevice::open(QIODevice::ReadWrite | QIODevice::Unbuffered);
		QObject::connect(&poll_, &QTimer::timeout, this, [this] {
			poll();
		});
		poll_.start(1);
	}

	~Master() override
	{
		pull();
	}

	QString path() const
	{
		return path_;
	}

	// The cable comes out.
	void pull()
	{
		poll_.stop();
		if (master_ >= 0)
			::close(master_);
		master_ = -1;
	}

	bool isSequential() const override
	{
		return true;
	}

	qint64 bytesAvailable() const override
	{
		return in_.size() + QIODevice::bytesAvailable();
	}

	qint64 bytesToWrite() const override
	{
		return out_.size();
	}

protected:
	qint64 readData(char* data, qint64 size) override
	{
		const auto count = std::min<qint64>(size, in_.size());
		std::copy_n(in_.constData(), count, data);
		in_.remove(0, count);
		return count;
	}

	qint64 writeData(const char* data, qint64 size) override
	{
		out_.append(data, size);
		return size;
	}

private:
	void poll()
	{
		if (!out_.isEmpty()) {
			const auto count = ::write(master_, out_.constData(), std::size_t(out_.size()));
			if (count > 0) {
				out_.remove(0, count);
				Q_EMIT bytesWritten(count);
			}
		}
		char buffer[4096];
		const auto count = ::read(master_, buffer, sizeof buffer);
		if (count > 0) {
			in_.append(buffer, count);
			Q_EMIT readyRead();
		}
	}

	int master_ = -1;
	QString path_;
	QByteArray in_, out_;
	QTimer poll_;
};
} // namespace

void checkPseudoTerminal(Tally& check)
{
	qt::ConnectionSession session;
	const auto attempt = [&](const QString& port, int baud = 115200) {
		auto transport = std::make_unique<qt::SerialTransport>();
		transport->setTarget(port, baud);
		if (!session.connectTransport(std::move(transport)))
			return session.lastError();
		(void)await(
		    [&] {
			    return !session.connecting();
		    },
		    20000);
		const auto said = session.ready() ? QStringLiteral("connected") : session.lastError();
		std::printf("  %s\n", qPrintable(said));
		return said;
	};
	const auto missing = QStringLiteral("/dev/ttyTelemetryNotThere");
	check(attempt(missing).startsWith(QStringLiteral("There is no port %1").arg(missing)))
	    .says(QStringLiteral("an absent port"));

	auto line = std::make_unique<Master>();
	if (!check(!line->path().isEmpty()).says(QStringLiteral("a pseudo-terminal opens")))
		return;
	auto peer = std::make_unique<SerialPeer>(*line, PeerOptions{.device = &measuringDevice});
	const auto path = line->path();

	// The rights are the file's own: root has them all, so it is left out.
	if (geteuid() != 0) {
		const auto rights = QFile::permissions(path);
		QFile::setPermissions(path, {});
		check(attempt(path) ==
		      QStringLiteral(
		          "You may not open %1. Add yourself to the %2 group (sudo usermod -aG %2 $USER), "
		          "then log out and in again.")
		          .arg(path, QFileInfo(path).group()))
		    .says(QStringLiteral("a port without the right to it"));
		QFile::setPermissions(path, rights);
	}
	{
		QSerialPort another(path);
		check(another.open(QIODevice::ReadWrite))
		    .says(QStringLiteral("another program has the port"));
		check(attempt(path).startsWith(QStringLiteral("%1 is in use by another program").arg(path)))
		    .says(QStringLiteral("a taken port"));
	}
	check(attempt(path) == QStringLiteral("connected"))
	    .says(QStringLiteral("connects once the port is free"));
	check(await(
	          [&] {
		          return session.deviceName() == QStringLiteral("Serial device");
	          },
	          5000))
	    .says(QStringLiteral("the device's name"));
	check(attempt(path, 250000) == QStringLiteral("connected"))
	    .says(QStringLiteral("connects at a rate that is not a usual one"));
	// The next statement opens the port itself, as a program with a boot loader does.
	std::array<int, 3> refused{};
	const auto foreign = [&](int& count) {
		QSerialPort another(path);
		count += !another.open(QIODevice::ReadWrite);
	};
	for (int again = 0; again < 15; ++again) {
		(void)session.connectTransport([&] {
			auto transport = std::make_unique<qt::SerialTransport>();
			transport->setTarget(path);
			return transport;
		}());
		(void)await([&] {
			return !session.connecting();
		});
		session.disconnect();
		foreign(refused[0]);
		for (const bool closed : {true, false}) {
			auto alone = std::make_unique<qt::SerialTransport>();
			alone->setTarget(path);
			alone->open(qt::Opening::encoded(9));
			(void)await([&] {
				return alone->ready();
			});
			if (closed)
				alone->close();
			else
				alone.reset();
			foreign(refused[closed ? 1 : 2]);
		}
	}
	check(refused == std::array{0, 0, 0})
	    .says(QStringLiteral("another opens it right after disconnect(), close() and the "
	                         "transport's end (refused %1, %2, %3 times of 15)")
	              .arg(refused[0])
	              .arg(refused[1])
	              .arg(refused[2]));
	check(attempt(path) == QStringLiteral("connected"))
	    .says(QStringLiteral("and it connects again"));
	// The device goes with the cable.
	peer.reset();
	line->pull();
	check(await(
	          [&] {
		          return !session.ready() && !session.connecting();
	          },
	          5000) &&
	      session.lastError().startsWith(QStringLiteral("%1 is gone").arg(path)))
	    .says(QStringLiteral("a pulled cable: \"%1\"").arg(session.lastError()));
	session.disconnect();
	check(qt::SerialLink::waitUntilClosed(3000)).says(QStringLiteral("the port is let go"));
}
