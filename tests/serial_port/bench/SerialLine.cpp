// The line's bytes and their pace. MIT.
#include "SerialLine.hpp"
#include <algorithm>
#include <cstring>

namespace serial_bench {
void SerialLine::write(End from, const QByteArray& bytes)
{
	const QMutexLocker locker(&mutex_);
	auto& way = ways_[from];
	const auto start = std::max(clock_.nsecsElapsed(), way.freeNs);
	way.freeNs = start + bytes.size() * byteNs_;
	way.carried += quint64(bytes.size());
	way.chunks.push_back({start, bytes});
}

QByteArray SerialLine::read(End at)
{
	const QMutexLocker locker(&mutex_);
	auto& way = ways_[at == Client ? Device : Client];
	const auto now = clock_.nsecsElapsed();
	QByteArray arrived;
	while (!way.chunks.empty()) {
		auto& chunk = way.chunks.front();
		const auto until =
		    std::clamp<qint64>((now - chunk.startNs) / byteNs_, 0, chunk.bytes.size());
		if (until > chunk.taken)
			arrived += chunk.bytes.mid(chunk.taken, until - chunk.taken);
		chunk.taken = std::max<qsizetype>(chunk.taken, until);
		if (chunk.taken < chunk.bytes.size())
			break;
		way.chunks.pop_front();
	}
	if (noise_)
		for (auto& byte : arrived)
			byte = char(byte * 167 + 13);
	return arrived;
}

qint64 SerialLine::underWay(End from)
{
	const QMutexLocker locker(&mutex_);
	const auto left = ways_[from].freeNs - clock_.nsecsElapsed();
	return left <= 0 ? 0 : (left + byteNs_ - 1) / byteNs_;
}

quint64 SerialLine::carried(End from)
{
	const QMutexLocker locker(&mutex_);
	return ways_[from].carried;
}

void SerialLine::clear()
{
	const QMutexLocker locker(&mutex_);
	for (auto& way : ways_) {
		way.chunks.clear();
		way.freeNs = 0;
	}
}

void SerialLine::setNoise(bool noise)
{
	const QMutexLocker locker(&mutex_);
	noise_ = noise;
}

SerialEnd::SerialEnd(std::shared_ptr<SerialLine> line, SerialLine::End end, QObject* parent)
    : QIODevice(parent), line_(std::move(line)), end_(end), poll_(this)
{
	QIODevice::open(QIODevice::ReadWrite | QIODevice::Unbuffered);
	poll_.setTimerType(Qt::PreciseTimer);
	connect(&poll_, &QTimer::timeout, this, &SerialEnd::poll);
	poll_.start(1);
}

qint64 SerialEnd::readData(char* data, qint64 size)
{
	const auto count = std::min<qint64>(size, in_.size());
	std::memcpy(data, in_.constData(), std::size_t(count));
	in_.remove(0, count);
	return count;
}

qint64 SerialEnd::writeData(const char* data, qint64 size)
{
	line_->write(end_, QByteArray(data, size));
	unsent_ += size;
	return size;
}

void SerialEnd::poll()
{
	if (unsent_ > 0) {
		const auto left = std::min(unsent_, line_->underWay(end_));
		if (const auto gone = unsent_ - left; gone > 0) {
			unsent_ = left;
			Q_EMIT bytesWritten(gone);
		}
	}
	if (const auto arrived = line_->read(end_); !arrived.isEmpty()) {
		in_ += arrived;
		Q_EMIT readyRead();
	}
}
} // namespace serial_bench
