// The serial line: the SDK's SerialTransport over a port of this program, and at
// its other end a COBS endpoint and a DeviceServer as in a board's firmware. The
// device answers on the port's thread, one request at a time and in order. MIT.
#include "Device.hpp"

#include <cobs/Cobs.h>
#include <integration/qt/SerialLink.hpp>
#include <integration/qt/SerialTransport.hpp>
#include <integration/serial/Profile.hpp>
#include <wire/EncodedWire.hpp>
#include <wire/SubscribeWire.hpp>
#include <QtCore/QElapsedTimer>
#include <QtCore/QMutex>
#include <QtCore/QTimer>
#include <algorithm>
#include <cstring>
#include <random>
#include <vector>

namespace lost_answers {
namespace {
namespace qt = telemetry::integration::qt;
namespace ew = telemetry::protocol::encoded;
constexpr std::uint32_t noField = 0xffffffff;

class SerialLine final : public Line {
	using Endpoint =
	    cobs::Endpoint<::wire::Pool<8, 1>, telemetry::integration::serial::FrameFormat>;

public:
	explicit SerialLine(qint32 baud) : baud_(baud)
	{
		const bool bound = bool(device_.bind(
		                       [this](std::span<const std::uint8_t> frame) noexcept {
			                       return answer(frame);
		                       },
		                       []() noexcept {
			                       return false;
		                       })) &&
		                   bool(tap_.bind(
		                       [](std::span<const std::uint8_t>) noexcept {
			                       return false;
		                       },
		                       []() noexcept {
			                       return false;
		                       }));
		if (!bound)
			qFatal("The line could not bind its endpoints");
		clock_.start();
	}

	std::unique_ptr<qt::SessionTransport> transport() override
	{
		auto made = std::make_unique<qt::SerialTransport>();
		made->setTarget(QStringLiteral("LINE"), baud_);
		qt::SerialSeam::link(*made).setPorts([this] {
			return std::make_unique<Port>(*this);
		});
		return made;
	}

	void play(Script script) override
	{
		const QMutexLocker locker(&mutex_);
		script_ = std::move(script);
		random_.seed(script_.seed);
		seen_ = {};
		server_->done.mixesUp = script_.mixesUp;
		opened_ = false;
		plays_ = true;
	}

	Seen seen() const override
	{
		const QMutexLocker locker(&mutex_);
		return seen_;
	}

	const Done& done() const override
	{
		return server_->done;
	}

private:
	// The port's two sides; lives on the port's thread.
	class End final : public QIODevice {
	public:
		explicit End(SerialLine& line) : line_(line)
		{
			QIODevice::open(QIODevice::ReadWrite | QIODevice::Unbuffered);
			QObject::connect(&turn_, &QTimer::timeout, this, [this] {
				bool something = false;
				{
					const QMutexLocker locker(&line_.mutex_);
					line_.turn();
					something = !line_.toComputer_.isEmpty();
				}
				sleep();
				if (something)
					Q_EMIT readyRead();
			});
			turn_.setTimerType(Qt::PreciseTimer);
			turn_.setSingleShot(true);
			sleep();
		}

		bool isSequential() const override
		{
			return true;
		}

		qint64 bytesAvailable() const override
		{
			const QMutexLocker locker(&line_.mutex_);
			return line_.toComputer_.size() + QIODevice::bytesAvailable();
		}

	private:
		qint64 readData(char* data, qint64 size) override
		{
			const QMutexLocker locker(&line_.mutex_);
			const auto count = std::min<qint64>(size, line_.toComputer_.size());
			std::memcpy(data, line_.toComputer_.constData(), std::size_t(count));
			line_.toComputer_.remove(0, count);
			return count;
		}

		qint64 writeData(const char* data, qint64 size) override
		{
			{
				const QMutexLocker locker(&line_.mutex_);
				line_.arrived(QByteArray(data, size));
				line_.turn();
			}
			sleep();
			QMetaObject::invokeMethod(
			    this,
			    [this, size] {
				    Q_EMIT bytesWritten(size);
				    if (bytesAvailable() > 0)
					    Q_EMIT readyRead();
			    },
			    Qt::QueuedConnection);
			return size;
		}

		// Until an answer is due, and at most until the next push may be. Twenty lines that
		// turned at each millisecond starved Windows' timers, and with them each other.
		void sleep()
		{
			const QMutexLocker locker(&line_.mutex_);
			const auto due = line_.busyUntil_ - line_.clock_.elapsed();
			turn_.start(due > 0 ? int(due) : 10);
		}

		SerialLine& line_;
		QTimer turn_;
	};

	class Port final : public qt::SerialPort {
	public:
		explicit Port(SerialLine& line) : line_(line)
		{}

		qt::SerialProblem open(const QString&, qint32) override
		{
			end_ = std::make_unique<End>(line_);
			return {};
		}

		void close() override
		{
			end_.reset();
		}

		QIODevice& device() override
		{
			return *end_;
		}

		QString identity() const override
		{
			return QStringLiteral("LINE");
		}

	private:
		SerialLine& line_;
		std::unique_ptr<End> end_;
	};

