/*
 * @file main.cpp
 * @brief telemetry-cli: list, read, write, call and watch a device from a shell.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT
 *
 * One process, one connection over the TCP reference profile, one command,
 * then it disconnects. Values go to stdout as JSON (watch and read also as
 * CSV); a failure is one line on stderr and an exit code: 0 done, 1 the
 * device or the request refused it, 2 the command line is wrong, 3 no
 * connection. Paths are the descriptor's group/.../Field, then .member and
 * [i] for part of one. Writes and calls change the device and need
 * --allow-changes.
 */
#include <integration/qt/ConnectionSession.hpp>
#include <QtCore/QCommandLineParser>
#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTimer>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace {
namespace qt = telemetry::integration::qt;
namespace insp = telemetry::integration::inspector;
namespace wb = telemetry::integration::workbench;
namespace rt = telemetry::runtime;
namespace cl = telemetry::client;
namespace desc = telemetry::descriptor;
using telemetry::ScalarCode;
using telemetry::TypeKind;

constexpr int exitRefused = 1, exitUsage = 2, exitConnection = 3;

// A failure in words and the exit code it ends the process with.
struct Failure {
	int code = exitRefused;
	QString words;
};

// The part of a path after its endpoint: a member's name or an element's index.
struct Step {
	bool index = false;
	QString name;
	std::uint32_t element = 0;
};

QString clientWords(cl::Status status)
{
	switch (status) {
		case cl::Status::Ok:
			return QStringLiteral("ok");
		case cl::Status::QueueFull:
			return QStringLiteral("the request queue is full");
		case cl::Status::PayloadFull:
			return QStringLiteral("the request is too large");
		case cl::Status::NotAdmitted:
			return QStringLiteral("the device's descriptor is not admitted");
		case cl::Status::ReadOnly:
			return QStringLiteral("it is read-only");
		case cl::Status::Closed:
			return QStringLiteral("the connection is closed");
		case cl::Status::Cancelled:
			return QStringLiteral("it was cancelled");
		case cl::Status::Timeout:
			return QStringLiteral("the device did not answer in time");
		case cl::Status::SessionLost:
			return QStringLiteral("the session was lost");
		case cl::Status::OutcomeUnknown:
			return QStringLiteral("what the device did is not known");
		case cl::Status::MalformedReply:
			return QStringLiteral("the reply was malformed");
		case cl::Status::TransportError:
			return QStringLiteral("the connection failed");
		case cl::Status::CodecError:
			return QStringLiteral("the value could not be encoded");
		case cl::Status::BufferTooSmall:
			return QStringLiteral("the value is too large");
		case cl::Status::InvalidArgument:
			return QStringLiteral("the request is not valid");
		case cl::Status::Busy:
			return QStringLiteral("another request is running");
		case cl::Status::RecoveryRequired:
			return QStringLiteral("the connection needs recovery");
		case cl::Status::IdsExhausted:
			return QStringLiteral("request ids are exhausted");
		case cl::Status::Unsupported:
			return QStringLiteral("the device does not support it");
	}
	return QStringLiteral("status %1").arg(static_cast<unsigned>(status));
}

// Why an operation did not succeed: the device's reasons in the SDK's words.
QString outcomeWords(const insp::OperationResult& result)
{
	return result.status == cl::Status::Ok || result.status == cl::Status::OutcomeUnknown
	           ? qt::detail::whyNot({result.status, result.operation, result.dispatch,
	                                 result.endpointStatus, result.codec})
	           : clientWords(result.status);
}

// A Command or a Service that the device began, and that failed there: 7 of
// CommandResult, 4 of ServiceStatus.
bool failedThere(const insp::OperationResult& result)
{
	return result.status == cl::Status::Ok && result.dispatch == 0 &&
	       ((result.operation == cl::Operation::Command && result.endpointStatus == 7) ||
	        (result.operation == cl::Operation::Service && result.endpointStatus == 4));
}

// A write or a call that did not succeed. "was not written" only of one that was
// not: where the answer is lost, or leaves it open, whoever reads it would do it
// again, and it may have been done. One that failed on the device has run.
QString notDone(const QString& path, const char* done, const insp::OperationResult& result)
{
	if (failedThere(result))
		return QStringLiteral("%1 failed on the device").arg(path);
	const auto why = outcomeWords(result);
	const bool open = result.status == cl::Status::OutcomeUnknown ||
	                  qt::detail::mayHaveRun({result.status, result.operation, result.dispatch,
	                                          result.endpointStatus, result.codec});
	return open ? QStringLiteral("%1: %2").arg(path, why)
	            : QStringLiteral("%1 was not %2: %3").arg(path, QLatin1String(done), why);
}

