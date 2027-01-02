/*
 * The device of this page: a few values that change, an array as long as a scope has, and a web
 * server in front. What it offers can be chosen, to see that the page does with each:
 *
 *   web_watch [--port 8090] [--offers list|ids|nothing]
 *
 * list: a DeviceServer as it is since SDK 1.8.0. ids: what a device built before offers. nothing:
 * one that pushes nothing and is asked.
 *
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
#include "WebSocket.hpp"

#include <integration/encoded/Subscription.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <telemetry/Telemetry.hpp>

#include <QtCore/QCommandLineParser>
#include <QtCore/QCoreApplication>
#include <array>
#include <cmath>
#include <cstdio>

namespace {
namespace ts = telemetry;
namespace tcp = telemetry::integration::tcp;
namespace encoded = telemetry::integration::encoded;
using Input = std::span<const std::byte>;

// ---- The values ----
enum class State : std::uint8_t {
	Stopped,
	Running
};

struct Motor {
	State Is;
	float Speed;
	std::uint32_t Turns;
};

double seconds() noexcept
{
	static QElapsedTimer since = [] {
		QElapsedTimer timer;
		timer.start();
		return timer;
	}();
	return double(since.nsecsElapsed()) / 1e9;
}

template<int Phase>
float voltage() noexcept
{
	return float(325 * std::sin(2 * 3.14159265358979 * (0.2 * seconds() - Phase / 3.0)));
}

Motor motor() noexcept
{
	return {State::Running, 1500, std::uint32_t(seconds() * 25)};
}

// Each says its place, so that the page can tell a value under another's name.
std::array<float, 1024> samples() noexcept
{
	std::array<float, 1024> made{};
	for (std::size_t i = 0; i < made.size(); ++i)
		made[i] = float(i);
	return made;
}

constexpr ts::Model model{ts::group("grid", ts::field<&voltage<0>>("Ua").unit("V"),
                                    ts::field<&voltage<1>>("Ub").unit("V"),
                                    ts::field<&voltage<2>>("Uc").unit("V")),
                          ts::group("drive", ts::field<&motor>("Motor")),
                          ts::group("scope", ts::field<&samples>("Samples"))};

// ---- One for each page ----
template<std::size_t PushFields>
class Served final : public web_watch::Device {
	tcp::DeviceServer<
	    model, {.rxBytes = 2048, .txBytes = 8192, .pushFields = PushFields, .pushBytes = 2048}>
	    server_{};

public:
	void frame(Input message) override
	{
		(void)server_.receiveFrame(message);
	}

	Input outgoing(std::uint32_t nowMs, bool writable) override
	{
		return server_.outgoing(nowMs, writable);
	}

	void sent() override
	{
		server_.sent();
	}
};

// As a device was put together before, for its pushes by ids.
class Before final : public web_watch::Device {
	static constexpr ts::descriptor::Descriptor descriptor{model};
	static constexpr auto packed = ts::descriptor::packDescriptor<descriptor>();
	alignas(32) std::array<std::byte, model.maxScratch()> scratch_{}, pushScratch_{};
	ts::Workspace workspace_{scratch_}, pushWorkspace_{pushScratch_};
	std::array<std::byte, 2048> pushBuffer_{};
	encoded::SubscriptionEndpoint push_{model.view(), pushBuffer_, pushWorkspace_};
	tcp::EncodedProfile profile_{Input(packed), descriptor.fingerprint()};
	decltype(resource::filesystem(profile_.systemFiles(), push_.file())) files_ =
	    resource::filesystem(profile_.systemFiles(), push_.file());
	std::array<std::byte, 2048> rx_{};
	std::array<std::byte, 8192> tx_{};
	tcp::Server server_{model.view(), workspace_, profile_, files_.view(), rx_, tx_};
	bool replies_ = false;

public:
	void frame(Input message) override
	{
		(void)server_.receive(message);
	}

	Input outgoing(std::uint32_t nowMs, bool writable) override
	{
		push_.bind(server_.session());
		if (const auto reply = server_.reply(); !reply.empty()) {
			replies_ = true;
			return reply;
		}
		return push_.pump(nowMs, writable);
	}

	void sent() override
	{
		if (std::exchange(replies_, false))
			server_.releaseReply();
	}
};
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	QCommandLineParser options;
	options.addHelpOption();
	const QCommandLineOption port(QStringLiteral("port"), QStringLiteral("The page's port."),
	                              QStringLiteral("number"), QStringLiteral("8090"));
	const QCommandLineOption offers(QStringLiteral("offers"),
	                                QStringLiteral("What the device pushes: list, ids or nothing."),
	                                QStringLiteral("what"), QStringLiteral("list"));
	options.addOptions({port, offers});
	options.process(app);
	const auto what = options.value(offers);
	web_watch::Server server({QStringLiteral(WEB_WATCH_PAGE), QStringLiteral(WEB_WATCH_SDK)},
	                         [what]() -> std::unique_ptr<web_watch::Device> {
		                         if (what == QStringLiteral("ids"))
			                         return std::make_unique<Before>();
		                         if (what == QStringLiteral("nothing"))
			                         return std::make_unique<Served<0>>();
		                         return std::make_unique<Served<320>>();
	                         });
	if (!server.listen(QHostAddress::LocalHost, options.value(port).toUShort())) {
		std::fprintf(stderr, "No port: %s\n", qUtf8Printable(server.errorString()));
		return 1;
	}
	std::printf("http://127.0.0.1:%u/\n", unsigned(server.serverPort()));
	std::fflush(stdout);
	return QCoreApplication::exec();
}
