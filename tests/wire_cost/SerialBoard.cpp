// A serial line that is not there: the SDK's SerialTransport over a port of this
// program, at whose other end a DeviceServer stands behind a COBS endpoint, as it
// does in a board's firmware. The port lives on the transport's thread of it, and
// the device answers there. MIT.
#include "Tap.hpp"

#include <cobs/Cobs.h>
#include <integration/qt/SerialLink.hpp>
#include <integration/qt/SerialTransport.hpp>
#include <integration/serial/Profile.hpp>
#include <QtCore/QMutex>
#include <algorithm>
#include <cstring>

namespace wire_cost {
namespace qt = telemetry::integration::qt;

Damage::Damage(double likelihood, std::uint64_t seed) noexcept
    : random_(seed), limit_(std::uint64_t(likelihood * 18446744073709551616.0))
{}

unsigned Damage::apply(std::span<std::byte> bytes) noexcept
{
	unsigned damaged = 0;
	for (auto& byte : bytes) {
		if (random_() >= limit_)
			continue;
		byte ^= std::byte(1 + random_() % 255);
		++damaged;
	}
	return damaged;
}

namespace {
class InMemory final : public SerialBoard {
	using Endpoint =
	    cobs::Endpoint<::wire::Pool<4, 1>, telemetry::integration::serial::FrameFormat>;

public:
	explicit InMemory(std::unique_ptr<Device> device) : tap_(std::move(device))
	{
		const bool bound = bool(endpoint_.bind(
		    [this](std::span<const std::uint8_t> frame) noexcept {
			    return put(frame);
		    },
		    []() noexcept {
			    return false;
		    }));
		if (!bound)
			qFatal("The board could not bind its endpoint");
	}

	std::unique_ptr<qt::SessionTransport> transport() override
	{
		auto made = std::make_unique<qt::SerialTransport>();
		made->setTarget(QStringLiteral("WIRE"), 115200);
		qt::SerialSeam::link(*made).setPorts([this] {
			return std::make_unique<Port>(*this);
		});
		return made;
	}

	void pass(std::uint32_t milliseconds) override
	{
		const QMutexLocker locker(&mutex_);
		if (!end_) {
			tap_.pass(milliseconds);
			return;
		}
		// Behind what the computer has written already, and before what it writes next.
		QMetaObject::invokeMethod(
		    end_,
		    [this, end = end_, milliseconds] {
			    {
				    const QMutexLocker inside(&mutex_);
				    if (tap_.takesTime())
					    passWhole(milliseconds);
				    else
					    tap_.pass(milliseconds);
				    turn();
			    }
			    end->tell(0);
		    },
		    Qt::QueuedConnection);
	}

	void passWithTheLine(double baud, double exchangeMs) override
	{
		const QMutexLocker locker(&mutex_);
		tap_.passWithTheLine(baud, exchangeMs);
	}

	double lineMs() const override
	{
		const QMutexLocker locker(&mutex_);
		return tap_.lineMs();
	}

	Count count() const override
	{
		const QMutexLocker locker(&mutex_);
		return tap_.count();
	}

	std::vector<Exchange> exchanges() override
	{
		const QMutexLocker locker(&mutex_);
		return tap_.exchanges();
	}

	std::size_t descriptorBytes() const override
	{
		return tap_.device().descriptorBytes();
	}

	void setDamage(std::optional<Damage> toDevice, std::optional<Damage> fromDevice) override
	{
		const QMutexLocker locker(&mutex_);
		toDevice_ = std::move(toDevice);
		fromDevice_ = std::move(fromDevice);
	}

	unsigned damagedToDevice() const override
	{
		const QMutexLocker locker(&mutex_);
		return damagedTo_;
	}

	unsigned damagedFromDevice() const override
	{
		const QMutexLocker locker(&mutex_);
		return damagedFrom_;
	}

	void damageNextReply() override
	{
		const QMutexLocker locker(&mutex_);
		damageReply_ = true;
	}

private:
	// What the port's thread reads and writes.
	class End final : public QIODevice {
	public:
		explicit End(InMemory& board) : board_(board)
		{
			QIODevice::open(QIODevice::ReadWrite | QIODevice::Unbuffered);
			const QMutexLocker locker(&board_.mutex_);
			board_.end_ = this;
			board_.toComputer_.clear();
		}

		~End() override
		{
			const QMutexLocker locker(&board_.mutex_);
			board_.end_ = nullptr;
		}

		bool isSequential() const override
		{
			return true;
		}

		qint64 bytesAvailable() const override
		{
			const QMutexLocker locker(&board_.mutex_);
			return board_.toComputer_.size() + QIODevice::bytesAvailable();
		}

