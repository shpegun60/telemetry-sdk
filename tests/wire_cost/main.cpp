// What the protocol costs on the wire, counted; and by the clock against a device
// that is there: README.md. MIT.
#include "Runs.hpp"
#include "Table.hpp"
#include "Times.hpp"

#include <integration/qt/SerialTransport.hpp>
#include <integration/qt/TcpTransport.hpp>
#include <QtCore/QCommandLineParser>
#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <cstdio>

using namespace wire_cost;

namespace {
int countAll(const QString& into)
{
	Table table;
	table.title("What the protocol costs on the wire");
	table.words("Written by [run.py](README.md) with `--record`, and compared with in every run: a "
	            "change of the protocol, of the client or of the device's side that costs a byte "
	            "more or less fails until this file is renewed with it.");
	table.words(
	    "Counted between the SDK's own Qt client and its own device server, every byte each "
	    "way with the framing of the line, without what TCP/IP or USB add. Only columns "
	    "named *reckoned*, and the parts that say so, are not counted: 10 bits a byte at "
	    "115 200 baud, each way by itself, and 1.5 ms beside them for each exchange. That was "
	    "measured on a NUCLEO-H7S3L8 through its ST-LINK with SDK 1.6.0, 1 January 2027 "
	    "([ReadCost](../../doc/ReadCost.md)).");
	addWatching(table, Line::Serial);
	addWatching(table, Line::Tcp);
	addRequests(table);
	addFiles(table);
	addOpening(table);
	addDamage(table);
	QFile file(into);
	const bool opened =
	    into.isEmpty() ? file.open(stdout, QIODevice::WriteOnly) : file.open(QIODevice::WriteOnly);
	WIRE_CHECK(opened && file.write(table.text().c_str()) == qint64(table.text().size()),
	           "the table could not be written");
	return 0;
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	QCommandLineParser parser;
	parser.setApplicationDescription(QStringLiteral(
	    "Counts what the protocol costs on the wire. With --port or --host it measures times "
	    "against that device instead."));
	parser.addHelpOption();
	const auto value = [&parser](const char* name, const char* words, const char* of) {
		const QCommandLineOption option(QString::fromLatin1(name), QString::fromLatin1(words),
		                                QString::fromLatin1(of));
		parser.addOption(option);
		return option;
	};
	const auto table = value("table", "Write the counted table there.", "file");
	const auto port = value("port", "Measure times on this serial port.", "name");
	const auto baud = value("baud", "Its rate, 115200 unless given.", "rate");
	const auto host = value("host", "Measure times over TCP.", "address[:port]");
	const auto times = value("times", "How many of each, 100 unless given.", "count");
	const auto write = value("write", "A Field to write, with the value it holds.", "path");
	const auto command = value("command", "A Command to send, one without an argument.", "path");
	const auto readFile = value("read-file", "A file to read whole.", "path");
	const auto writeFile = value("write-file", "A file of 64 KiB to write over.", "path");
	const auto runs = value(
	    "runs", "On --port, with an image of examples/nucleo_h7s3l8/measure: every run so long.",
	    "seconds");
	const auto rates = value("rates", "For --runs, 115200,921600 unless given.", "list");
	const auto serve = value("serve", "Be the device, on this port of this computer.", "port");
	parser.process(app);

	if (parser.isSet(serve))
		return serveDevice(parser.value(serve).toUShort());
	if (!parser.isSet(port) && !parser.isSet(host))
		return countAll(parser.value(table));

	if (parser.isSet(runs)) {
		RunsOptions options;
		options.port = parser.value(port);
		options.seconds = std::max(0.1, parser.value(runs).toDouble());
		if (parser.isSet(rates)) {
			options.bauds.clear();
			for (const auto& rate : parser.value(rates).split(QLatin1Char(',')))
				options.bauds.push_back(rate.toInt());
		}
		WIRE_CHECK(!options.port.isEmpty(), "--runs wants --port");
		return measureRuns(options);
	}

	TimesOptions options;
	if (parser.isSet(times))
		options.times = std::max(1, parser.value(times).toInt());
	options.write = parser.value(write);
	options.command = parser.value(command);
	options.readFile = parser.value(readFile);
	options.writeFile = parser.value(writeFile);
	if (parser.isSet(port)) {
		options.transport = [name = parser.value(port),
		                     rate = parser.isSet(baud) ? parser.value(baud).toInt() : 115200] {
			auto made = std::make_unique<qt::SerialTransport>();
			made->setTarget(name, rate);
			return made;
		};
	} else {
		const auto address = parser.value(host).split(QLatin1Char(':'));
		options.transport = [name = address.front(),
		                     number = address.size() > 1 ? address[1].toUShort() : quint16(5577)] {
			auto made = std::make_unique<qt::TcpTransport>();
			made->setTarget(name, number);
			return made;
		};
	}
	return measureTimes(options);
}
