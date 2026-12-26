// The generated thermostat::Device over a real connection: the same answers as by
// name, one queue with it, numbers that do not fit stopped before they are sent, and
// no request at all to a device the types are not of. MIT.
#include <thermostat/Device.hpp>
#include <pump/Device.hpp>
#include "Devices.hpp"
#include <integration/qt/DeviceTypes.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <QVariantMap>
#include <algorithm>
#include <cstdio>
#include <optional>
namespace qt = telemetry::integration::qt;
using namespace Qt::StringLiterals;
using Session = qt::ConnectionSession;
using thermostat::types::house::Mode;
using thermostat::types::house::Settings;
using thermostat::types::house::Sum;

namespace {
unsigned checks = 0;
QStringList logged;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Typed check %u failed at line %d; the log: %s\n", checks, line,
		             qUtf8Printable(logged.join(u'\n')));
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

bool await(const std::function<bool()>& done, int milliseconds = 5000)
{
	QElapsedTimer deadline;
	deadline.start();
	while (!done() && deadline.elapsed() < milliseconds) {
		QCoreApplication::processEvents();
		QThread::msleep(1);
	}
	return done();
}

void settle()
{
	(void)await(
	    [] {
		    return false;
	    },
	    60);
}

void keepLog(QtMsgType, const QMessageLogContext&, const QString& text)
{
	logged.append(text);
}

void connectTo(Session& session, quint16 port)
{
	CHECK(session.connectTcpReference(u"127.0.0.1"_s, port));
	CHECK(await([&] {
		return !session.connecting() && session.identityState() != Session::IdentityState::Reading;
	}));
}

// An answer, taken once and on a later turn.
template<class T>
struct Told {
	unsigned times = 0;
	bool done = false, busy = false, refused = false, unknown = false;
	QString problem;
	std::optional<T> value;
};

template<class T, class Ask>
Told<T> answer(Ask&& ask)
{
	auto told = std::make_shared<Told<T>>();
	ask([told](const auto& answer) {
		++told->times;
		told->done = bool(answer);
		told->busy = answer.busy();
		told->refused = answer.refused();
		told->unknown = answer.unknown();
		told->problem = answer.problem();
		if constexpr (requires { answer.value(); })
			if (answer)
				told->value = answer.value();
	});
	CHECK(told->times == 0);
	CHECK(await([&] {
		return told->times != 0;
	}));
	settle();
	CHECK(told->times == 1 && told->done == told->problem.isEmpty());
	return *told;
}

// What an asker gets and what a program can hold of it.
constexpr auto nothing = [](const auto&) {
};
template<class D>
concept WritesTemperature =
    requires(const D& device, const QObject* asker) { device.room.Temperature.write(asker, 1.0F); };
template<class D>
concept WritesTemperatureByPath = requires(const D& device, const QObject* asker) {
	device.template write<"room/Temperature">(asker, 1.0F);
};
template<class D>
concept ReadsAMisspeltPath = requires(const D& device, const QObject* asker) {
	device.template read<"room/Temprature">(asker, nothing);
};
template<class D>
concept CallsAField =
    requires(const D& device, const QObject* asker) { device.template call<"room/Limit">(asker); };
template<class D>
concept UsesItRight = requires(const D& device, const QObject* asker, float value) {
	device.room.Limit.write(asker, value);
	device.template write<"room/Limit">(asker, value);
	device.template read<"room/Limit">(asker, nothing);
	device.template call<"system/Restart">(asker);
};
static_assert(UsesItRight<thermostat::Device>);
static_assert(!WritesTemperature<thermostat::Device> &&
              !WritesTemperatureByPath<thermostat::Device> &&
              !ReadsAMisspeltPath<thermostat::Device> && !CallsAField<thermostat::Device>);
static_assert(std::is_same_v<decltype(thermostat::Device::In_room::Limit)::Value, float>);
static_assert(std::is_copy_constructible_v<thermostat::Device>);

