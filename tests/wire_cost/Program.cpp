// The program's side of every scenario. MIT.
#include "Program.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QThread>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>

namespace wire_cost {
namespace lw = telemetry::protocol::encoded::lists;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace cl = telemetry::client;

void fail(const char* file, int line, const std::string& what)
{
	std::fprintf(stderr, "%s:%d: %s\n", file, line, what.c_str());
	std::exit(1);
}

namespace {
bool sleeps = true;
}

void awaitWithoutSleeping()
{
	sleeps = false;
}

bool await(const std::function<bool()>& done, int milliseconds)
{
	QElapsedTimer since;
	since.start();
	while (!done()) {
		const auto waited = since.elapsed();
		if (waited >= milliseconds)
			return false;
		QCoreApplication::processEvents();
		// An answer takes some tens of microseconds here, so this looks for it at once; what
		// takes longer is a pause of somebody's, and the processor is left alone.
		if (waited < 3 || !sleeps)
			QThread::yieldCurrentThread();
		else
			QThread::msleep(1);
	}
	return true;
}

Program::Program() = default;

bool Program::connect(std::unique_ptr<qt::SessionTransport> transport)
{
	if (!session.connectTransport(std::move(transport)))
		return false;
	(void)await([this] {
		return session.ready() || !session.connecting();
	});
	return session.ready();
}

bool Program::settle(Board& board)
{
	using Identity = qt::ConnectionSession::IdentityState;
	using Map = qt::ConnectionSession::ModbusMapState;
	// The session asks one thing after the other, each once the last is answered: it is
	// over when nothing was asked for a while.
	auto before = board.count();
	QElapsedTimer quiet;
	quiet.start();
	const bool settled = await(
	    [&] {
		    const auto now = board.count();
		    if (now.bytes() != before.bytes() || session.busy() ||
		        session.identityState() == Identity::Reading ||
		        session.modbusMapState() == Map::Reading) {
			    before = now;
			    quiet.restart();
		    }
		    return !session.ready() || quiet.elapsed() >= 50;
	    },
	    40000);
	WIRE_CHECK(settled, "the session came to no rest");
	return session.ready();
}

std::uint32_t Program::idOf(const QString& path) const
{
	const auto endpoint = session.endpoint(path);
	WIRE_CHECK(endpoint, "the device has no " + path.toStdString());
	return endpoint.id();
}

Right holds(std::function<float(std::size_t)> value)
{
	return [value = std::move(value)](std::size_t place, std::uint32_t raw) {
		return std::bit_cast<float>(raw) == value(place);
	};
}

Room roomIn(const qt::ConnectionSession& session, std::size_t values)
{
	const auto offered = session.pushCapability();
	WIRE_CHECK(offered, "the device pushes nothing");
	const bool lists = session.listCapability().has_value();
	constexpr std::size_t width = sizeof(float), framing = 6;
	auto count = std::min<std::size_t>(values, offered->maxItems);
	// States come only when a value is not well, and the device keeps room for them.
	while ((lists ? lw::mostPushBytes(lw::Mode::Every, count, count * width)
	              : 32 + 2 + count * (8 + width)) > offered->pushBytes)
		--count;
	return {count,
	        framing + (lists ? lw::pushHeaderBytes + count * width : 34 + count * (8 + width))};
}

struct Watching::State {
	enum class By {
		ReadMany,
		FieldRead,
		Batch
	};

	struct Portion {
		By by = By::ReadMany;
		std::vector<std::uint32_t> ids;
		std::size_t first = 0; // the place of its first value, or of the first whole Field
		std::size_t values = 0;
	};

	std::vector<std::uint32_t> scalars;
	std::vector<Whole> wholes;
	// Of the values within the wholes, each by its path.
	QStringList parts;
	Right right;
	std::vector<Portion> portions;
	std::size_t next = 0, pushed = 0;
	bool waiting = false, lost = false;
	std::uint64_t values = 0, pushes = 0, falseValues = 0;
	QString problem;
	qt::ConnectionSession::WatchOptions options{};

	// One scalar that came, at its place among the watched.
	void take(std::size_t at, cl::Input bytes) noexcept
	{
		++values;
		if (!right)
			return;
		std::uint32_t raw = 0;
		for (std::size_t i = 0; i < bytes.size() && i < 4; ++i)
			raw |= std::to_integer<std::uint32_t>(bytes[i]) << (8 * i);
		if (bytes.size() != 4 || !right(at, raw))
			++falseValues;
	}