QString kindWords(desc::Category category)
{
	return category == desc::Category::Field     ? QStringLiteral("field")
	       : category == desc::Category::Command ? QStringLiteral("command")
	                                             : QStringLiteral("service");
}

// A JSON number while a double holds the integer exactly, else its digits as text.
QJsonValue integer(std::int64_t value)
{
	constexpr std::int64_t exact = (std::int64_t{1} << 53) - 1;
	return value >= -exact && value <= exact ? QJsonValue(double(value))
	                                         : QJsonValue(QString::number(value));
}

QJsonValue unsignedInteger(std::uint64_t value)
{
	constexpr std::uint64_t exact = (std::uint64_t{1} << 53) - 1;
	return value <= exact ? QJsonValue(double(value)) : QJsonValue(QString::number(value));
}

QJsonValue floating(double value)
{
	if (std::isnan(value))
		return QStringLiteral("nan");
	if (std::isinf(value))
		return value > 0 ? QStringLiteral("inf") : QStringLiteral("-inf");
	return value;
}

QJsonValue scalarJson(const insp::ScalarValue& scalar)
{
	// An enum by its name when it has one; an open enum's other codes by number.
	if (scalar.enumValue && scalar.enumKnown)
		return QString::fromUtf8(scalar.enumName.data(), qsizetype(scalar.enumName.size()));
	return std::visit(
	    [](auto value) -> QJsonValue {
		    using T = decltype(value);
		    if constexpr (std::is_same_v<T, bool>)
			    return value;
		    else if constexpr (std::is_floating_point_v<T>)
			    return floating(double(value));
		    else if constexpr (std::is_signed_v<T>)
			    return integer(std::int64_t(value));
		    else
			    return unsignedInteger(std::uint64_t(value));
	    },
	    scalar.value);
}

// The nodes of one tree of values - a Field's snapshot or a Service's response.
struct Nodes {
	std::function<insp::NodeResult()> root;
	std::function<insp::NodeResult(const insp::NodeHandle&, std::uint32_t)> child;
	std::function<insp::Result<insp::NodeInfo>(const insp::NodeHandle&)> info;
	std::function<insp::Result<insp::ScalarValue>(const insp::NodeHandle&)> scalar;
};

std::optional<QJsonValue> nodeJson(const Nodes& nodes, const insp::NodeHandle& node, int depth = 0)
{
	const auto info = nodes.info(node);
	if (!info || depth > 64)
		return std::nullopt;
	switch (info.value.kind) {
		case TypeKind::Scalar:
		case TypeKind::Enum: {
			const auto scalar = nodes.scalar(node);
			if (!scalar)
				return std::nullopt;
			return scalarJson(scalar.value);
		}
		case TypeKind::Struct: {
			QJsonObject object;
			for (std::uint32_t i = 0; i < info.value.children; ++i) {
				const auto child = nodes.child(node, i);
				const auto childInfo =
				    child ? nodes.info(child.value) : insp::Result<insp::NodeInfo>{};
				const auto value = child ? nodeJson(nodes, child.value, depth + 1) : std::nullopt;
				if (!childInfo || !value)
					return std::nullopt;
				object.insert(QString::fromUtf8(childInfo.value.name.data(),
				                                qsizetype(childInfo.value.name.size())),
				              *value);
			}
			return object;
		}
		case TypeKind::Array: {
			QJsonArray array;
			for (std::uint32_t i = 0; i < info.value.children; ++i) {
				const auto child = nodes.child(node, i);
				const auto value = child ? nodeJson(nodes, child.value, depth + 1) : std::nullopt;
				if (!value)
					return std::nullopt;
				array.append(*value);
			}
			return array;
		}
		case TypeKind::Void:
			break;
	}
	return QJsonValue(QJsonValue::Null);
}

// The node a member or element path names below root; nullopt when absent.
std::optional<insp::NodeHandle> walk(const Nodes& nodes, const std::vector<Step>& steps)
{
	auto at = nodes.root();
	if (!at)
		return std::nullopt;
	auto node = at.value;
	for (const auto& step : steps) {
		const auto info = nodes.info(node);
		if (!info)
			return std::nullopt;
		bool found = false;
		if (step.index) {
			if (info.value.kind != TypeKind::Array || step.element >= info.value.children)
				return std::nullopt;
			const auto child = nodes.child(node, step.element);
			if (!child)
				return std::nullopt;
			node = child.value;
			found = true;
		} else if (info.value.kind == TypeKind::Struct) {
			for (std::uint32_t i = 0; i < info.value.children && !found; ++i) {
				const auto child = nodes.child(node, i);
				const auto childInfo =
				    child ? nodes.info(child.value) : insp::Result<insp::NodeInfo>{};
				if (childInfo &&
				    QString::fromUtf8(childInfo.value.name.data(),
				                      qsizetype(childInfo.value.name.size())) == step.name) {
					node = child.value;
					found = true;
				}
			}
		}
		if (!found)
			return std::nullopt;
	}
	return node;
}

