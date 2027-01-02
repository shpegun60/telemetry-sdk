/*
 * @file Peer.cpp
 * @brief A device telemetry-cli's checks talk to: a real Model served over TCP.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT
 *
 * Listens on an ephemeral localhost port, prints "port N" and serves one
 * connection at a time until it is stopped; the device's values outlive a
 * connection, so a write seen by one run of the tool is read by the next.
 */
#include <integration/tcp/ReadManyProfile.hpp>
#include <integration/tcp/Server.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <QtCore/QCoreApplication>
#include <QtCore/QPointer>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <utility>

namespace tcp = telemetry::integration::tcp;

namespace device {
enum class Mode : std::int16_t {
	Idle = -7,
	Run = 12
};

struct Config {
	float Gain = 1.5f;
	Mode Operating = Mode::Idle;
	std::array<std::uint16_t, 3> Offsets{1, 2, 3};
};

struct Limits {
	float low = 0, high = 0;
};

struct Reply {
	float sum = 0;
	std::uint32_t count = 0;
};
} // namespace device

namespace telemetry::reflection {
template<>
struct EnumReflection<device::Mode> {
	inline static constexpr auto entries =
	    enumEntries(enumEntry(device::Mode::Idle, "Idle"), enumEntry(device::Mode::Run, "Run"));
};
} // namespace telemetry::reflection

namespace {
// The next answer's number in the place of Applied, Executed or Ok: one that a
// device made later than the tool may give, and the tool has no name for.
std::uint8_t unknownNumber = 0;

struct Device {
	std::uint32_t setpoint = 7;
	device::Config config{};
	std::uint32_t resets = 0;

	std::uint32_t readSetpoint() const noexcept
	{
		return setpoint;
	}

	// Above 1000 is refused, so a refusal can be seen.
	telemetry::WriteResult writeSetpoint(const std::uint32_t& requested) noexcept
	{
		if (requested > 1000)
			return telemetry::WriteResult::InvalidValue;
		unknownNumber = requested == 900 ? 12 : 0;
		setpoint = requested;
		return telemetry::WriteResult::Applied;
	}

	device::Config readConfig() const noexcept
	{
		return config;
	}

	telemetry::WriteResult writeConfig(const device::Config& requested) noexcept
	{
		config = requested;
		return telemetry::WriteResult::Applied;
	}

	// Past what a double holds exactly: JSON carries it as its digits.
	std::uint64_t readBig() const noexcept
	{
		return std::numeric_limits<std::uint64_t>::max();
	}

	float readVoltage() const noexcept
	{
		return 230.5f;
	}

	std::uint32_t readResets() const noexcept
	{
		return resets;
	}

	telemetry::CommandResult reset() noexcept
	{
		++resets;
		return telemetry::CommandResult::Executed;
	}

	telemetry::CommandResult scale(const device::Limits& limits) noexcept
	{
		config.Gain = limits.high - limits.low;
		unknownNumber = config.Gain == 900 ? 13 : 0;
		// It has begun, and does not come to its end.
		return config.Gain == 800 ? telemetry::CommandResult::Failed
		                          : telemetry::CommandResult::Executed;
	}

	telemetry::ServiceResult<device::Reply> add(const device::Limits& limits) noexcept
	{
		unknownNumber = limits.low + limits.high == 900 ? 14 : 0;
		if (limits.low + limits.high == 800)
			return telemetry::ServiceResult<device::Reply>::failure(
			    telemetry::ServiceStatus::Failed);
		return telemetry::ServiceResult<device::Reply>::successFrom([&limits]() noexcept {
			return device::Reply{limits.low + limits.high, 2};
		});
	}
} owner;

constexpr telemetry::Model model{
    telemetry::group(
        "device",
        telemetry::field<&Device::readSetpoint, &Device::writeSetpoint>("Setpoint", owner),
        telemetry::field<&Device::readConfig, &Device::writeConfig>("Config", owner),
        telemetry::field<&Device::readBig>("Big", owner),
        telemetry::field<&Device::readResets>("Resets", owner)),
    telemetry::group("measure", telemetry::field<&Device::readVoltage>("Voltage", owner)),
    telemetry::group("control", telemetry::command<&Device::reset>("Reset", owner),
                     telemetry::command<&Device::scale>("Scale", owner),
                     telemetry::service<&Device::add>("Add", owner))};
constexpr telemetry::descriptor::Descriptor descriptor{model};
constexpr auto packed = telemetry::descriptor::packDescriptor<descriptor>();

class Peer {
public:
	Peer()
	{
		if (!listener_.listen(QHostAddress::LocalHost, 0)) {
			std::fprintf(stderr, "peer: cannot listen\n");
			std::exit(1);
		}
		QObject::connect(&listener_, &QTcpServer::newConnection, &listener_, [this] {
			while (auto* candidate = listener_.nextPendingConnection())
				accept(candidate);
		});
	}

	quint16 port() const
	{
		return listener_.serverPort();
	}

private:
	// One connection at a time: a new one takes the place of the last.
	void accept(QTcpSocket* candidate)
	{
		drop();
		socket_ = candidate;
		profile_ = std::make_unique<tcp::ReadManyProfile>(packed, descriptor.fingerprint());
		server_ = std::make_unique<tcp::Server>(model.view(), workspace_, *profile_, rx_, tx_);
		QObject::connect(candidate, &QTcpSocket::readyRead, &listener_, [this, candidate] {
			if (candidate == socket_)
				read();
		});
		QObject::connect(candidate, &QTcpSocket::disconnected, &listener_, [this, candidate] {
			if (candidate == socket_)
				drop();
			candidate->deleteLater();
		});
		if (candidate->bytesAvailable())
			read();
	}

	void drop()
	{
		if (server_)
			server_->close();
		server_.reset();
		profile_.reset();
		pending_.clear();
		socket_.clear();
	}

	void read()
	{
		pending_ += socket_->readAll();
		while (!pending_.isEmpty() && server_) {
			const auto result =
			    server_->receive({reinterpret_cast<const std::byte*>(pending_.constData()),
			                      static_cast<std::size_t>(pending_.size())});
			pending_.remove(0, static_cast<qsizetype>(result.consumed));
			if (result.status == tcp::Status::NeedMore)
				break;
			if (result.status != tcp::Status::Ready) {
				socket_->abort();
				return;
			}
			const auto reply = server_->reply();
			QByteArray bytes(reinterpret_cast<const char*>(reply.data()),
			                 static_cast<qsizetype>(reply.size()));
			if (const auto number = std::exchange(unknownNumber, 0); number != 0) {
				// A refusal has no value: the payload and its length go.
				bytes.truncate(32);
				std::fill_n(bytes.begin() + 20, 4, '\0');
				bytes[28] = static_cast<char>(number);
			}
			socket_->write(bytes);
			server_->releaseReply(); // QTcpSocket has copied the complete reply.
		}
	}

	QTcpServer listener_;
	QPointer<QTcpSocket> socket_;
	std::unique_ptr<tcp::ReadManyProfile> profile_;
	std::unique_ptr<tcp::Server> server_;
	alignas(32) std::array<std::byte, model.maxScratch()> scratch_{};
	telemetry::Workspace workspace_{scratch_};
	std::array<std::byte, 8192> rx_{}, tx_{};
	QByteArray pending_;
};
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	Peer peer;
	std::printf("port %u\n", unsigned(peer.port()));
	std::fflush(stdout);
	return app.exec();
}
