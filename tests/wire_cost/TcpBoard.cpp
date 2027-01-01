// The same device behind a TCP port of this computer: the SDK's DeviceListener
// serves it, and the tap stands between the two. MIT.
#include "Tap.hpp"

#include <integration/qt/DeviceListener.hpp>
#include <integration/qt/TcpTransport.hpp>

namespace wire_cost {
namespace qt = telemetry::integration::qt;

namespace {
// What the listener calls. It has a clock of its own, which is not listened to.
class Tapped {
public:
	explicit Tapped(Tap& tap) : tap_(tap)
	{}

	void accept()
	{
		tap_.device().accept();
	}

	tcp::FeedResult receive(Input bytes)
	{
		const auto fed = tap_.device().receive(bytes);
		request_.insert(request_.end(), bytes.begin(),
		                bytes.begin() + std::ptrdiff_t(fed.consumed));
		tap_.arrived(fed.consumed);
		if (fed.status == tcp::Status::Ready) {
			tap_.asked(request_);
			request_.clear();
		}
		return fed;
	}

	Input outgoing(std::uint32_t, bool writable)
	{
		const auto next = tap_.device().outgoing(tap_.now(), writable);
		size_ = next.size();
		return next;
	}

	void sent()
	{
		tap_.sent(size_);
		tap_.device().sent();
	}

	void close()
	{
		tap_.device().close();
	}

	bool closed() const
	{
		return tap_.device().closed();
	}

private:
	Tap& tap_;
	std::vector<std::byte> request_;
	std::size_t size_ = 0;
};

class OnTcp final : public Board {
public:
	explicit OnTcp(std::unique_ptr<Device> device)
	    : tap_(std::move(device)), tapped_(tap_), listener_(tapped_)
	{
		if (!listener_.listen())
			qFatal("The board could not open a TCP port: %s",
			       qUtf8Printable(listener_.errorString()));
	}

	std::unique_ptr<qt::SessionTransport> transport() override
	{
		auto made = std::make_unique<qt::TcpTransport>();
		made->setTarget(QStringLiteral("127.0.0.1"), listener_.port());
		return made;
	}

	void pass(std::uint32_t milliseconds) override
	{
		tap_.pass(milliseconds);
		listener_.poll();
	}

	// TCP has no rate of its own to reckon with.
	void passWithTheLine(double, double) override
	{}

	double lineMs() const override
	{
		return 0;
	}

	Count count() const override
	{
		return tap_.count();
	}

	std::vector<Exchange> exchanges() override
	{
		return tap_.exchanges();
	}

	std::size_t descriptorBytes() const override
	{
		return tap_.device().descriptorBytes();
	}

private:
	Tap tap_;
	Tapped tapped_;
	qt::DeviceListener listener_;
};
} // namespace

std::unique_ptr<Board> makeTcpBoard(std::unique_ptr<Device> device)
{
	return std::make_unique<OnTcp>(std::move(device));
}
} // namespace wire_cost