// A number in decimal, or in hex as the value's bits at its width (0xFF is -1
// for an s8, 0x3F800000 is 1 for an f32); a bool as true, false, 1 or 0.
template<class T>
bool parseScalar(const QString& text, T& value)
{
	const auto input = text.trimmed().toUtf8();
	if constexpr (std::is_same_v<T, bool>) {
		if (input == "true" || input == "1")
			value = true;
		else if (input == "false" || input == "0")
			value = false;
		else
			return false;
		return true;
	} else {
		if (input.size() > 2 && input[0] == '0' && (input[1] == 'x' || input[1] == 'X')) {
			using Bits = std::conditional_t<
			    sizeof(T) == 1, std::uint8_t,
			    std::conditional_t<
			        sizeof(T) == 2, std::uint16_t,
			        std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>>;
			Bits bits{};
			const auto* first = input.constData() + 2;
			const auto* last = input.constData() + input.size();
			const auto parsed = std::from_chars(first, last, bits, 16);
			if (parsed.ec != std::errc{} || parsed.ptr != last)
				return false;
			value = std::bit_cast<T>(bits);
			return true;
		}
		if constexpr (std::is_floating_point_v<T>) {
			bool ok = false;
			const double parsed = text.trimmed().toDouble(&ok);
			if (!ok)
				return false;
			value = T(parsed);
			return std::isfinite(parsed) == std::isfinite(double(value));
		} else {
			const auto parsed =
			    std::from_chars(input.constData(), input.constData() + input.size(), value);
			return parsed.ec == std::errc{} && parsed.ptr == input.constData() + input.size();
		}
	}
}

class Cli {
public:
	Cli(int timeoutMs, bool allowChanges) : timeoutMs_(timeoutMs), allowChanges_(allowChanges)
	{}

	~Cli()
	{
		session_.disconnect();
	}

	void connectTo(const QString& host, quint16 port)
	{
		if (!session_.connectTcpReference(host, port))
			throw Failure{exitConnection, QStringLiteral("could not connect to %1:%2: %3")
			                                  .arg(host)
			                                  .arg(port)
			                                  .arg(session_.lastError())};
		const bool settled = waitFor([this] {
			return session_.ready() || session_.filesOnly() ||
			       (!session_.connecting() && !session_.lastError().isEmpty());
		});
		if (session_.ready())
			return;
		if (session_.filesOnly())
			throw Failure{exitConnection, QStringLiteral("the device offers its files only: %1")
			                                  .arg(session_.limitationText())};
		throw Failure{
		    exitConnection,
		    settled ? QStringLiteral("could not connect to %1:%2: %3")
		                  .arg(host)
		                  .arg(port)
		                  .arg(session_.lastError())
		            : QStringLiteral("could not connect to %1:%2 in time").arg(host).arg(port)};
	}

	QJsonArray list() const
	{
		QJsonArray out;
		const auto& schema = this->schema();
		for (const auto category :
		     {desc::Category::Field, desc::Category::Command, desc::Category::Service})
			for (const auto& endpoint : schema.endpoints(category)) {
				QJsonObject entry{{QStringLiteral("path"), pathOf(endpoint)},
				                  {QStringLiteral("kind"), kindWords(category)},
				                  {QStringLiteral("type"), typeWords(endpoint.typeId)}};
				if (category == desc::Category::Field)
					entry.insert(QStringLiteral("access"),
					             endpoint.capabilities &
					                     static_cast<std::uint8_t>(desc::Capability::Writable)
					                 ? QStringLiteral("rw")
					                 : QStringLiteral("r"));
				else if (category == desc::Category::Service)
					entry.insert(QStringLiteral("response"), typeWords(endpoint.responseTypeId));
				out.append(entry);
			}
		return out;
	}

	QJsonValue read(const QString& path)
	{
		const auto [endpoint, steps] = resolve(path, desc::Category::Field);
		readField(*endpoint, path);
		const auto node = walk(fieldNodes(), steps);
		const auto value = node ? nodeJson(fieldNodes(), *node) : std::nullopt;
		if (!value)
			throw Failure{exitRefused, QStringLiteral("%1 could not be read as a value").arg(path)};
		return *value;
	}

