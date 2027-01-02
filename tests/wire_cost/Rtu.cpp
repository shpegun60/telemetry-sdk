// MIT.
#include "Rtu.hpp"
#include "Program.hpp"

#include <integration/modbus/Server.hpp>
#include <algorithm>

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

bool RtuMaster::read(const RtuRequest& wanted)
{
	const int from = wanted.first, registers = wanted.registers;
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
	const qsizetype size = 3 + 2 * qsizetype(registers) + 2;
	answer_.clear();
	first_ = wanted.first;
	const bool whole = await(
	    [&] {
		    answer_ += line.readAll();
		    return answer_.size() >= size;
	    },
	    1000);
	silent_.start();
	if (!whole || answer_.size() != size || answer_[0] != 1 || answer_[1] != 4 ||
	    std::uint8_t(answer_[2]) != 2 * registers || checkSum(answer_, size) != 0) {
		const auto beginning = answer_.first(std::min<qsizetype>(answer_.size(), 8));
		problem_ = QStringLiteral("an answer of %1 bytes where %2 are right, beginning %3")
		               .arg(answer_.size())
		               .arg(size)
		               .arg(QString::fromLatin1(beginning.toHex(' ')));
		return false;
	}
	return true;
}

std::uint32_t RtuMaster::value(std::uint16_t at) const noexcept
{
	std::uint32_t raw = 0;
	for (int byte = 0; byte < 4; ++byte)
		raw = raw << 8 | std::uint8_t(answer_[3 + 2 * (at - first_) + byte]);
	return raw;
}

std::vector<RtuRequest> rtuRequests(const std::vector<std::uint16_t>& registers, int baud)
{
	// A request has 8 bytes and an answer 5 beside its registers, and a silence is behind each.
	const double byteUs = 1e7 / baud;
	const double anotherUs =
	    13 * byteUs + 2.0 * telemetry::modbus::rtuFrameSilenceMicroseconds(std::uint32_t(baud));
	std::vector<RtuRequest> requests;
	for (std::size_t place = 0; place < registers.size(); ++place) {
		const auto at = registers[place];
		if (!requests.empty()) {
			auto& last = requests.back();
			const int gap = at - (last.first + last.registers);
			const int length = at + 2 - last.first;
			if (gap >= 0 && length <= RtuMaster::mostRegisters && 2 * gap * byteUs < anotherUs) {
				last.registers = std::uint16_t(length);
				last.places.push_back(place);
				continue;
			}
		}
		requests.push_back({at, 2, {place}});
	}
	return requests;
}

std::vector<RtuRequest> rtuSingles(const std::vector<std::uint16_t>& registers)
{
	std::vector<RtuRequest> requests;
	for (std::size_t place = 0; place < registers.size(); ++place)
		requests.push_back({registers[place], 2, {place}});
	return requests;
}

double rtuRoundMs(const std::vector<RtuRequest>& requests, int baud)
{
	double milliseconds = 0;
	for (const auto& request : requests)
		milliseconds +=
		    (13 + 2 * request.registers) * 1e4 / baud +
		    2 * telemetry::modbus::rtuFrameSilenceMicroseconds(std::uint32_t(baud)) / 1e3 + 5;
	return milliseconds;
}
} // namespace wire_cost
