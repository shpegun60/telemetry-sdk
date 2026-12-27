/*
 * @file SerialPorts.cpp
 * @brief The thread of each look for the serial ports, and what comes of it.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#include <integration/qt/SerialPorts.hpp>
#include "SerialPort.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QDeadlineTimer>
#include <QtCore/QMutex>
#include <QtCore/QPointer>
#include <QtCore/QThread>
#include <QtCore/QWaitCondition>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <functional>
#include <tuple>
#include <utility>
#include <vector>

namespace telemetry::integration::qt {
namespace {
using Ports = QList<SerialPorts::Port>;

// COM9 before COM10. Not QCollator: its numeric order is not in every build of Qt.
auto order(const SerialPorts::Port& port)
{
	auto letters = port.name.size();
	while (letters > 0 && port.name.at(letters - 1).isDigit())
		--letters;
	return std::tuple(!port.usb, port.name.first(letters), port.name.sliced(letters).toULongLong(),
	                  port.name);
}

// Who asked, for the threads that look for it. Emptied when it goes, so an
// answer that comes later finds nobody.
struct Asker {
	QMutex mutex;
	QObject* who;
	std::function<void(quint64, Ports)> take;
	// The newest answer, for a caller that waits for it.
	QWaitCondition came;
	quint64 newest = 0;
	Ports found;
};

// One look. Nobody waits for it but the application's end, and that no longer
// than a driver that answers needs: it would run on while the program is taken
// apart.
class LookThread final : public QThread {
public:
	LookThread(std::shared_ptr<Asker> asker, quint64 number, std::function<Ports()> list)
	    : asker_(std::move(asker)), number_(number), list_(std::move(list))
	{
		setObjectName(QStringLiteral("Serial port list"));
		QObject::connect(
		    this, &QThread::finished, this,
		    [this] {
			    const QMutexLocker locker(&all().mutex);
			    if (!left_)
				    deleteLater();
		    },
		    Qt::DirectConnection);
		auto& looks = all();
		const QMutexLocker locker(&looks.mutex);
		looks.threads.push_back(this);
		// Qt forgets such a routine once it has run: another application needs it again.
		if (!looks.endKnown.exchange(true))
			qAddPostRoutine(&LookThread::atApplicationEnd);
		// std::exit() leaves the application object alone.
		if (!std::exchange(looks.exitKnown, true))
			(void)std::atexit(&LookThread::atExit);
	}

	~LookThread() override
	{
		auto& looks = all();
		const QMutexLocker locker(&looks.mutex);
		std::erase(looks.threads, this);
		// This code may be in a library that is unloaded next: Qt keeps nothing of it.
		if (looks.threads.empty() && looks.endKnown.exchange(false))
			qRemovePostRoutine(&LookThread::atApplicationEnd);
	}

private:
	static constexpr int endMs = 100;

	struct Looks {
		QMutex mutex;
		std::vector<LookThread*> threads;
		std::atomic<bool> endKnown = false; // to Qt, while there is a thread
		bool exitKnown = false;
	};

	// Never destroyed: a look that a driver holds outlives everything else.
	static Looks& all()
	{
		static auto& looks = *new Looks;
		return looks;
	}

	void run() override
	{
		auto found = list_();
		const QMutexLocker ending(&all().mutex);
		const QMutexLocker locker(&asker_->mutex);
		if (number_ > asker_->newest) {
			asker_->newest = number_;
			asker_->found = found;
			asker_->came.wakeAll();
		}
		if (asker_->who && !left_)
			QMetaObject::invokeMethod(
			    asker_->who,
			    [take = asker_->take, number = number_, found = std::move(found)] {
				    take(number, found);
			    },
			    Qt::QueuedConnection);
	}

	// One that is not through when the program goes must not post anything to another
	// thread any more: Windows ends the other threads of a process that goes wherever
	// they are, and Qt then waits for ever for a lock that one of them held.
	static void leaveAll()
	{
		const QMutexLocker locker(&all().mutex);
		for (auto* thread : all().threads)
			thread->left_ = true;
	}

	// After the application's end there is nothing left to do. In a DLL there must not
	// be: Windows has ended the threads by then, one of them maybe with the lock.
	static void atExit()
	{
		if (all().endKnown)
			leaveAll();
	}

	static void atApplicationEnd()
	{
		const QDeadlineTimer limit(endMs);
		std::vector<LookThread*> mine;
		{
			const QMutexLocker locker(&all().mutex);
			all().endKnown = false;
			std::ranges::copy_if(all().threads, std::back_inserter(mine), [](const auto* thread) {
				return thread->thread() == QThread::currentThread();
			});
		}
		for (auto* thread : mine)
			if (thread->wait(limit))
				delete thread;
		leaveAll();
	}

	const std::shared_ptr<Asker> asker_;
	const quint64 number_;
	const std::function<Ports()> list_;
	bool left_ = false; // under the lock of all(): the program goes before it
};
} // namespace

struct SerialPorts::Impl {
	// How long a look is waited for before the next one is let in. Each one left
	// without an answer doubles it, so they do not pile up behind a driver.
	static constexpr qint64 firstPatienceMs = 5000;

	SerialPorts& owner;
	const std::shared_ptr<Asker> asker = std::make_shared<Asker>();
	Ports ports;
	bool known = false;
	quint64 asked = 0, answered = 0; // the last look, and the newest with an answer
	qint64 patienceMs = firstPatienceMs;
	QDeadlineTimer patience;

	explicit Impl(SerialPorts& ports) : owner(ports)
	{
		asker->who = &owner;
		asker->take = [this](quint64 number, Ports found) {
			take(number, std::move(found));
		};
	}

	void look(int waitMs)
	{
		const QDeadlineTimer limit(waitMs);
		// One on its way began before this call: it may not know what is there now.
		if (waitMs > 0 && asked != answered) {
			// Whoever is told of its answer may delete the list.
			const QPointer<SerialPorts> list(&owner);
			hear(limit);
			if (!list)
				return;
		}
		begin();
		if (waitMs > 0)
			hear(limit);
	}

	// Takes the answer of the last look here and now, when it comes in time. That it
	// is told of by the loop as well changes nothing then.
	void hear(QDeadlineTimer limit)
	{
		Ports found;
		{
			const QMutexLocker locker(&asker->mutex);
			while (asker->newest < asked)
				if (!asker->came.wait(&asker->mutex, limit))
					return;
			found = asker->found;
		}
		take(asked, std::move(found));
	}

	void begin()
	{
		const bool waiting = asked != answered;
		if (waiting && !patience.hasExpired())
			return;
		patienceMs = waiting ? 2 * patienceMs : firstPatienceMs;
		patience.setRemainingTime(patienceMs);
		(new LookThread(asker, ++asked, SerialComputer::current().list))->start();
	}

	void take(quint64 number, Ports found)
	{
		if (number < answered)
			return;
		answered = number;
		std::ranges::sort(found, {}, order);
		if (std::exchange(known, true) && found == ports)
			return;
		ports = std::move(found);
		Q_EMIT owner.changed();
	}
};

SerialPorts::SerialPorts(QObject* parent) : QObject(parent), d(std::make_unique<Impl>(*this))
{}

SerialPorts::~SerialPorts()
{
	const QMutexLocker locker(&d->asker->mutex);
	d->asker->who = nullptr;
}

void SerialPorts::look(int waitMs)
{
	d->look(waitMs);
}

QList<SerialPorts::Port> SerialPorts::ports() const
{
	return d->ports;
}

QString SerialPorts::portName(const QString& typed)
{
	return serialPortName(typed);
}
} // namespace telemetry::integration::qt