	// Writes text into the value path names, a Field whole or a member of one,
	// with the Field's own confirming read; the value read back. One that the
	// device holds already is not sent, and is no failure.
	QJsonValue write(const QString& path, const QString& text)
	{
		requireChanges();
		const auto [endpoint, steps] = resolve(path, desc::Category::Field);
		if (!(endpoint->capabilities & static_cast<std::uint8_t>(desc::Capability::Writable)))
			throw Failure{exitRefused, QStringLiteral("%1 is read-only").arg(path)};
		readField(*endpoint, path);
		auto* bench = workbench();
		if (bench->beginEdit() != rt::Status::Ok)
			throw Failure{exitRefused, QStringLiteral("%1 cannot be edited").arg(path)};
		setText(fieldNodes(), steps, path, text);
		const auto held = [&] {
			const auto node = walk(fieldNodes(), steps);
			const auto value = node ? nodeJson(fieldNodes(), *node) : std::nullopt;
			return value ? *value : QJsonValue(QJsonValue::Null);
		};
		// Nothing to send: so it is after a write whose end was not known, and it was done.
		if (!bench->dirty()) {
			bench->cancelEdit();
			std::fprintf(
			    stderr,
			    "telemetry-cli: %s: the device holds this value already, nothing was sent\n",
			    path.toUtf8().constData());
			return held();
		}
		auto state = std::make_shared<Done<wb::ApplyResult>>();
		const auto submitted = bench->apply([state](const wb::ApplyResult& result) noexcept {
			state->result = result;
			state->done = true;
		});
		if (!submitted)
			throw Failure{
			    exitRefused,
			    QStringLiteral("%1 was not written: %2").arg(path, clientWords(submitted.status))};
		session_.wake();
		if (!waitFor([state] {
			    return state->done;
		    }))
			throw Failure{exitRefused,
			              QStringLiteral("%1: the device did not answer in time").arg(path)};
		if (!state->result.write.succeeded())
			throw Failure{exitRefused, notDone(path, "written", state->result.write)};
		if (!state->result.refreshCompleted || !state->result.refresh.operation.succeeded())
			throw Failure{exitRefused,
			              QStringLiteral("%1 was written but could not be read back").arg(path)};
		return held();
	}

	// Runs a Command or calls a Service, its request's values set by name
	// (a member path below the request, "value=2", "limits.high=5").
	QJsonObject call(const QString& path, const QStringList& arguments)
	{
		requireChanges();
		const auto [endpoint, steps] = resolve(path, std::nullopt);
		if (endpoint->category == desc::Category::Field)
			throw Failure{exitUsage, QStringLiteral("%1 is a Field: read or write it").arg(path)};
		if (!steps.empty())
			throw Failure{
			    exitUsage,
			    QStringLiteral("%1: a call takes the whole Command or Service").arg(path)};
		auto* bench = workbench();
		const bool service = endpoint->category == desc::Category::Service;
		const auto bound =
		    service ? bench->bindService(endpoint->id) : bench->bindCommand(endpoint->id);
		if (!bound)
			throw Failure{
			    exitRefused,
			    QStringLiteral("%1 cannot be called: %2").arg(path, clientWords(bound.status))};
		const auto selected =
		    service ? bench->selectService(bound.endpoint) : bench->selectCommand(bound.endpoint);
		if (selected != cl::Status::Ok)
			throw Failure{
			    exitRefused,
			    QStringLiteral("%1 cannot be called: %2").arg(path, clientWords(selected))};
		const Nodes request{[bench] {
			                    return bench->editorRoot();
		                    },
		                    [bench](const insp::NodeHandle& node, std::uint32_t i) {
			                    return bench->editorChild(node, i);
		                    },
		                    [bench](const insp::NodeHandle& node) {
			                    return bench->editorInfo(node);
		                    },
		                    [bench](const insp::NodeHandle& node) {
			                    return bench->editScalar(node);
		                    }};
		for (const auto& argument : arguments) {
			const auto equals = argument.indexOf(QLatin1Char('='));
			if (equals <= 0)
				throw Failure{exitUsage, QStringLiteral("\"%1\" is not name=value").arg(argument)};
			setText(request, parseSteps(QLatin1Char('.') + argument.left(equals), argument),
			        argument.left(equals), argument.mid(equals + 1));
		}
		QJsonObject out{{QStringLiteral("path"), path}};
		if (!service) {
			auto state = std::make_shared<Done<insp::OperationResult>>();
			const auto submitted =
			    bench->execute([state](const insp::OperationResult& result) noexcept {
				    state->result = result;
				    state->done = true;
			    });
			if (!submitted)
				throw Failure{
				    exitRefused,
				    QStringLiteral("%1 was not run: %2").arg(path, clientWords(submitted.status))};
			session_.wake();
			if (!waitFor([state] {
				    return state->done;
			    }))
				throw Failure{exitRefused,
				              QStringLiteral("%1: the device did not answer in time").arg(path)};
			if (!state->result.succeeded())
				throw Failure{exitRefused, notDone(path, "run", state->result)};
			// A Command the device took on but has not finished says so.
			out.insert(QStringLiteral("result"), state->result.endpointStatus == 1
			                                         ? QStringLiteral("accepted")
			                                         : QStringLiteral("executed"));
			return out;
		}
		auto state = std::make_shared<Done<wb::ServiceResult>>();
		const auto submitted =
		    bench->callService([state](const wb::ServiceResult& result) noexcept {
			    state->result = result;
			    state->done = true;
		    });
		if (!submitted)
			throw Failure{
			    exitRefused,
			    QStringLiteral("%1 was not called: %2").arg(path, clientWords(submitted.status))};
		session_.wake();
		if (!waitFor([state] {
			    return state->done;
		    }))
			throw Failure{exitRefused,
			              QStringLiteral("%1: the device did not answer in time").arg(path)};
		if (!state->result.operation.succeeded())
			throw Failure{exitRefused, notDone(path, "called", state->result.operation)};
		out.insert(QStringLiteral("result"), QStringLiteral("called"));
		const Nodes response{[bench] {
			                     return bench->serviceRoot();
		                     },
		                     [bench](const insp::NodeHandle& node, std::uint32_t i) {
			                     return bench->serviceChild(node, i);
		                     },
		                     [bench](const insp::NodeHandle& node) {
			                     return bench->serviceInfo(node);
		                     },
		                     [bench](const insp::NodeHandle& node) {
			                     return bench->serviceScalar(node);
		                     }};
		const auto root = response.root();
		const auto value = root ? nodeJson(response, root.value) : std::nullopt;
		out.insert(QStringLiteral("response"), value ? *value : QJsonValue(QJsonValue::Null));
		return out;
	}