void everything()
{
	House<house::right> house;
	Session session;
	session.setTypes(u"thermostat"_s);
	connectTo(session, house.listener.port());
	CHECK(session.ready());
	const thermostat::Device device{session};
	const QObject self;

	// One value, three ways.
	const auto byName = answer<float>([&](auto done) {
		session.endpoint(u"room/Temperature"_s).read<float>(&self, std::move(done));
	});
	const auto byMember = answer<float>([&](auto done) {
		device.room.Temperature.read(&self, std::move(done));
	});
	const auto byPath = answer<float>([&](auto done) {
		device.read<"room/Temperature">(&self, std::move(done));
	});
	CHECK(byName.value == 21.5F && byMember.value == 21.5F && byPath.value == 21.5F);

	// Numbers: as they stand in the program, and of the Field's own type.
	const auto writes = [&](auto&& write) {
		CHECK(answer<int>([&](auto done) {
			      write(std::move(done));
		      }).done);
	};
	writes([&](auto done) {
		device.room.Limit.write(&self, 25.5, std::move(done));
	});
	CHECK(house::limit == 25.5F);
	writes([&](auto done) {
		device.write<"room/Limit">(&self, 24, std::move(done));
	});
	CHECK(house::limit == 24.0F);
	const int whole = 23;
	writes([&](auto done) {
		device.room.Limit.write(&self, whole, std::move(done));
	});
	CHECK(house::limit == 23.0F);
	writes([&](auto done) {
		device.system.Level.write(&self, 255, std::move(done));
	});
	writes([&](auto done) {
		device.system.Trim.write(&self, -300, std::move(done));
	});
	writes([&](auto done) {
		device.write<"system/Period">(&self, whole, std::move(done));
	});
	writes([&](auto done) {
		device.room.Heating.write(&self, false, std::move(done));
	});
	writes([&](auto done) {
		device.room.Mode.write(&self, Mode::Cooling, std::move(done));
	});
	writes([&](auto done) {
		device.room.Settings.write(&self, {21.25F, Mode::Off}, std::move(done));
	});
	writes([&](auto done) {
		device.room.Table.write(&self, {4, 3, 2, 1}, std::move(done));
	});
	CHECK(house::level == 255 && house::trim == -300 && house::period == 23 && !house::heating &&
	      house::mode == house::Mode::Cooling && house::settings.target == 21.25F &&
	      house::settings.mode == house::Mode::Off &&
	      house::table == std::array<float, 4>{4, 3, 2, 1});
	const auto settings = answer<Settings>([&](auto done) {
		device.room.Settings.read(&self, std::move(done));
	});
	CHECK(settings.value->target == 21.25F && settings.value->mode == Mode::Off);
	CHECK(answer<Mode>([&](auto done) {
		      device.room.Mode.read(&self, std::move(done));
	      }).value == Mode::Cooling);
	CHECK(answer<std::array<float, 4>>([&](auto done) {
		      device.room.Table.read(&self, std::move(done));
	      }).value == std::array<float, 4>{4, 3, 2, 1});

	// A Command and a Service.
	const auto calls = house::calls;
	writes([&](auto done) {
		device.system.Restart.call(&self, std::move(done));
	});
	writes([&](auto done) {
		device.call<"system/Restart">(&self, std::move(done));
	});
	const auto sum = answer<Sum>([&](auto done) {
		device.system.Add.call(&self, {3, 4}, std::move(done));
	});
	const auto again = answer<Sum>([&](auto done) {
		device.call<"system/Add">(&self, {30, 4}, std::move(done));
	});
	CHECK(sum.value->value == 7 && again.value->value == 34 && house::calls == calls + 4);

	// Read, change, write, straight from the answer.
	int rounds = 0;
	QStringList problems;
	std::function<void()> warmer = [&] {
		device.room.Limit.read(&self, [&](const auto& now) {
			if (!now)
				return problems.append(now.problem());
			device.room.Limit.write(&self, now.value() + 0.5F, [&](const auto& done) {
				if (!done)
					return problems.append(done.problem());
				if (++rounds != 10)
					warmer();
			});
		});
	};
	warmer();
	CHECK(await([&] {
		return rounds == 10 || !problems.isEmpty();
	}));
	CHECK(problems.isEmpty() && house::limit == 28.0F);
	CHECK(logged.isEmpty());
}