	// Under the mutex, as all below.
	Frame describe(Input body, bool toDevice)
	{
		Frame frame{toDevice, false, 0, 0, 0, body};
		if (const auto parsed = ew::parse(body)) {
			frame.operation = unsigned(parsed.header.operation);
			frame.number = parsed.header.requestId;
			frame.probe = parsed.header.endpoint == noField;
			opened_ = plays_;
		}
		auto& count = toDevice ? (frame.probe ? seen_.probes : seen_.requests)
		                       : (frame.probe ? seen_.probeAnswers : seen_.answers);
		frame.nth = count++;
		return frame;
	}

	Fate fateOf(const Frame& frame)
	{
		return plays_ && script_.fate ? script_.fate(frame) : Fate::Passes;
	}

	QByteArray changed(QByteArray bytes, Fate fate)
	{
		if (plays_ && script_.damage > 0)
			for (auto& byte : bytes)
				if (double(random_() >> 11) * 0x1p-53 < script_.damage) {
					byte = char(byte ^ (1 + random_() % 255));
					++seen_.damagedBytes;
					++server_->done.damaged;
				}
		if ((fate == Fate::Lost || fate == Fate::EndDamaged) && !script_.untold)
			++server_->done.damaged;
		if (fate == Fate::Lost)
			return {};
		if (fate == Fate::EndDamaged)
			bytes[bytes.size() - 1] = '\x55';
		if (fate == Fate::Twice)
			bytes += bytes;
		return bytes;
	}

	void arrived(QByteArray bytes)
	{
		// What the computer meant, read beside the line.
		tap_.consume(view(bytes));
		auto fate = Fate::Passes;
		while (tap_.has_packet()) {
			const auto packet = tap_.pop_packet();
			fate = fateOf(describe(bodyOf(packet), true));
		}
		device_.consume(view(changed(std::move(bytes), fate)));
	}

	void turn()
	{
		serving(server_.get());
		for (;;) {
			const auto now = clock_.elapsed();
			device_.poll(std::uint32_t(now));
			if (now < busyUntil_)
				return;
			if (const auto next = server_->outgoing(std::uint32_t(now), true); !next.empty()) {
				leaving_ = next;
				std::vector<std::byte> said(next.begin(), next.end());
				if (plays_ && script_.says)
					script_.says(said);
				auto message = device_.make_message(said.size());
				std::vector<std::uint8_t> bytes(said.size());
				std::memcpy(bytes.data(), said.data(), said.size());
				if (opened_ && script_.forges && !ew::parse(next) && bytes.size() > 500)
					bytes[400] ^= 1;
				if (!message || !message.append_bytes(bytes) ||
				    device_.send(message) != ::wire::SendResult::Sent)
					qFatal("The device could not send a frame");
				server_->sent();
				continue;
			}
			if (!device_.has_packet())
				return;
			const auto packet = device_.pop_packet();
			const auto body = bodyOf(packet);
			if (server_->receiveFrame(body).status != tcp::Status::Ready)
				continue;
			busyUntil_ = now + server_->done.takesMs.exchange(0);
			if (plays_ && script_.worksMs) {
				Frame frame{true, false, 0, 0, 0, body};
				if (const auto parsed = ew::parse(body)) {
					frame.operation = unsigned(parsed.header.operation);
					frame.number = parsed.header.requestId;
					frame.probe = parsed.header.endpoint == noField;
				}
				busyUntil_ = now + script_.worksMs(frame);
			}
		}
	}

	bool answer(std::span<const std::uint8_t> encoded)
	{
		QByteArray bytes(reinterpret_cast<const char*>(encoded.data()), qsizetype(encoded.size()));
		if (telemetry::protocol::encoded::subscribe::isPush(leaving_)) {
			++seen_.pushes;
			toComputer_ += script_.damagesPushes ? changed(std::move(bytes), Fate::Passes) : bytes;
			return true;
		}
		toComputer_ += changed(std::move(bytes), fateOf(describe(leaving_, false)));
		return true;
	}

	static std::span<const std::uint8_t> view(const QByteArray& bytes)
	{
		return {reinterpret_cast<const std::uint8_t*>(bytes.constData()),
		        std::size_t(bytes.size())};
	}

	static Input bodyOf(const Endpoint::Packet& packet)
	{
		return {reinterpret_cast<const std::byte*>(packet.data().data()), packet.data().size()};
	}

	const qint32 baud_;
	mutable QMutex mutex_;
	std::unique_ptr<Device> server_ = makeDevice();
	Endpoint device_, tap_;
	QByteArray toComputer_;
	Input leaving_;
	Script script_;
	std::mt19937_64 random_;
	bool plays_ = false;
	// Since a value was asked for, and not only the files by which the device is found out.
	bool opened_ = false;
	Seen seen_;
	QElapsedTimer clock_;
	qint64 busyUntil_ = 0;
};
} // namespace

std::unique_ptr<Line> makeSerialLine(qint32 baud)
{
	return std::make_unique<SerialLine>(baud);
}
} // namespace lost_answers