	// Waits for the next turn of the interval, the events running meanwhile.
	void pause(int ms)
	{
		QEventLoop loop;
		QTimer::singleShot(ms, &loop, &QEventLoop::quit);
		loop.exec();
	}

private:
	template<class R>
	struct Done {
		R result{};
		bool done = false;
	};

	struct Resolved {
		const rt::RuntimeEndpoint* endpoint = nullptr;
		std::vector<Step> steps;
	};

	const rt::RuntimeSchema& schema() const
	{
		const auto storage = session_.storage();
		if (!storage || !storage->schema.valid())
			throw Failure{exitConnection,
			              QStringLiteral("the device's descriptor is not available")};
		return storage->schema;
	}

	qt::HostWorkbench* workbench() const
	{
		auto* bench = session_.workbench();
		if (!bench)
			throw Failure{exitConnection, QStringLiteral("not connected")};
		return bench;
	}

	Nodes fieldNodes() const
	{
		auto* bench = workbench();
		return {[bench] {
			        return bench->root();
		        },
		        [bench](const insp::NodeHandle& node, std::uint32_t i) {
			        return bench->child(node, i);
		        },
		        [bench](const insp::NodeHandle& node) {
			        return bench->info(node);
		        },
		        [bench](const insp::NodeHandle& node) {
			        // While a Field is edited its draft is what a write sends.
			        return bench->editing() ? bench->editScalar(node) : bench->scalar(node);
		        }};
	}

	QString pathOf(const rt::RuntimeEndpoint& endpoint) const
	{
		const auto& schema = this->schema();
		std::string text(schema.endpointPath(endpoint, {}), '\0');
		(void)schema.endpointPath(endpoint, std::span<char>(text.data(), text.size()));
		return QString::fromStdString(text);
	}

	QString typeWords(telemetry::TypeId id) const
	{
		const auto& schema = this->schema();
		const auto* type = schema.type(id);
		if (!type)
			return {};
		if (!type->name.empty())
			return QString::fromUtf8(type->name.data(), qsizetype(type->name.size()));
		switch (type->kind) {
			case TypeKind::Void:
				return QStringLiteral("void");
			case TypeKind::Struct:
				return QStringLiteral("struct");
			case TypeKind::Enum:
				return QStringLiteral("enum");
			case TypeKind::Array:
				return QStringLiteral("%1[%2]")
				    .arg(typeWords(type->relatedTypeId))
				    .arg(type->elementCount);
			case TypeKind::Scalar:
				break;
		}
		static const char* const names[] = {"",    "bool", "u8",  "s8",  "u16", "s16",
		                                    "u32", "s32",  "u64", "s64", "f32", "f64"};
		const auto code = static_cast<unsigned>(type->scalarCode);
		return code < std::size(names) ? QString::fromLatin1(names[code]) : QString{};
	}

