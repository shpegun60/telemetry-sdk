// The runs against a board that is not there: the loop, the Model and the meters of an image of
// examples/nucleo_h7s3l8/measure in a thread of this program, behind a line that takes its time.
// Its cycles are this computer's nanoseconds, so its meters say that they work and nothing of a
// processor. Built once for each of the two images. MIT.
#include "main.h" // the HAL's few names, made for a computer
#include "measure/Loop.hpp"
#include "Runs.hpp"

#include <bench/SerialLine.hpp>
#include <integration/qt/SerialPort.hpp>
#include <QtCore/QCoreApplication>
#include <QtCore/QDeadlineTimer>
#include <QtCore/QElapsedTimer>
#include <QtCore/QMutex>
#include <QtCore/QSemaphore>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtCore/QWaitCondition>
#include <cstdio>
#include <optional>

namespace {
namespace qt = telemetry::integration::qt;
using serial_bench::SerialEnd;
using serial_bench::SerialLine;
using Link = cobs::Endpoint<wire::Pool<4, 1>, telemetry::integration::serial::FrameFormat>;
const QString simulated = QStringLiteral("SIM");

// The line between the two, another one after each change of the rate.
class Between {
public:
	std::shared_ptr<SerialLine> change(int baud)
	{
		const QMutexLocker locker(&mutex_);
		baud_ = baud;
		line_ = std::make_shared<SerialLine>(baud);
		changed_.wakeAll();
		return line_;
	}

	// What a port at this rate is on: the board's line, or one where nobody is when the board
	// does not come to that rate. A real port would hear it whenever it does.
	std::shared_ptr<SerialLine> at(int baud)
	{
		const QMutexLocker locker(&mutex_);
		QDeadlineTimer limit(1000);
		while (baud != baud_)
			if (!changed_.wait(&mutex_, limit))
				return std::make_shared<SerialLine>(baud);
		return line_;
	}

private:
	QMutex mutex_;
	QWaitCondition changed_;
	std::shared_ptr<SerialLine> line_;
	int baud_ = 0;
};

Between between;

struct Clock {
	QElapsedTimer since;

	std::uint32_t now() const noexcept
	{
		return static_cast<std::uint32_t>(since.nsecsElapsed() * 6 / 10);
	}

	std::uint32_t hz() const noexcept
	{
		return SystemCoreClock;
	}
};

// As the UART's driver in the firmware.
struct Uart {
	std::optional<SerialEnd> end;

	bool tx_busy() const noexcept
	{
		return end->bytesToWrite() > 0;
	}

	bool send(std::span<const std::uint8_t> bytes) noexcept
	{
		const auto size = qint64(bytes.size());
		return end->write(reinterpret_cast<const char*>(bytes.data()), size) == size;
	}

	// Whatever came is handed over at once.
	static std::uint16_t rx_progress() noexcept
	{
		return 0;
	}

	bool setBaudRate(std::uint32_t baud) noexcept
	{
		end.emplace(between.change(int(baud)), SerialLine::Device);
		return true;
	}
};

// main.cpp of the image.
class Board final : public QThread {
public:
	void run() override
	{
		Uart uart;
		(void)uart.setBaudRate(115200);
		Clock clock;
		clock.since.start();
		auto link = std::make_unique<Link>();
		auto loop = std::make_unique<measure::Loop<Uart, Link, Clock>>(uart, *link, clock);
		const bool bound =
		    bool(link->bind(tiny::bind<&Uart::send>(uart), tiny::bind<&Uart::tx_busy>(uart)));
		const std::array<std::uint32_t, 3> number{0x53494d31, 0x4d454153, 1};
		if (!bound || !nucleo_demo::identify(std::as_bytes(std::span(number))))
			qFatal("The simulated board did not begin");
		nucleo_demo::begin();
		ready.release();
		QTimer turn;
		turn.setTimerType(Qt::PreciseTimer);
		connect(&turn, &QTimer::timeout, &turn, [&] {
			fake::tick = static_cast<std::uint32_t>(clock.since.elapsed());
			if (const auto bytes = uart.end->readAll(); !bytes.isEmpty()) {
				loop->bytes({reinterpret_cast<const std::uint8_t*>(bytes.constData()),
				             std::size_t(bytes.size())});
				loop->silent();
			}
			for (int i = 0; i < 4; ++i) {
				link->poll(fake::tick);
				if (loop->pass(fake::tick) == nucleo_demo::Action::Capacity)
					qFatal("The simulated board has no room for its own frame");
			}
		});
		turn.start(1);
		(void)exec();
	}

	QSemaphore ready;
};

class Port final : public qt::SerialPort {
public:
	qt::SerialProblem open(const QString& name, qint32 baud) override
	{
		if (name != simulated)
			return {qt::SerialFault::Absent, {}};
		const auto line = between.at(baud);
		line->clear();
		end_ = std::make_unique<SerialEnd>(line, SerialLine::Client);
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
		return simulated;
	}

private:
	std::unique_ptr<SerialEnd> end_;
};
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	qt::SerialComputer::replace(
	    {[] {
		     return QList<qt::SerialPorts::Port>{
		         {simulated, QStringLiteral("A board in this program"), true}};
	     },
	     [] {
		     return std::make_unique<Port>();
	     }});
	Board board;
	board.start();
	board.ready.acquire();
	wire_cost::RunsOptions options;
	options.port = simulated;
	options.seconds = argc > 1 ? QString::fromLocal8Bit(argv[1]).toDouble() : 1;
	if (argc > 2) {
		options.bauds.clear();
		for (const auto& rate : QString::fromLocal8Bit(argv[2]).split(QLatin1Char(',')))
			options.bauds.push_back(rate.toInt());
	}
	const int result = wire_cost::measureRuns(options);
	board.quit();
	board.wait();
	return result;
}
