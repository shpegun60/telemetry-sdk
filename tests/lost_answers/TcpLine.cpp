// The same device behind the SDK's DeviceListener, on a port of this computer. MIT.
#include "Device.hpp"

#include <integration/qt/DeviceListener.hpp>
#include <integration/qt/TcpTransport.hpp>
#include <wire/EncodedWire.hpp>
#include <QtCore/QElapsedTimer>
#include <vector>

namespace lost_answers {
namespace {
namespace qt = telemetry::integration::qt;
namespace ew = telemetry::protocol::encoded;

class TcpLine final : public Line {
public:
	TcpLine() : listener_(*this)
	{
		clock_.start();
		if (!listener_.listen())
			qFatal("No TCP port: %s", qUtf8Printable(listener_.errorString()));
	}

	std::unique_ptr<qt::SessionTransport> transport() override
	{
		auto made = std::make_unique<qt::TcpTransport>();
		made->setTarget(QStringLiteral("127.0.0.1"), listener_.port());
		return made;
	}

	void play(Script script) override
	{
		script_ = std::move(script);
		seen_ = {};
	}

	Seen seen() const override
	{
		return seen_;
	}

	const Done& done() const override
	{
		return device_->done;
	}

	// What the listener calls.
	void accept()
	{
		device_->accept();
	}

	tcp::FeedResult receive(Input bytes)
	{
		serving(device_.get());
		const auto fed = device_->receive(bytes);
		request_.insert(request_.end(), bytes.begin(),
		                bytes.begin() + std::ptrdiff_t(fed.consumed));
		if (fed.status != tcp::Status::Ready)
			return fed;
		Frame frame{true, false, 0, 0, seen_.requests, request_};
		if (const auto parsed = ew::parse(request_)) {
			frame.operation = unsigned(parsed.header.operation);
			frame.probe = parsed.header.endpoint == 0xffffffff;
		}
		++(frame.probe ? seen_.probes : seen_.requests);
		if (script_.worksMs)
			busyUntil_ = clock_.elapsed() + script_.worksMs(frame);
		request_.clear();
		return fed;
	}

	Input outgoing(std::uint32_t nowMs, bool writable)
	{
		serving(device_.get());
		const auto next =
		    clock_.elapsed() < busyUntil_ ? Input{} : device_->outgoing(nowMs, writable);
		if (next.empty() || !script_.says)
			return next;
		said_.assign(next.begin(), next.end());
		script_.says(said_);
		return said_;
	}

	void sent()
	{
		++seen_.answers;
		device_->sent();
	}

	void close()
	{
		device_->close();
	}

	bool closed() const
	{
		return device_->closed();
	}

private:
	std::unique_ptr<Device> device_ = makeDevice();
	Script script_;
	Seen seen_;
	std::vector<std::byte> request_, said_;
	QElapsedTimer clock_;
	qint64 busyUntil_ = 0;
	qt::DeviceListener listener_;
};
} // namespace

std::unique_ptr<Line> makeTcpLine()
{
	return std::make_unique<TcpLine>();
}
} // namespace lost_answers
