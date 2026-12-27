// A serial line inside this process: two ends, each byte as long on the way as
// the baud rate says, so a check meets the pace of a real line and no port of
// the computer is touched. MIT.
#ifndef TELEMETRY_TESTS_SERIAL_BENCH_LINE_HPP
#define TELEMETRY_TESTS_SERIAL_BENCH_LINE_HPP
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QElapsedTimer>
#include <QtCore/QIODevice>
#include <QtCore/QMutex>
#include <QtCore/QTimer>
#include <array>
#include <deque>
#include <functional>
#include <memory>

namespace serial_bench {
class SerialLine {
public:
	enum End {
		Client,
		Device
	};

	// 8N1: ten bits a byte.
	explicit SerialLine(int baud) : byteNs_(10'000'000'000LL / baud)
	{
		clock_.start();
	}

	void write(End from, const QByteArray& bytes);
	// What has arrived at this end by now.
	QByteArray read(End at);
	// Of what this end wrote, the bytes still on the way.
	qint64 underWay(End from);
	quint64 carried(End from);
	// Everything on the way is lost: the port closed, or the cable came out.
	void clear();
	// The two ends run at different rates: every byte arrives as another one.
	void setNoise(bool noise);

private:
	struct Chunk {
		qint64 startNs;
		QByteArray bytes;
		qsizetype taken = 0;
	};

	struct Way {
		std::deque<Chunk> chunks;
		qint64 freeNs = 0;
		quint64 carried = 0;
	};

	qint64 waiting(const Way& way) const;

	QMutex mutex_;
	QElapsedTimer clock_;
	const qint64 byteNs_;
	std::array<Way, 2> ways_;
	bool noise_ = false;
};

// One end as a QIODevice of the thread that made it; polled each millisecond.
// Its writes take effect at once, and are told written when they have gone.
class SerialEnd final : public QIODevice {
public:
	SerialEnd(std::shared_ptr<SerialLine> line, SerialLine::End end, QObject* parent = nullptr);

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
		return unsent_;
	}

protected:
	qint64 readData(char* data, qint64 size) override;
	qint64 writeData(const char* data, qint64 size) override;

private:
	void poll();
	std::shared_ptr<SerialLine> line_;
	const SerialLine::End end_;
	QByteArray in_;
	qint64 unsent_ = 0;
	QTimer poll_;
};
} // namespace serial_bench
#endif