	// The values of the whole Field at this place of the list.
	void takeWhole(std::size_t whole, cl::Input bytes) noexcept
	{
		std::size_t at = 0;
		for (std::size_t i = 0; i < whole; ++i)
			at += wholes[i].values;
		for (std::size_t i = 0; i < wholes[whole].values; ++i)
			take(at + i, bytes.size() < 4 * (i + 1) ? cl::Input{} : bytes.subspan(4 * i, 4));
	}
};

Watching::Watching(Program& program, std::vector<std::uint32_t> scalars, Right right)
    : program_(program), state_(std::make_shared<State>())
{
	state_->scalars = std::move(scalars);
	state_->right = std::move(right);
	plan();
}

Watching::Watching(Program& program, std::vector<Whole> wholes, Right right)
    : program_(program), state_(std::make_shared<State>())
{
	state_->wholes = std::move(wholes);
	state_->right = std::move(right);
	plan();
}

Watching::Watching(Program& program, QStringList parts, Right right)
    : program_(program), state_(std::make_shared<State>())
{
	state_->parts = std::move(parts);
	state_->right = std::move(right);
}

Watching::Watching(Program& program, Of of, std::size_t count)
    : program_(program), state_(std::make_shared<State>())
{
	if (of == Of::Scalars) {
		for (std::size_t i = 0; i < count; ++i)
			state_->scalars.push_back(
			    program.idOf(QStringLiteral("Group%1/Value%2")
			                     .arg(i / watched::groupFields)
			                     .arg(i % watched::groupFields, 2, 10, QLatin1Char('0'))));
	} else if (of == Of::Members) {
		for (std::size_t i = 0; i < count; ++i)
			state_->parts.push_back(QStringLiteral("Blocks/Block%1.M%2")
			                            .arg(i / watched::members, 2, 10, QLatin1Char('0'))
			                            .arg(i % watched::members));
		for (std::size_t i = 0; i * watched::members < count; ++i)
			state_->wholes.push_back(
			    {program.idOf(QStringLiteral("Blocks/Block%1").arg(i, 2, 10, QLatin1Char('0'))),
			     std::min(watched::members, count - i * watched::members),
			     watched::members * sizeof(float)});
	} else {
		for (std::size_t i = 0; i < count; ++i)
			state_->parts.push_back(QStringLiteral("Scope/Wave[%1]").arg(i));
		state_->wholes.push_back(
		    {program.idOf(QStringLiteral("Scope/Wave")), count, watched::elements * sizeof(float)});
	}
	state_->right = holds(watched::value);
	plan();
}

Watching::~Watching()
{
	if (state_->pushed != 0)
		program_.session.stopWatching();
}

// What is not pushed, in portions within what the device announces.
void Watching::plan()
{
	auto& state = *state_;
	state.portions.clear();
	state.next = 0;
	const auto many = program_.session.readManyCapability();
	const auto batch = program_.session.batchCapability();
	constexpr std::size_t width = sizeof(float);
	std::size_t scalarsEach = 1;
	if (many)
		scalarsEach = std::min<std::size_t>({many->itemLimit, (many->requestLimit - 2u) / 4,
		                                     (many->replyLimit - 2u) / (8 + width)});
	for (std::size_t at = state.pushed; at < state.scalars.size();) {
		const auto count = std::min(scalarsEach, state.scalars.size() - at);
		const auto first = state.scalars.begin() + std::ptrdiff_t(at);
		state.portions.push_back({many ? State::By::ReadMany : State::By::FieldRead,
		                          {first, first + std::ptrdiff_t(count)},
		                          at,
		                          count});
		at += count;
	}
	std::size_t room = 0, place = 0;
	if (!state.parts.empty() && state.pushed != 0)
		return;
	for (const auto& whole : state.wholes) {
		const auto first = place++;
		const auto needs = 12 + whole.bytes;
		auto* open = state.portions.empty() ? nullptr : &state.portions.back();
		if (batch && open && needs <= room && open->ids.size() < batch->itemLimit &&
		    2 + 8 * (open->ids.size() + 1) <= batch->requestLimit) {
			open->by = State::By::Batch;
			open->ids.push_back(whole.id);
			open->values += whole.values;
			room -= needs;
			continue;
		}
		state.portions.push_back({State::By::FieldRead, {whole.id}, first, whole.values});
		room = batch && batch->replyLimit >= 2 + needs ? batch->replyLimit - 2 - needs : 0;
	}
}

void Watching::subscribe(std::uint32_t periodMs, std::uint32_t leaseMs)
{
	auto& state = *state_;
	const auto offered = program_.session.pushCapability();
	WIRE_CHECK(offered, "the device pushes nothing");
	const auto count = state.parts.empty() ? state.scalars.size() : std::size_t(state.parts.size());
	state.pushed = roomIn(program_.session, count).values;
	WIRE_CHECK(state.parts.empty() || state.pushed == count,
	           "one push does not hold all the members or elements");
	state.options = {sw::Mode::Every, std::max(periodMs, offered->minPeriodMs), 0,
	                 std::min(leaseMs, offered->maxLeaseMs)};
	plan();
	const auto came = [this, state = state_](qint64 arrivalNs) {
		++state->pushes;
		if (onPush)
			onPush(arrivalNs);
	};
	const bool taken =
	    state.parts.empty()
	        ? program_.session.watch(
	              std::span<const std::uint32_t>(state.scalars).first(state.pushed), state.options,
	              [came, state = state_](const telemetry::integration::encoded::PushEvent& event,
	                                     qint64 arrivalNs) {
		              std::size_t at = 0;
		              for (const auto item : event.items)
			              state->take(at++, item.payload);
		              came(arrivalNs);
	              },
	              &state.problem)
	        : program_.session.watch(
	              state.parts, state.options,
	              [came,
	               state = state_](const telemetry::integration::read_many::WatchValues& values,
	                               qint64 arrivalNs) {
		              for (const auto& item : values)
			              if (item.hasValue())
				              state->take(item.index, item.value.bytes().value);
		              came(arrivalNs);
	              },
	              &state.problem);
	WIRE_CHECK(taken, "the subscription: " + state.problem.toStdString());
	// The first push is due at once, with the values as they are.
	WIRE_CHECK(await([&] {
		           return state.pushes != 0;
	           }),
	           "no push came");
}

bool Watching::submit()
{
	auto state = state_;
	if (state->portions.empty())
		return true;
	const auto& portion = state->portions[state->next];
	const auto ended = [state](const cl::ResultView& operation) noexcept {
		state->waiting = false;
		if (!operation)
			state->lost = true;
	};
	cl::Submission submitted;
	if (portion.by == State::By::ReadMany) {
		submitted = program_.session.readMany(
		    portion.ids, [state, ended, at = portion.first](const auto& result) noexcept {
			    for (std::size_t i = 0; i < result.count; ++i)
				    if (const auto& item = result.items[i]; item.hasValue())
					    state->take(at + i, item.value.bytes().value);
			    ended(result.operation);
		    });
	} else if (portion.by == State::By::FieldRead) {
		submitted = program_.session.readFieldValue(
		    portion.ids.front(),
		    [state, ended, first = portion.first](const auto& result) noexcept {
			    if (result.hasValue() && !state->wholes.empty())
				    state->takeWhole(first, result.value.bytes().value);
			    else if (result.hasValue())
				    state->take(first, result.value.bytes().value);
			    ended(result.operation);
		    });
	} else {
		std::vector<qt::ConnectionSession::BatchRequest> requests;
		for (const auto id : portion.ids)
			requests.push_back({cl::Operation::FieldRead, id, {}});
		submitted = program_.session.batch(
		    requests, [state, ended, first = portion.first](const auto& result) noexcept {
			    for (std::size_t i = 0; i < result.count; ++i)
				    if (const auto& item = result.items[i]; item.hasValue())
					    state->takeWhole(first + i, item.value.bytes().value);
			    ended(result.operation);
		    });
	}
	if (!submitted) {
		state->problem = QStringLiteral("status %1").arg(int(submitted.status));
		return false;
	}
	state->waiting = true;
	state->next = (state->next + 1) % state->portions.size();
	return true;
}

bool Watching::idle() const noexcept
{
	return !state_->waiting;
}

bool Watching::lost() const noexcept
{
	return state_->lost;
}

bool Watching::cycle()
{
	for (std::size_t i = 0; i < state_->portions.size(); ++i) {
		if (!submit())
			return false;
		WIRE_CHECK(await(
		               [this] {
			               return idle();
		               },
		               40000),
		           "a reading came to no end");
		if (lost())
			return false;
	}
	return true;
}

std::size_t Watching::portions() const noexcept
{
	return state_->portions.size();
}

std::size_t Watching::pushed() const noexcept
{
	return state_->pushed;
}

std::size_t Watching::polled() const noexcept
{
	return state_->parts.empty() ? state_->scalars.size() - state_->pushed : 0;
}

std::uint64_t Watching::values() const noexcept
{
	return state_->values;
}

std::uint64_t Watching::pushes() const noexcept
{
	return state_->pushes;
}

std::uint64_t Watching::falseValues() const noexcept
{
	return state_->falseValues;
}

const QString& Watching::problem() const noexcept
{
	return state_->problem;
}
} // namespace wire_cost
