/*
 * @file Answer.cpp
 * @brief The words of an answer: why a read, a write or a call was not done.
 * @author Ruslan Kovtun (shpegun60), codexAi
 * SPDX-License-Identifier: MIT
 */
#include <integration/qt/detail/Answering.hpp>

#include <QtCore/QtLogging>

namespace telemetry::integration::qt::detail {
namespace {
QString unavailable()
{
	return QStringLiteral("it is not available on the device now");
}

QString absent()
{
	return QStringLiteral("the device does not have it");
}

QString deviceBusy()
{
	return QStringLiteral("the device is busy with something else");
}

QString failed()
{
	return QStringLiteral("it failed on the device");
}

QString refusedWith(std::uint8_t code)
{
	return QStringLiteral("the device refused it (code %1)").arg(code);
}

// The codes below are the wire's (doc/RpcMailboxV1.md). Their enums are the
// device's, in telemetry/result, which a host does not have; the check holds
// these numbers to them.

// DispatchStatus, the device's router: the request did not reach the Field,
// the Command or the Service, or its answer could not leave.
QString dispatchWords(std::uint8_t code)
{
	switch (code) {
		case 4: // NotFound
			return absent();
		case 5: // InvalidPayload
			return QStringLiteral("the device could not read the request");
		case 6: // BufferTooSmall
			return QStringLiteral("the answer is too large for the device to send");
		case 7: // WorkspaceTooSmall
			return QStringLiteral("the device has too little memory for it");
		case 9: // Unavailable
			return unavailable();
		default:
			return refusedWith(code);
	}
}

// WriteResult.
QString writeWords(std::uint8_t code)
{
	switch (code) {
		case 1: // NotFound
			return absent();
		case 2: // ReadOnly
			return QStringLiteral("the device does not let it be written");
		case 3: // InvalidValue
			return QStringLiteral("the device does not take this value");
		case 4: // Busy
			return deviceBusy();
		case 5: // Unavailable
			return unavailable();
		default:
			return refusedWith(code);
	}
}

// CommandResult.
QString commandWords(std::uint8_t code)
{
	switch (code) {
		case 2: // NotFound
			return absent();
		case 3: // Unavailable
			return unavailable();
		case 4: // ArgumentCountMismatch
			return QStringLiteral("the device expects other arguments");
		case 5: // InvalidValue
			return QStringLiteral("the device does not take these arguments");
		case 6: // Busy
			return deviceBusy();
		case 7: // Failed
			return failed();
		default:
			return refusedWith(code);
	}
}

// Whether the number has a name here; a device made later than this program may
// give another one. The last of each enum is the last that has words here.
bool knownNumber(const client::ResultView& result) noexcept
{
	if (result.dispatch != 0)
		return result.dispatch >= 4 && result.dispatch <= 9;
	switch (result.operation) {
		case client::Operation::FieldWrite:
			return result.endpointStatus <= 5;
		case client::Operation::Command:
			return result.endpointStatus <= 7;
		case client::Operation::Service:
			return result.endpointStatus <= 4;
		default:
			return result.endpointStatus == 0;
	}
}

// ServiceStatus.
QString serviceWords(std::uint8_t code)
{
	switch (code) {
		case 1: // InvalidArgument
			return QStringLiteral("the device does not take these arguments");
		case 2: // Unavailable
			return unavailable();
		case 3: // Busy
			return deviceBusy();
		case 4: // Failed
			return failed();
		default:
			return refusedWith(code);
	}
}
} // namespace

bool mayHaveRun(const client::ResultView& result) noexcept
{
	// BufferTooSmall, WorkspaceTooSmall and InternalError are also what the router
	// says when the Command, the Service or the setter has run and its answer
	// could not be made or was none. What a number without a name here means, nobody knows.
	return result.status == client::Status::Ok && !client::isReadOnly(result.operation) &&
	       ((result.dispatch >= 6 && result.dispatch <= 8) || !knownNumber(result));
}

QString whyNot(const client::ResultView& result)
{
	using S = client::Status;
	const bool read = client::isReadOnly(result.operation);
	switch (result.status) {
		case S::Ok:
			break;
		case S::OutcomeUnknown:
			return QStringLiteral("no answer came: it may have been done");
		case S::Timeout:
			return read ? QStringLiteral("the device did not answer in time")
			            : QStringLiteral("it waited too long and was not sent");
		case S::Cancelled:
		case S::Closed:
		case S::SessionLost:
		case S::TransportError:
		case S::RecoveryRequired:
			return read ? QStringLiteral("the connection was lost before the answer")
			            : QStringLiteral("the connection was lost before it was sent");
		case S::MalformedReply:
		case S::CodecError:
			return unreadable();
		default:
			return whyNotSent(result.status);
	}
	if (result.succeeded())
		return {};
	if (!knownNumber(result))
		return unknownNumber(result.dispatch != 0 ? result.dispatch : result.endpointStatus) +
		       (mayHaveRun(result) ? QStringLiteral(": it may have been done") : QString());
	if (mayHaveRun(result))
		return (result.dispatch == 8 ? QStringLiteral("the device failed while doing it")
		                             : dispatchWords(result.dispatch)) +
		       QStringLiteral(": it may have been done");
	if (result.dispatch != 0)
		return dispatchWords(result.dispatch);
	switch (result.operation) {
		case client::Operation::FieldWrite:
			return writeWords(result.endpointStatus);
		case client::Operation::Command:
			return commandWords(result.endpointStatus);
		case client::Operation::Service:
			return serviceWords(result.endpointStatus);
		default:
			return refusedWith(result.endpointStatus);
	}
}

QString whyNotSent(client::Status status)
{
	using S = client::Status;
	switch (status) {
		case S::BufferTooSmall:
			return QStringLiteral("the request is too large for this connection");
		case S::Unsupported:
			return QStringLiteral("the device does not support it");
		case S::NotAdmitted:
		case S::Closed:
			return QStringLiteral("not connected to a device");
		default:
			return QStringLiteral("the request was refused (status %1)")
			    .arg(static_cast<unsigned>(status));
	}
}

QString unknownNumber(std::uint8_t number)
{
	return QStringLiteral("the device reported an error this program does not know (number %1)")
	    .arg(number);
}

QString unreadable()
{
	return QStringLiteral("the answer could not be read");
}

void warn(const QString& path, const QString& why)
{
	const auto quoted = QLatin1Char('"') + path + QLatin1Char('"');
	const auto line = why.contains(quoted) ? why : quoted + QStringLiteral(": ") + why;
	qWarning("Telemetry: %s", qUtf8Printable(line));
}

void noValue(const QString& problem)
{
	qFatal("Telemetry: value() of an answer that has none: %s", qUtf8Printable(problem));
}
} // namespace telemetry::integration::qt::detail
