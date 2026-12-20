/*
 * @file TcpTransport.cpp
 * @brief The TCP reference profile as a LinkTransport.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#include <integration/qt/TcpTransport.hpp>
#include <integration/qt/TcpLink.hpp>
#include <integration/tcp/ProfileFramer.hpp>

namespace telemetry::integration::qt {
namespace {
constexpr auto frameBytes =
    static_cast<qint64>(telemetry::integration::tcp::ProfileFramer::frameBytes);
}

TcpTransport::TcpTransport(QObject* parent)
    : LinkTransport(std::make_unique<TcpLink>(2 * frameBytes),
                    std::make_unique<telemetry::integration::tcp::ProfileFramer>(),
                    Options{60000, QStringLiteral("TCP")}, parent),
      tcp_(static_cast<TcpLink&>(link()))
{}

TcpTransport::~TcpTransport() = default;

void TcpTransport::setTarget(const QString& host, quint16 port)
{
	host_ = host;
	port_ = port;
}

QString TcpTransport::target() const
{
	return host_.isEmpty() || !port_ ? QString{}
	                                 : QStringLiteral("tcp:%1:%2").arg(host_).arg(port_);
}

void TcpTransport::open(Opening opening)
{
	tcp_.setTarget(host_, port_);
	discover(opening);
}
} // namespace telemetry::integration::qt