void refusals()
{
	House<house::right> house;
	Session session;
	session.setTypes(u"thermostat"_s);
	const thermostat::Device device{session};
	const QObject self;
	const auto limit = [&](auto value) {
		return answer<int>([&](auto done) {
			device.room.Limit.write(&self, value, std::move(done));
		});
	};
	auto told = limit(22.0F);
	CHECK(!told.busy && !told.refused && told.problem == u"not connected to a device"_s);

	// The object made before the device was there works once it is, and after the next connection.
	connectTo(session, house.listener.port());
	CHECK(limit(22.0F).done);
	session.disconnect();
	CHECK(!limit(22.0F).done);
	connectTo(session, house.listener.port());
	CHECK(limit(21.0F).done && house::limit == 21.0F);

	told = limit(400.0F);
	CHECK(told.refused && told.problem == u"the device does not take this value"_s);

	// One change at a time, whoever makes it.
	unsigned busy = 0, done = 0;
	const auto count = [&](const auto& answer) {
		busy += answer.busy() && answer.problem() == u"another change is still on its way"_s;
		done += bool(answer);
	};
	session.endpoint(u"room/Limit"_s).write(&self, 23, count);
	device.room.Limit.write(&self, 24.0F, count);
	CHECK(await([&] {
		return busy + done == 2;
	}));
	device.room.Limit.write(&self, 24.0F, count);
	session.endpoint(u"room/Limit"_s).write(&self, 25, count);
	CHECK(await([&] {
		return busy + done == 4;
	}));
	CHECK(busy == 2 && done == 2 && house::limit == 24.0F);
	CHECK(logged.isEmpty());

	// A number of the other sign: looked at before it is sent, and in the log once.
	settle();
	const auto asked = house.values;
	const int below = -5;
	for (int i = 0; i != 2; ++i) {
		const auto small = answer<int>([&](auto done) {
			device.system.Period.write(&self, below, std::move(done));
		});
		CHECK(!small.done && !small.busy && !small.refused &&
		      small.problem == u"-5 does not fit this Field"_s);
	}
	// A whole number that a float would round is another one.
	const int odd = 16777217;
	const auto rounded = answer<int>([&](auto done) {
		device.room.Limit.write(&self, odd, std::move(done));
	});
	CHECK(!rounded.done && rounded.problem == u"16777217 does not fit this Field"_s);
	CHECK(house.values == asked && house::period != std::uint32_t(-5));
	CHECK(logged == QStringList{u"Telemetry: \"system/Period\": -5 does not fit this Field"_s,
	                            u"Telemetry: \"room/Limit\": 16777217 does not fit this Field"_s});
	logged.clear();

	// Nobody listens; the asker is gone.
	device.room.Limit.write(&self, 400.0F);
	CHECK(await([&] {
		return !logged.isEmpty();
	}));
	CHECK(logged ==
	      QStringList{u"Telemetry: \"room/Limit\": the device does not take this value"_s});
	logged.clear();
	unsigned heard = 0;
	{
		const QObject gone;
		device.room.Limit.write(&gone, 26.0F, [&](const auto&) {
			++heard;
		});
	}
	CHECK(await([&] {
		return house::limit == 26.0F;
	}));
	settle();
	CHECK(heard == 0);

	// Cut off before the answer: it may have been done, and nothing repeats it.
	house.holds = true;
	unsigned times = 0;
	bool unknown = false;
	device.room.Limit.write(&self, 27.0F, [&](const auto& answer) {
		++times;
		unknown = answer.unknown();
	});
	CHECK(await([&] {
		return house::limit == 27.0F;
	}));
	session.disconnect();
	CHECK(await([&] {
		return times == 1;
	}));
	CHECK(unknown);
	const auto written = house::writes;
	house.holds = false;
	connectTo(session, house.listener.port());
	settle();
	CHECK(session.ready() && house::writes == written && times == 1);
	CHECK(logged.isEmpty());
}

void ofAnotherDevice()
{
	House<house::pump> cellar{{"Pump 3", "PU7", "1.5"}};
	auto session = std::make_unique<Session>();
	session->setTypes(u""_s);
	const thermostat::Device wrong{*session};
	const pump::Device right{*session};
	connectTo(*session, cellar.listener.port());
	CHECK(session->ready());
	settle();
	const QObject self;
	CHECK(answer<float>([&](auto done) {
		      right.pump.Pressure.read(&self, std::move(done));
	      }).value == house::temperature);
	const auto asked = cellar.values;
	const auto read = answer<float>([&](auto done) {
		wrong.room.Temperature.read(&self, std::move(done));
	});
	const auto call = answer<int>([&](auto done) {
		wrong.system.Restart.call(&self, std::move(done));
	});
	const auto words = u"these types are of another device than the connected one"_s;
	CHECK(!read.done && read.problem == words && !call.done && call.problem == words &&
	      cellar.values == asked);

	// It outlives its session without harm.
	session.reset();
	CHECK(answer<float>([&](auto done) {
		      right.pump.Pressure.read(&self, std::move(done));
	      }).problem == u"not connected to a device"_s);
}

// The program's own sets are there without a line, and two of them have to be told apart.
void theSets()
{
	const auto sets = qt::deviceTypes();
	CHECK(sets.size() == 2 && sets[0].name == u"pump"_s && sets[1].name == u"thermostat"_s &&
	      sets[0].descriptor == describe<house::pump>() &&
	      sets[1].descriptor == describe<house::right>());
#ifdef NDEBUG
	CHECK(sets[0].source.isEmpty() && sets[1].source.isEmpty());
#else
	CHECK(sets[1].source.endsWith(u"/thermostat/descriptor.bin"_s));
#endif
	House<house::right> house;
	Session session;
	CHECK(!session.connectTcpReference(u"127.0.0.1"_s, house.listener.port()) &&
	      session.lastError().contains(u"pump, thermostat"_s));
	session.setTypes(u"pump"_s);
	connectTo(session, house.listener.port());
	CHECK(!session.ready() && session.refusedDevice() && house.values == 0);
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	qInstallMessageHandler(keepLog);
	everything();
	refusals();
	ofAnotherDevice();
	theSets();
	std::printf("Typed: %u checks, 0 failures\n", checks);
	return 0;
}