	static std::vector<Step> parseSteps(const QString& rest, const QString& path)
	{
		std::vector<Step> steps;
		qsizetype at = 0;
		while (at < rest.size()) {
			if (rest[at] == QLatin1Char('.')) {
				qsizetype end = at + 1;
				while (end < rest.size() && rest[end] != QLatin1Char('.') &&
				       rest[end] != QLatin1Char('['))
					++end;
				if (end == at + 1)
					throw Failure{exitUsage,
					              QStringLiteral("%1: a member name is missing").arg(path)};
				steps.push_back({false, rest.mid(at + 1, end - at - 1), 0});
				at = end;
			} else if (rest[at] == QLatin1Char('[')) {
				const auto close = rest.indexOf(QLatin1Char(']'), at);
				bool ok = false;
				const auto element = close > at ? rest.mid(at + 1, close - at - 1).toUInt(&ok) : 0u;
				if (!ok)
					throw Failure{exitUsage,
					              QStringLiteral("%1: an index is not a number").arg(path)};
				steps.push_back({true, {}, element});
				at = close + 1;
			} else {
				throw Failure{exitUsage, QStringLiteral("%1 is not a path").arg(path)};
			}
		}
		return steps;
	}

	Resolved resolve(const QString& path, std::optional<desc::Category> category) const
	{
		const auto& schema = this->schema();
		const auto utf8 = path.toUtf8();
		const auto target =
		    schema.resolvePath(std::string_view(utf8.constData(), std::size_t(utf8.size())));
		if (!target || !target.value.endpoint)
			throw Failure{exitRefused,
			              target.status == rt::Status::MemberNotFound ||
			                      target.status == rt::Status::IndexOutOfRange
			                  ? QStringLiteral("%1: no such member or element").arg(path)
			                  : QStringLiteral("%1 is not on this device").arg(path)};
		const auto* endpoint = target.value.endpoint;
		if (category && endpoint->category != *category)
			throw Failure{exitUsage,
			              QStringLiteral("%1 is a %2, not a %3")
			                  .arg(path, kindWords(endpoint->category), kindWords(*category))};
		const auto own = pathOf(*endpoint);
		return {endpoint,
		        parseSteps(path.startsWith(own) ? path.mid(own.size()) : QString{}, path)};
	}

	void readField(const rt::RuntimeEndpoint& endpoint, const QString& path)
	{
		auto* bench = workbench();
		const auto bound = bench->bindField(endpoint.id);
		if (!bound)
			throw Failure{
			    exitRefused,
			    QStringLiteral("%1 cannot be read: %2").arg(path, clientWords(bound.status))};
		auto state = std::make_shared<Done<insp::ReadResult>>();
		const auto submitted = bench->readField(
		    bound.endpoint,
		    [state](const insp::ReadResult& result) noexcept {
			    state->result = result;
			    state->done = true;
		    },
		    std::uint32_t(timeoutMs_));
		if (!submitted)
			throw Failure{
			    exitRefused,
			    QStringLiteral("%1 was not read: %2").arg(path, clientWords(submitted.status))};
		session_.wake();
		if (!waitFor([state] {
			    return state->done;
		    }))
			throw Failure{exitRefused,
			              QStringLiteral("%1: the device did not answer in time").arg(path)};
		if (!state->result.operation.succeeded())
			throw Failure{exitRefused, QStringLiteral("%1 was not read: %2")
			                               .arg(path, outcomeWords(state->result.operation))};
		if (state->result.valueStatus != telemetry::integration::dynamic::ValueStatus::Ok)
			throw Failure{exitRefused, QStringLiteral("%1 has no value").arg(path)};
	}

	// Sets the scalar a member path names below root from text: a number,
	// a bool, or an enum by its name or its code.
	void setText(const Nodes& nodes, const std::vector<Step>& steps, const QString& path,
	             const QString& text)
	{
		const auto node = walk(nodes, steps);
		const auto info = node ? nodes.info(*node) : insp::Result<insp::NodeInfo>{};
		if (!info)
			throw Failure{exitRefused, QStringLiteral("%1: no such member or element").arg(path)};
		if (info.value.kind != TypeKind::Scalar && info.value.kind != TypeKind::Enum)
			throw Failure{
			    exitUsage,
			    QStringLiteral("%1 is not a single value: name one of its members").arg(path)};
		auto* bench = workbench();
		QString number = text.trimmed();
		// An enum's name as its code's bits, which the hex form takes at the
		// code's width (a signed code's bits are zero-extended).
		if (info.value.kind == TypeKind::Enum)
			for (const auto& entry : schema().enumEntries(info.value.type))
				if (QString::fromUtf8(entry.name.data(), qsizetype(entry.name.size())) == number)
					number = QStringLiteral("0x") + QString::number(entry.codeBits, 16);
		bool parsed = false;
		auto status = rt::Status::TypeMismatch;
		const auto set = [&]<class T>() {
			T value{};
			if ((parsed = parseScalar(number, value)))
				status = bench->setScalar(*node, value);
		};
		switch (info.value.code) {
			case ScalarCode::Bool:
				set.template operator()<bool>();
				break;
			case ScalarCode::U8:
				set.template operator()<std::uint8_t>();
				break;
			case ScalarCode::S8:
				set.template operator()<std::int8_t>();
				break;
			case ScalarCode::U16:
				set.template operator()<std::uint16_t>();
				break;
			case ScalarCode::S16:
				set.template operator()<std::int16_t>();
				break;
			case ScalarCode::U32:
				set.template operator()<std::uint32_t>();
				break;
			case ScalarCode::S32:
				set.template operator()<std::int32_t>();
				break;
			case ScalarCode::U64:
				set.template operator()<std::uint64_t>();
				break;
			case ScalarCode::S64:
				set.template operator()<std::int64_t>();
				break;
			case ScalarCode::F32:
				set.template operator()<float>();
				break;
			case ScalarCode::F64:
				set.template operator()<double>();
				break;
		}
		if (!parsed)
			throw Failure{exitUsage, QStringLiteral("%1: \"%2\" is not a %3")
			                             .arg(path, text, typeWords(info.value.type))};
		if (status != rt::Status::Ok)
			throw Failure{exitRefused,
			              QStringLiteral("%1: \"%2\" is not a valid value").arg(path, text)};
	}