		// In a turn of its own, as a driver reports.
		void tell(qint64 written)
		{
			QMetaObject::invokeMethod(
			    this,
			    [this, written] {
				    if (written != 0)
					    Q_EMIT bytesWritten(written);
				    if (bytesAvailable() > 0)
					    Q_EMIT readyRead();
			    },
			    Qt::QueuedConnection);
		}

	private:
		qint64 readData(char* data, qint64 size) override
		{
			const QMutexLocker locker(&board_.mutex_);
			auto& waiting = board_.toComputer_;
			const auto count = std::min<qint64>(size, waiting.size());
			std::memcpy(data, waiting.constData(), std::size_t(count));
			waiting.remove(0, count);
			return count;
		}

		qint64 writeData(const char* data, qint64 size) override
		{
			{
				const QMutexLocker locker(&board_.mutex_);
				board_.take(QByteArray(data, size));
			}
			tell(size);
			return size;
		}

		InMemory& board_;
	};

	class Port final : public qt::SerialPort {
	public:
		explicit Port(InMemory& board) : board_(board)
		{}

		qt::SerialProblem open(const QString&, qint32) override
		{
			end_ = std::make_unique<End>(board_);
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
			return QStringLiteral("WIRE");
		}

	private:
		InMemory& board_;
		std::unique_ptr<End> end_;
	};

	// Under the mutex, as all below.
	// From when the computer had its last reply.
	void passWhole(double milliseconds)
	{
		const auto until = std::max(tap_.clockMs(), tap_.lineMs()) + milliseconds;
		while (tap_.clockMs() < until) {
			tap_.pass(std::min(1.0, until - tap_.clockMs()));
			turn();
		}
		tap_.idled();
	}

	void take(QByteArray bytes)
	{
		// While a request is on its way the device pushes what falls due.
		const auto arrival = tap_.arrivalMs(std::size_t(bytes.size()));
		while (tap_.clockMs() < arrival) {
			tap_.pass(std::min(1.0, arrival - tap_.clockMs()));
			turn();
		}
		tap_.arrived(std::size_t(bytes.size()));
		if (toDevice_)
			damagedTo_ += toDevice_->apply(writable(bytes));
		endpoint_.consume(
		    {reinterpret_cast<const std::uint8_t*>(bytes.constData()), std::size_t(bytes.size())});
		turn();
	}

	// As lib/integration/tcp/README.md shows the loop: it asks all the time, and says
	// whether the transmitter is free.
	void turn()
	{
		for (;;) {
			endpoint_.poll(tap_.now());
			if (const auto next = tap_.device().outgoing(tap_.now(), tap_.free()); !next.empty()) {
				auto message = endpoint_.make_message(next.size());
				if (!message ||
				    !message.append_bytes(
				        {reinterpret_cast<const std::uint8_t*>(next.data()), next.size()}) ||
				    endpoint_.send(message) != ::wire::SendResult::Sent)
					qFatal("The board could not send a frame of %zu bytes", next.size());
				tap_.device().sent();
				continue;
			}
			if (tap_.answering()) { // behind a push that is still going out
				tap_.pass(1);
				continue;
			}
			if (!endpoint_.has_packet())
				return;
			const auto packet = endpoint_.pop_packet();
			const Input request{reinterpret_cast<const std::byte*>(packet.data().data()),
			                    packet.data().size()};
			if (tap_.device().receiveFrame(request).status == tcp::Status::Ready)
				tap_.asked(request);
		}
	}

	bool put(std::span<const std::uint8_t> frame)
	{
		QByteArray bytes(reinterpret_cast<const char*>(frame.data()), qsizetype(frame.size()));
		const bool reply = tap_.answering();
		tap_.sent(frame.size());
		if (fromDevice_)
			damagedFrom_ += fromDevice_->apply(writable(bytes));
		if (reply && std::exchange(damageReply_, false)) {
			// Never a zero, which would end the frame there.
			auto& byte = bytes[bytes.size() / 2];
			byte = byte == 1 ? 2 : 1;
		}
		toComputer_ += bytes;
		return true;
	}

	static std::span<std::byte> writable(QByteArray& bytes)
	{
		return {reinterpret_cast<std::byte*>(bytes.data()), std::size_t(bytes.size())};
	}

	mutable QMutex mutex_;
	Tap tap_;
	Endpoint endpoint_;
	End* end_ = nullptr;
	QByteArray toComputer_;
	std::optional<Damage> toDevice_, fromDevice_;
	unsigned damagedTo_ = 0, damagedFrom_ = 0;
	bool damageReply_ = false;
};
} // namespace

std::unique_ptr<SerialBoard> makeSerialBoard(std::unique_ptr<Device> device)
{
	return std::make_unique<InMemory>(std::move(device));
}
} // namespace wire_cost
