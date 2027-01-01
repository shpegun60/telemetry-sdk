// MIT.
#include "Rtu.hpp"
#include "Program.hpp"

#include <integration/modbus/Server.hpp>
#include <array>

namespace wire_cost {
namespace {
std::uint16_t checkSum(const QByteArray& bytes, qsizetype count)
{
	std::uint16_t sum = 0xffff;
	for (qsizetype i = 0; i < count; ++i) {
		sum ^= std::uint8_t(bytes[i]);
		for (int bit = 0; bit < 8; ++bit)
			sum = std::uint16_t(sum & 1 ? (sum >> 1) ^ 0xa001 : sum >> 1);
	}
	return sum;
}
} // namespace

bool RtuMaster::open(const QString& port, int baud)
{
	port_ = qt::SerialComputer::current().make();
	const auto failed = port_->open(port, baud);
	if (failed.fault != qt::SerialFault::None) {
		problem_ =
		    QStringLiteral("%1 did not open at %2 baud: %3")
		        .arg(port)
		        .arg(baud)
		        .arg(failed.detail.isEmpty() ? QStringLiteral("fault %1").arg(int(failed.fault))
		                                     : failed.detail);
		return false;
	}
	silenceNs_ =
	    std::int64_t(telemetry::modbus::rtuFrameSilenceMicroseconds(std::uint32_t(baud))) * 1000;
	silent_.start();
	return true;
}

bool RtuMaster::read(std::uint16_t firstRegister, std::uint16_t values,
                     const std::function<void(std::uint16_t, std::uint32_t)>& each)
{
	const int from = firstRegister, registers = values * 2;
	QByteArray request;
	for (const int byte : {1, 4, from >> 8, from & 0xff, registers >> 8, registers & 0xff})
		request += char(byte);
	const auto sum = checkSum(request, request.size());
	request += char(sum & 0xff);
	request += char(sum >> 8);
	// A master, too, keeps the line silent between two frames.
	(void)await([&] {
		return silent_.nsecsElapsed() >= silenceNs_;
	});
	auto& line = port_->device();
	if (line.write(request) != request.size()) {
		problem_ = QStringLiteral("the request was not written: %1").arg(line.errorString());
		return false;
	}
	port_->flush();
	const qsizetype wanted = 3 + 4 * qsizetype(values) + 2;
	QByteArray answer;
	const bool whole = await(
	    [&] {
		    answer += line.readAll();
		    return answer.size() >= wanted;
	    },
	    1000);
	silent_.start();
	if (!whole || answer.size() != wanted || answer[0] != 1 || answer[1] != 4 ||
	    std::uint8_t(answer[2]) != 4 * values || checkSum(answer, wanted) != 0) {
		problem_ = QStringLiteral("an answer of %1 bytes where %2 are right, beginning %3")
		               .arg(answer.size())
		               .arg(wanted)
		               .arg(QString::fromLatin1(
		                   answer.first(std::min<qsizetype>(answer.size(), 8)).toHex(' ')));
		return false;
	}
	for (std::uint16_t at = 0; at < values; ++at) {
		std::uint32_t raw = 0;
		for (int byte = 0; byte < 4; ++byte)
			raw = raw << 8 | std::uint8_t(answer[3 + 4 * at + byte]);
		each(at, raw);
	}
	return true;
}
} // namespace wire_cost
