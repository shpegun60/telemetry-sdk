/*
 * The generated Static C++ client of the pump, over TCP to a DeviceServer.
 *
 * Three pieces, none generated for you, are what this file shows:
 *   1. the transport: qt::TcpTransport connects, reads the device's descriptor
 *      and writes the session (setTarget, then open with Opening::encoded);
 *   2. admission: the client is told, once, that the descriptor it was
 *      generated from is the one the device serves (descriptorReceived -> admit);
 *   3. the packet pump: what the client wants sent goes to the transport, and
 *      what the transport says comes back to the client.
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
#include <pump_api/ClientBindings.hpp>

#include <integration/encoded/Backend.hpp>
#include <integration/qt/TcpTransport.hpp>

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QTimer>

#include <algorithm>
#include <array>
#include <cstdio>

namespace cl = telemetry::client;
namespace qt = telemetry::integration::qt;
namespace api = pump_api;
using Settings = api::types::pump::Settings;
using Mode = api::types::pump::Mode;

namespace {
QElapsedTimer elapsed;
cl::Clock clientClock{nullptr, +[](void*) noexcept {
	                      return static_cast<std::uint32_t>(elapsed.elapsed());
                      }};

// The client's buffers: one request out, one result in. Size them for your largest request and reply.
std::array<std::byte, 1024> requestStorage{}, resultStorage{};
telemetry::integration::encoded::EncodedBackend backend{requestStorage, resultStorage, clientClock};
// Up to 16 requests wait in the queue, each reply fitting 2048 bytes.
api::client::DeviceClient<16, 2048> client{backend, clientClock};
api::client::Device device{client};

unsigned checks = 0, failures = 0, submitted = 0, completed = 0;

void check(bool ok, const char* what)
{
	++checks;
	if (!ok) {
		++failures;
		std::printf("FAILED: %s\n", what);
	}
}

template<class Result>
void done(const Result& result, const char* what, bool expectSuccess)
{
	check(static_cast<bool>(result) == expectSuccess, what);
	++completed;
}

// Every request is queued at once; the client sends them one after another and
// calls back as each reply arrives. A refusal before anything is sent comes
// back in the returned Submission instead.
void submit()
{
	auto queued = [](auto submission) {
		if (submission)
			++submitted;
		return static_cast<bool>(submission);
	};
	check(queued(device.read<"pump/Settings">([](const auto& result) noexcept {
		      done(result, "read pump/Settings", true);
		      check(result.hasValue() && result.value().setpointBar == 4.0f,
		            "the setpoint read back");
	      })),
	      "queue a read");
	check(queued(device.write<"pump/Settings">(Settings{8.0f, 200, Mode::Manual},
	                                           [](const auto& result) noexcept {
		                                           done(result, "write pump/Settings", true);
	                                           })),
	      "queue a write");
	// The device's own setter refuses 99 bar: the request goes, the answer is InvalidValue.
	check(queued(device.write<"pump/Settings">(Settings{99.0f, 200, Mode::Manual},
	                                           [](const auto& result) noexcept {
		                                           done(result, "write 99 bar", false);
	                                           })),
	      "queue a refused write");
	check(queued(device.pump.Status_value.read([](const auto& result) noexcept {
		      done(result, "read pump/Status", true);
		      check(result.hasValue() && result.value().runSeconds == 42, "the run time read back");
	      })),
	      "queue a read through a handle");
	check(queued(device.call<"pump/Prime">(api::types::pump::PrimeRequest{2500},
	                                       [](const auto& result) noexcept {
		                                       done(result, "call pump/Prime", true);
	                                       })),
	      "queue a Command");
	check(queued(device.call<"pump/SelfTest">(api::types::pump::SelfTestRequest{2},
	                                          [](const auto& result) noexcept {
		                                          done(result, "call pump/SelfTest", true);
		                                          check(result.hasValue() &&
		                                                    result.value().passed &&
		                                                    result.value().code == 0x102,
		                                                "the report");
	                                          })),
	      "queue a Service");
	// A read-only Field is refused here, before anything is sent: no Submission.
	check(!device.write<"pump/Serial">(std::uint32_t{1},
	                                   [](const auto&) noexcept {
	                                   }),
	      "a read-only write is refused locally");
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	if (argc != 2)
		return 2;
	elapsed.start();
	constexpr quint32 session = 1; // any nonzero number; one per connection
	qt::TcpTransport transport;
	bool admitted = false;

	// 3. The packet pump, once per turn of the event loop.
	auto pump = [&] {
		client.process(clientClock.read(clientClock.context));
		const auto packet = client.nextPacket();
		if (packet && transport.canStage()) {
			// stage() copies; prepareHandoff() is called before sendStaged().
			if (transport.stage(packet) &&
			    client.prepareHandoff(packet.session, packet.requestId)) {
				if (!transport.sendStaged())
					backend.cancel(cl::Status::TransportError);
			} else {
				transport.discardStaged();
			}
		}
		if (admitted && submitted > 0 && completed == submitted) {
			transport.close();
			std::printf("Static client over TCP: %u checks, %u failures\n", checks, failures);
			app.exit(failures == 0 ? 0 : 1);
		}
	};

	// 2. Admission: the first 64 bytes of the descriptor carry its fingerprint;
	// the generated client compares them with its own.
	QObject::connect(
	    &transport, &qt::DeviceTransport::descriptorReceived, &app, [&](QByteArray bytes) {
		    const auto all = cl::Input{reinterpret_cast<const std::byte*>(bytes.constData()),
		                               static_cast<std::size_t>(bytes.size())};
		    check(client.admit(all.first(std::min<std::size_t>(64, all.size())), session) ==
		              cl::Status::Ok,
		          "the device serves the descriptor the client was generated from");
		    admitted = true;
		    submit();
	    });
	QObject::connect(&transport, &qt::DeviceTransport::packetAccepted, &app,
	                 [&](quint32 s, quint32 id) {
		                 (void)client.onSendAccepted(s, id);
	                 });
	QObject::connect(&transport, &qt::DeviceTransport::packetReceived, &app,
	                 [&](QByteArray bytes, quint32 s, quint32 id, qint64) {
		                 (void)client.onReply(
		                     cl::Input{reinterpret_cast<const std::byte*>(bytes.constData()),
		                               static_cast<std::size_t>(bytes.size())},
		                     s, id);
	                 });
	QObject::connect(&transport, &qt::DeviceTransport::transportError, &app,
	                 [&](const QString& message) {
		                 std::printf("transport error: %s\n", qPrintable(message));
		                 app.exit(3);
	                 });
	QTimer timer;
	QObject::connect(&timer, &QTimer::timeout, &app, pump);
	timer.start(1);

	// 1. The transport: connect, read the descriptor, write the session.
	transport.setTarget(QStringLiteral("127.0.0.1"),
	                    static_cast<quint16>(QString::fromLocal8Bit(argv[1]).toUInt()));
	transport.open(qt::Opening::encoded(session));
	QTimer::singleShot(20000, &app, [&] {
		std::printf("TIMEOUT: %u of %u completed\n", completed, submitted);
		app.exit(4);
	});
	return app.exec();
}
