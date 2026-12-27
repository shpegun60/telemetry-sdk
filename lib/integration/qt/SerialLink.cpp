/*
 * @file SerialLink.cpp
 * @brief The serial port's thread and the owner's side of it.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#include "SerialLink.hpp"
#include "SerialWords.hpp"
#include "../serial/Profile.hpp"
#include <integration/qt/DeviceTransport.hpp>
#include <QtCore/QCoreApplication>
#include <QtCore/QDeadlineTimer>
#include <QtCore/QMutex>
#include <QtCore/QThread>
#include <QtCore/QWaitCondition>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <utility>
#include <vector>

namespace telemetry::integration::qt {
// What a link and the thread of its port share. Either may go first, so each
// speaks to the other only through here, while the other is still there.
class SerialLine final : public std::enable_shared_from_this<SerialLine> {
public:
	explicit SerialLine(SerialLink* link) : link_(link)
	{}

	// The link has closed the port, or is going: nothing reaches it any more.
	void leave()
	{
		const QMutexLocker locker(&mutex_);
		link_ = nullptr;
	}

	bool wanted() const
	{
		const QMutexLocker locker(&mutex_);
		return link_ != nullptr;
	}

	// The thread's: runs what on the link's thread, unless the link has left by then.
	template<class What>
	void tell(What&& what)
	{
		const QMutexLocker locker(&mutex_);
		if (!link_)
			return;
		QMetaObject::invokeMethod(
		    link_,
		    [link = link_, self = shared_from_this(), what = std::forward<What>(what)] {
			    if (link->line_ == self)
				    what(*link);
		    },
		    Qt::QueuedConnection);
	}

	// The thread's: from here on, or no longer, it writes what it is given.
	void serve(QObject* here, SerialPort* port)
	{
		const QMutexLocker locker(&mutex_);
		here_ = here;
		port_ = port;
	}

	// The link's: nothing happens when the thread has ended.
	void write(QByteArray bytes)
	{
		const QMutexLocker locker(&mutex_);
		if (!here_)
			return;
		QMetaObject::invokeMethod(
		    here_,
		    [port = port_, bytes = std::move(bytes), self = shared_from_this()] {
			    if (!self->wanted() || port->device().write(bytes) == bytes.size())
				    return;
			    self->tell(
			        [problem = SerialProblem{SerialFault::Stopped, port->device().errorString()}](
			            SerialLink& link) {
				        link.lose(problem);
			        });
		    },
		    Qt::QueuedConnection);
	}

private:
	mutable QMutex mutex_;
	SerialLink* link_;
	QObject* here_ = nullptr;
	SerialPort* port_ = nullptr;
};

namespace {
// Every port's thread there is. It outlives them all, one that a driver holds
// for ever too, so it is never destroyed.
class SerialThreads final {
public:
	static SerialThreads& all()
	{
		static auto& threads = *new SerialThreads;
		return threads;
	}

	void add(SerialThread* thread);
	void remove(SerialThread* thread);
	// Waits until nobody is letting this thread's port go. False when the port
	// is not wanted any more.
	bool take(SerialThread* thread);
	void opened(SerialThread* thread);
	void done(SerialThread* thread);
	// The thread is at its very end: its owner's loop is asked to delete it.
	void over(SerialThread* thread);
	// Waits until this thread's port is let go, if it is open. One that its driver
	// is still opening is not waited for: that may take for ever.
	void waitUntilLetGo(const SerialThread* thread, QDeadlineTimer limit);
	bool waitUntilClosed(int milliseconds);

private:
	// How long the application's end waits for the ports.
	static constexpr int endMs = 500;
	static void atApplicationEnd();
	// However the program ends: no port is used any more, and no thread posts
	// anything to another.
	void leaveAll();
	// Whether a port is being let go; with a driver still opening one, too, or not.
	bool anyClosing(bool opening) const;
	bool waitFor(QDeadlineTimer limit, bool opening);

	QMutex mutex_;
	QWaitCondition freed_;
	std::vector<SerialThread*> threads_;
	std::atomic<bool> endKnown_ = false; // to Qt, while there is a thread
	bool exitKnown_ = false;
};
} // namespace

// One port, from its opening to its end.
class SerialThread final : public QThread {
public:
	SerialThread(std::shared_ptr<SerialLine> line, SerialLink::Make make, const QString& name,
	             qint32 baud)
	    : line(std::move(line)), path(serialPortPath(name)), make_(std::move(make)), name_(name),
	      baud_(baud)
	{
		setObjectName(QStringLiteral("Serial port"));
		QObject::connect(
		    this, &QThread::finished, this,
		    [this] {
			    SerialThreads::all().over(this);
		    },
		    Qt::DirectConnection);
		SerialThreads::all().add(this);
	}

	~SerialThread() override
	{
		SerialThreads::all().remove(this);
	}

	const std::shared_ptr<SerialLine> line;
	const QString path;
	// The registry's, under its lock: the port is this thread's, its driver is
	// opening it, the thread has no more to do, and the application has ended
	// before it.
	bool holds = false, opening = false, done = false, left = false;

private:
	void run() override
	{
		if (SerialThreads::all().take(this)) {
			const auto port = make_();
			const auto problem = port->open(name_, baud_);
			SerialThreads::all().opened(this);
			if (problem.fault != SerialFault::None)
				lose(problem);
			else if (line->wanted())
				serve(*port);
			port->close();
		}
		SerialThreads::all().done(this);
	}

	void serve(SerialPort& port)
	{
		// Of the bytes being written, the link's own delimiter.
		qint64 own = 1;
		QObject here;
		auto& device = port.device();
		QObject::connect(&port, &SerialPort::failed, &here, [this](const SerialProblem& problem) {
			lose(problem);
		});
		QObject::connect(&device, &QIODevice::bytesWritten, &here, [this, &own](qint64 bytes) {
			const auto ownBytes = std::min(own, bytes);
			own -= ownBytes;
			if (bytes > ownBytes)
				line->tell([count = bytes - ownBytes](SerialLink& link) {
					link.device_.written(count);
				});
		});
		QObject::connect(&device, &QIODevice::readyRead, &here, [this, &device] {
			const auto bytes = device.readAll();
			const auto arrived = steadyNowNs();
			if (!bytes.isEmpty())
				line->tell([bytes, arrived](SerialLink& link) {
					link.device_.receive(bytes, arrived);
				});
		});
		// A delimiter terminates any old partial request at the peer.
		if (device.write("\0", 1) != 1) {
			lose({SerialFault::Stopped, device.errorString()});
			return;
		}
		port.flush();
		line->serve(&here, &port);
		line->tell([identity = port.identity()](SerialLink& link) {
			link.identity_ = identity;
			link.openLimit_.stop();
			link.opening_ = false;
			link.open_ = true;
			Q_EMIT link.opened();
		});
		(void)exec();
		line->serve(nullptr, nullptr);
		// Heard only when it was not the link that ended the thread.
		lose({SerialFault::Stopped, QStringLiteral("nothing reads it any more")});
	}

	void lose(const SerialProblem& problem)
	{
		line->tell([problem](SerialLink& link) {
			link.lose(problem);
		});
	}

	const SerialLink::Make make_;
	const QString name_;
	const qint32 baud_;
};

void SerialThreads::add(SerialThread* thread)
{
	const QMutexLocker locker(&mutex_);
	threads_.push_back(thread);
	// Qt forgets such a routine once it has run: another application needs it again.
	if (!endKnown_.exchange(true))
		qAddPostRoutine(&SerialThreads::atApplicationEnd);
	// std::exit() leaves the application object alone. After the application's end there
	// is nothing left to do. In a DLL there must not be: Windows has ended the threads by
	// then, one of them maybe with the lock.
	if (!std::exchange(exitKnown_, true))
		(void)std::atexit([] {
			if (all().endKnown_)
				all().leaveAll();
		});
}

void SerialThreads::remove(SerialThread* thread)
{
	const QMutexLocker locker(&mutex_);
	std::erase(threads_, thread);
	// This code may be in a library that is unloaded next: Qt keeps nothing of it.
	if (threads_.empty() && endKnown_.exchange(false))
		qRemovePostRoutine(&SerialThreads::atApplicationEnd);
}

bool SerialThreads::take(SerialThread* thread)
{
	const QMutexLocker locker(&mutex_);
	const auto beingLetGo = [&] {
		return std::ranges::any_of(threads_, [&](const SerialThread* other) {
			return other != thread && other->holds && other->path == thread->path &&
			       !other->line->wanted();
		});
	};
	// One that is still in use is not waited for: the system refuses the second.
	while (thread->line->wanted() && beingLetGo())
		(void)freed_.wait(&mutex_, 20);
	return thread->holds = thread->opening = thread->line->wanted();
}

void SerialThreads::opened(SerialThread* thread)
{
	const QMutexLocker locker(&mutex_);
	thread->opening = false;
}

void SerialThreads::done(SerialThread* thread)
{
	const QMutexLocker locker(&mutex_);
	thread->holds = thread->opening = false;
	thread->done = true;
	freed_.wakeAll();
}

void SerialThreads::over(SerialThread* thread)
{
	const QMutexLocker locker(&mutex_);
	if (!thread->left)
		thread->deleteLater();
}

void SerialThreads::waitUntilLetGo(const SerialThread* thread, QDeadlineTimer limit)
{
	const QMutexLocker locker(&mutex_);
	while (thread->holds && !thread->opening)
		if (!freed_.wait(&mutex_, limit))
			return;
}

bool SerialThreads::anyClosing(bool opening) const
{
	return std::ranges::any_of(threads_, [&](const SerialThread* thread) {
		return !thread->done && (opening || !thread->opening) && !thread->line->wanted();
	});
}

bool SerialThreads::waitFor(QDeadlineTimer limit, bool opening)
{
	const QMutexLocker locker(&mutex_);
	while (anyClosing(opening))
		if (!freed_.wait(&mutex_, limit))
			return !anyClosing(opening);
	return true;
}

bool SerialThreads::waitUntilClosed(int milliseconds)
{
	return waitFor(QDeadlineTimer(milliseconds), true);
}

// A driver that comes back while the program goes must find its thread with nothing
// to post to another: Windows ends the other threads of a process that goes wherever
// they are, and Qt then waits for ever for a lock that one of them held.
void SerialThreads::leaveAll()
{
	const QMutexLocker locker(&mutex_);
	for (auto* thread : threads_) {
		thread->line->leave();
		thread->left = true;
		thread->quit();
	}
	freed_.wakeAll();
}

// While the application object goes: no port is used after it, whoever still has
// its transport, and a thread that has ended would find no loop to delete it. A
// driver that is still opening a port is not waited for: there is nothing to
// close yet, and it may never come back.
void SerialThreads::atApplicationEnd()
{
	auto& self = all();
	const QDeadlineTimer limit(endMs);
	{
		const QMutexLocker locker(&self.mutex_);
		self.endKnown_ = false;
	}
	self.leaveAll();
	(void)self.waitFor(limit, false);
	std::vector<SerialThread*> ended;
	{
		const QMutexLocker locker(&self.mutex_);
		std::ranges::copy_if(
		    self.threads_, std::back_inserter(ended), [](const SerialThread* thread) {
			    return thread->done && thread->thread() == QThread::currentThread();
		    });
	}
	for (auto* thread : ended)
		if (thread->wait(limit))
			delete thread;
}

SerialDevice::SerialDevice()
{
	QIODevice::open(QIODevice::ReadWrite | QIODevice::Unbuffered);
}

bool SerialDevice::isSequential() const
{
	return true;
}

qint64 SerialDevice::bytesAvailable() const
{
	return available_ + QIODevice::bytesAvailable();
}

qint64 SerialDevice::bytesToWrite() const
{
	return toWrite_;
}

qint64 SerialDevice::readData(char* data, qint64 size)
{
	qint64 done = 0;
	while (done < size && !pieces_.empty()) {
		auto& piece = pieces_.front();
		const auto count = std::min<qint64>(size - done, piece.bytes.size() - piece.offset);
		std::copy_n(piece.bytes.constData() + piece.offset, count, data + done);
		piece.offset += count;
		done += count;
		lastArrival_ = piece.arrivalNs;
		if (piece.offset == piece.bytes.size())
			pieces_.pop_front();
	}
	available_ -= done;
	return done;
}

qint64 SerialDevice::writeData(const char* data, qint64 size)
{
	const auto count = std::min<qint64>(size, writeLimit_);
	if (count <= 0)
		return 0;
	asked_ = true;
	toWrite_ += count;
	if (outgoing_.isEmpty())
		QMetaObject::invokeMethod(
		    this,
		    [this] {
			    if (!outgoing_.isEmpty())
				    write_(std::exchange(outgoing_, {}));
		    },
		    Qt::QueuedConnection);
	outgoing_.append(data, qsizetype(count));
	return count;
}

void SerialDevice::receive(const QByteArray& bytes, qint64 arrivalNs)
{
	if (!asked_)
		return;
	pieces_.push_back({bytes, arrivalNs, 0});
	available_ += bytes.size();
	Q_EMIT readyRead();
}

void SerialDevice::written(qint64 bytes)
{
	toWrite_ = std::max<qint64>(0, toWrite_ - bytes);
	Q_EMIT bytesWritten(bytes);
}

void SerialDevice::clear()
{
	pieces_.clear();
	outgoing_.clear();
	available_ = toWrite_ = lastArrival_ = 0;
	asked_ = false;
}

SerialLink::SerialLink(QObject* parent) : Link(parent)
{
	openLimit_.setSingleShot(true);
	openLimit_.setInterval(openLimitMs);
	QObject::connect(&openLimit_, &QTimer::timeout, this, [this] {
		lose({SerialFault::Slow, {}});
	});
	device_.write_ = [this](QByteArray bytes) {
		if (line_)
			line_->write(std::move(bytes));
	};
}

SerialLink::~SerialLink()
{
	close();
}

void SerialLink::setTarget(const QString& port, qint32 baud)
{
	name_ = port.trimmed();
	baud_ = baud;
}

void SerialLink::setPorts(Make make, int openLimit)
{
	make_ = std::move(make);
	openLimit_.setInterval(openLimit);
}

void SerialLink::setWriteLimit(int bytes) noexcept
{
	device_.writeLimit_ = bytes > 0 ? bytes : std::numeric_limits<int>::max();
}

QIODevice& SerialLink::device() noexcept
{
	return device_;
}

void SerialLink::open()
{
	namespace profile = telemetry::integration::serial;
	close();
	identity_.clear();
	if (name_.isEmpty()) {
		Q_EMIT lost(SerialWords::unnamed());
		return;
	}
	if (baud_ < qint32(profile::minBaudRate) || baud_ > qint32(profile::maxBaudRate)) {
		lose({SerialFault::BadRate, {}});
		return;
	}
	opening_ = true;
	openLimit_.start();
	line_ = std::make_shared<SerialLine>(this);
	auto* thread =
	    new SerialThread(line_, make_ ? make_ : SerialComputer::current().make, name_, baud_);
	thread_ = thread;
	thread->start();
	if (!thread->isRunning() && !thread->isFinished()) {
		delete thread;
		lose({SerialFault::Failed, QStringLiteral("the system gave it no thread")});
	}
}

void SerialLink::close()
{
	openLimit_.stop();
	device_.clear();
	open_ = opening_ = false;
	// Its queued news know the line they are of, and it is not this link's any more.
	if (const auto line = std::exchange(line_, {}))
		line->leave();
	if (auto* thread = static_cast<SerialThread*>(thread_.data())) {
		thread->quit();
		SerialThreads::all().waitUntilLetGo(thread, QDeadlineTimer(closeLimitMs));
	}
	thread_.clear();
}

bool SerialLink::quiescent() const noexcept
{
	return !open_ && !opening_ && device_.bytesToWrite() == 0;
}

QString SerialLink::peer() const
{
	return identity_;
}

bool SerialLink::writesWholeFrames() const noexcept
{
	return true;
}

qint64 SerialLink::lastArrivalNs() const noexcept
{
	return device_.lastArrival_;
}

bool SerialLink::waitUntilClosed(int milliseconds)
{
	return SerialThreads::all().waitUntilClosed(milliseconds);
}

void SerialLink::lose(const SerialProblem& problem)
{
	openLimit_.stop();
	open_ = opening_ = false;
	Q_EMIT lost(SerialWords::failure(problem, name_, baud_));
}
} // namespace telemetry::integration::qt