	void requireChanges() const
	{
		if (!allowChanges_)
			throw Failure{exitUsage,
			              QStringLiteral("this changes the device: add --allow-changes")};
	}

	bool waitFor(const std::function<bool()>& done)
	{
		QElapsedTimer clock;
		clock.start();
		QEventLoop loop;
		QTimer tick;
		tick.setInterval(5);
		QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
			if (done() || clock.elapsed() > timeoutMs_ + 2000)
				loop.quit();
		});
		if (done())
			return true;
		tick.start();
		loop.exec();
		return done();
	}

	mutable qt::ConnectionSession session_;
	int timeoutMs_ = 10000;
	bool allowChanges_ = false;
};

QString csvCell(const QJsonValue& value)
{
	QString text =
	    value.isString()   ? value.toString()
	    : value.isBool()   ? (value.toBool() ? QStringLiteral("true") : QStringLiteral("false"))
	    : value.isDouble() ? QString::number(value.toDouble(), 'g', 17)
	    : value.isNull()
	        ? QString{}
	        : QString::fromUtf8(QJsonDocument(value.isObject() ? QJsonDocument(value.toObject())
	                                                           : QJsonDocument(value.toArray()))
	                                .toJson(QJsonDocument::Compact));
	if (text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('"')) ||
	    text.contains(QLatin1Char('\n')))
		text = QLatin1Char('"') + text.replace(QLatin1Char('"'), QStringLiteral("\"\"")) +
		       QLatin1Char('"');
	return text;
}

void print(const QString& text)
{
	const auto bytes = text.toUtf8();
	std::fwrite(bytes.constData(), 1, std::size_t(bytes.size()), stdout);
	std::fputc('\n', stdout);
	std::fflush(stdout);
}

