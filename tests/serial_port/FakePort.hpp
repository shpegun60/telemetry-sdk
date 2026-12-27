// Serial ports that are not there, with the drivers one meets: slow to open or to
// close, stuck until they are let go, and one that ends the thread it is on. What
// is behind an open one says nothing, or talks all the time. No port of the
// computer is opened. MIT.
#ifndef TELEMETRY_TESTS_SERIAL_PORT_FAKE_PORT_HPP
#define TELEMETRY_TESTS_SERIAL_PORT_FAKE_PORT_HPP
#pragma once

#include <integration/qt/SerialPort.hpp>
#include <QtCore/QMutex>
#include <QtCore/QSet>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtCore/QWaitCondition>
#include <atomic>
#include <cstring>

namespace fake {
namespace qt = telemetry::integration::qt;

struct Driver {
	int openMs = 0, closeMs = 0;
	bool stuck = false; // open() does not come back before letGo()
	bool talks = false;
	int endsThreadAfterMs = -1; // 0: while it opens
	int gone = 0;               // says this many times that its device went away
};

// Every port there is. Threads that a driver holds use it to the very end.
struct Ports {
	QMutex mutex;
	QWaitCondition go;
	QSet<QString> open;
	bool released = false;
	std::atomic<int> made{0}, alive{0}, opened{0};
	std::atomic<qint64> written{0}; // by whoever has a port open

	static Ports& all()
	{
		static auto& ports = *new Ports;
		return ports;
	}

	void letGo()
	{
		const QMutexLocker locker(&mutex);
		released = true;
		go.wakeAll();
	}
};

class Device final : public QIODevice {
public:
	explicit Device(bool talks)
	{
		QIODevice::open(QIODevice::ReadWrite | QIODevice::Unbuffered);
		QObject::connect(&beat_, &QTimer::timeout, this, [this, talks] {
			if (const auto gone = std::exchange(unsent_, 0); gone != 0)
				Q_EMIT bytesWritten(gone);
			if (talks) {
				in_ += "adc: 3 channels\r\n";
				Q_EMIT readyRead();
			}
		});
		beat_.start(1);
	}

	bool isSequential() const override
	{
		return true;
	}

	qint64 bytesAvailable() const override
	{
		return in_.size() + QIODevice::bytesAvailable();
	}

private:
	qint64 readData(char* data, qint64 size) override
	{
		const auto count = std::min<qint64>(size, in_.size());
		std::memcpy(data, in_.constData(), std::size_t(count));
		in_.remove(0, count);
		return count;
	}

	qint64 writeData(const char*, qint64 size) override
	{
		unsent_ += size;
		Ports::all().written += size;
		return size;
	}

	QByteArray in_;
	qint64 unsent_ = 0;
	QTimer beat_;
};

class Port final : public qt::SerialPort {
public:
	explicit Port(const Driver& driver) : driver_(driver)
	{
		++Ports::all().made;
		++Ports::all().alive;
	}

	~Port() override
	{
		close();
		--Ports::all().alive;
	}

	qt::SerialProblem open(const QString& name, qint32) override
	{
		auto& ports = Ports::all();
		QThread::msleep(static_cast<unsigned long>(driver_.openMs));
		const QMutexLocker locker(&ports.mutex);
		while (driver_.stuck && !ports.released)
			(void)ports.go.wait(&ports.mutex);
		if (ports.open.contains(name))
			return {qt::SerialFault::Taken, {}};
		ports.open.insert(name);
		++ports.opened;
		name_ = name;
		device_ = std::make_unique<Device>(driver_.talks);
		if (driver_.endsThreadAfterMs == 0)
			QThread::currentThread()->quit();
		else if (driver_.endsThreadAfterMs > 0)
			QTimer::singleShot(driver_.endsThreadAfterMs, this, [] {
				QThread::currentThread()->quit();
			});
		if (driver_.gone > 0)
			QTimer::singleShot(5, this, [this] {
				for (int i = 0; i < driver_.gone; ++i)
					Q_EMIT failed({qt::SerialFault::Gone, {}});
			});
		return {};
	}

	void close() override
	{
		if (!device_)
			return;
		QThread::msleep(static_cast<unsigned long>(driver_.closeMs));
		device_.reset();
		const QMutexLocker locker(&Ports::all().mutex);
		Ports::all().open.remove(name_);
	}

	QIODevice& device() override
	{
		return *device_;
	}

	QString identity() const override
	{
		return name_;
	}

private:
	const Driver driver_;
	QString name_;
	std::unique_ptr<Device> device_;
};
} // namespace fake
#endif