void printJson(const QJsonValue& value)
{
	const auto document =
	    value.isArray() ? QJsonDocument(value.toArray()) : QJsonDocument(value.toObject());
	print(QString::fromUtf8(document.toJson(QJsonDocument::Indented)).trimmed());
}

} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	QCoreApplication::setApplicationName(QStringLiteral("telemetry-cli"));
	QCommandLineParser parser;
	parser.setApplicationDescription(QStringLiteral(
	    "List, read, write, call and watch a device over the TCP reference profile.\n\n"
	    "Commands:\n"
	    "  list                       every Field, Command and Service: path, kind, type, access\n"
	    "  read PATH...               each value; .member and [i] read part of a Field\n"
	    "  write PATH=VALUE...        writes, each read back (needs --allow-changes)\n"
	    "  call PATH [NAME=VALUE...]  runs a Command or calls a Service (needs --allow-changes)\n"
	    "  watch PATH...              reads the values again every --interval, --count times"));
	parser.addHelpOption();
	const QCommandLineOption tcp({QStringLiteral("t"), QStringLiteral("tcp")},
	                             QStringLiteral("The device's address."),
	                             QStringLiteral("host:port"));
	const QCommandLineOption timeout(QStringLiteral("timeout"),
	                                 QStringLiteral("How long a request may take, in ms (10000)."),
	                                 QStringLiteral("ms"), QStringLiteral("10000"));
	const QCommandLineOption allow(
	    QStringLiteral("allow-changes"),
	    QStringLiteral("Allow write and call, which change the device."));
	const QCommandLineOption csv(QStringLiteral("csv"),
	                             QStringLiteral("read and watch: CSV instead of JSON."));
	const QCommandLineOption interval(QStringLiteral("interval"),
	                                  QStringLiteral("watch: ms between reads (1000)."),
	                                  QStringLiteral("ms"), QStringLiteral("1000"));
	const QCommandLineOption count(QStringLiteral("count"),
	                               QStringLiteral("watch: how many times (10; 0 until stopped)."),
	                               QStringLiteral("n"), QStringLiteral("10"));
	parser.addOptions({tcp, timeout, allow, csv, interval, count});
	parser.addPositionalArgument(QStringLiteral("command"),
	                             QStringLiteral("list, read, write, call or watch"));
	parser.process(app);
	const auto arguments = parser.positionalArguments();
	const auto fail = [](const Failure& failure) {
		const auto words = (QStringLiteral("telemetry-cli: ") + failure.words).toUtf8();
		std::fprintf(stderr, "%s\n", words.constData());
		return failure.code;
	};
	if (arguments.isEmpty())
		return fail({exitUsage,
		             QStringLiteral("name a command: list, read, write, call or watch (--help)")});
	const auto command = arguments.first();
	const auto rest = arguments.mid(1);
	const auto address = parser.value(tcp);
	const auto colon = address.lastIndexOf(QLatin1Char(':'));
	bool portOk = false, numbersOk = true;
	const auto port = colon > 0 ? address.mid(colon + 1).toUShort(&portOk) : quint16(0);
	const int timeoutMs = parser.value(timeout).toInt(&numbersOk);
	if (!numbersOk || timeoutMs <= 0 || timeoutMs > 600000)
		return fail({exitUsage, QStringLiteral("--timeout takes 1 to 600000 ms")});
	if (!portOk || port == 0)
		return fail({exitUsage, QStringLiteral("give the device's address: --tcp host:port")});
	const QStringList known{QStringLiteral("list"), QStringLiteral("read"), QStringLiteral("write"),
	                        QStringLiteral("call"), QStringLiteral("watch")};
	if (!known.contains(command))
		return fail(
		    {exitUsage, QStringLiteral("\"%1\" is not a command: list, read, write, call or watch")
		                    .arg(command)});
	if (command != QStringLiteral("list") && rest.isEmpty())
		return fail({exitUsage, QStringLiteral("%1 takes at least one path").arg(command)});
	try {
		Cli cli(timeoutMs, parser.isSet(allow));
		cli.connectTo(address.left(colon), port);
		if (command == QStringLiteral("list")) {
			printJson(cli.list());
		} else if (command == QStringLiteral("read")) {
			if (parser.isSet(csv)) {
				print(QStringLiteral("path,value"));
				for (const auto& path : rest)
					print(csvCell(path) + QLatin1Char(',') + csvCell(cli.read(path)));
			} else {
				QJsonObject values;
				for (const auto& path : rest)
					values.insert(path, cli.read(path));
				printJson(values);
			}
		} else if (command == QStringLiteral("write")) {
			QJsonObject written;
			for (const auto& pair : rest) {
				const auto equals = pair.indexOf(QLatin1Char('='));
				if (equals <= 0)
					throw Failure{exitUsage, QStringLiteral("\"%1\" is not path=value").arg(pair)};
				written.insert(pair.left(equals),
				               cli.write(pair.left(equals), pair.mid(equals + 1)));
			}
			printJson(written);
		} else if (command == QStringLiteral("call")) {
			printJson(cli.call(rest.first(), rest.mid(1)));
		} else {
			bool ok = true, countOk = true;
			const int every = parser.value(interval).toInt(&ok);
			const int times = parser.value(count).toInt(&countOk);
			if (!ok || every < 0 || every > 3600000 || !countOk || times < 0)
				throw Failure{
				    exitUsage,
				    QStringLiteral("--interval takes 0 to 3600000 ms and --count 0 or more")};
			QElapsedTimer clock;
			clock.start();
			if (parser.isSet(csv)) {
				QStringList head{QStringLiteral("time_ms")};
				for (const auto& path : rest)
					head << csvCell(path);
				print(head.join(QLatin1Char(',')));
			}
			for (int done = 0; times == 0 || done < times; ++done) {
				const auto started = clock.elapsed();
				QJsonObject values;
				QStringList cells{QString::number(started)};
				for (const auto& path : rest) {
					const auto value = cli.read(path);
					values.insert(path, value);
					cells << csvCell(value);
				}
				if (parser.isSet(csv))
					print(cells.join(QLatin1Char(',')));
				else
					print(QString::fromUtf8(
					    QJsonDocument(QJsonObject{{QStringLiteral("time_ms"), double(started)},
					                              {QStringLiteral("values"), values}})
					        .toJson(QJsonDocument::Compact)));
				const auto spent = clock.elapsed() - started;
				if ((times == 0 || done + 1 < times) && every > spent)
					cli.pause(int(every - spent));
			}
		}
	} catch (const Failure& failure) {
		return fail(failure);
	}
	return 0;
}
