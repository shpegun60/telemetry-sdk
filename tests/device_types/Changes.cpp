// What a device describes otherwise than before (qt/DescriptionChanges.hpp):
// every kind of change, its line in English, another product told from another
// firmware, and descriptions as large as one may be. No network.
//   changes                      the checks
//   changes <was.bin> <is.bin>   the lines, which run.py holds to the build's own
//   changes --pairs <file>       the same for each pair pairs.py made, one after another
//   changes --write <folder>     the descriptions of Devices.hpp and of this file
// MIT.
#include "Devices.hpp"
#include "Layouts.hpp"
#include <integration/qt/DescriptionChanges.hpp>
#include <telemetry/runtime/OwnedSchema.hpp>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <cstdio>
#include <limits>
#include <utility>
#include <vector>
namespace qt = telemetry::integration::qt;
using namespace Qt::StringLiterals;
using What = qt::DescriptionChange::What;

namespace {
unsigned checks = 0;

void check(bool ok, int line, const QStringList& said = {})
{
	++checks;
	if (!ok) {
		std::fprintf(stderr, "Changes check %u failed at line %d:\n%s\n", checks, line,
		             qUtf8Printable(said.join(u'\n')));
		std::exit(1);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

// One device before and after, with one change of each kind.
namespace before {
enum class Mode : std::uint8_t {
	Off,
	Auto
};

struct Channel {
	float gain = 0.5F;
	std::int16_t offset = 0;
	bool on = false;
};

struct Move {
	float x, y;
};

struct Place {
	float x = 0;
	// Not a number, and told only if its bytes change; -0 is not 0.
	float unset = std::numeric_limits<float>::quiet_NaN();
	float depth = 0;
};

inline Mode mode = Mode::Off;
inline std::array<Channel, 2> channels{};
inline Channel first{};
inline std::uint32_t rate = 100, count = 0;
inline float level = 0;
inline std::array<float, 3> steps{};
inline std::array<std::uint8_t, 12> pattern{};

inline telemetry::CommandResult go(const Move&) noexcept
{
	return telemetry::CommandResult::Executed;
}

inline telemetry::CommandResult stop() noexcept
{
	return telemetry::CommandResult::Executed;
}

inline Place where() noexcept
{
	return {};
}
} // namespace before

namespace after {
enum class Mode : std::uint8_t {
	Off,
	Auto,
	Eco = 7
};

// Another unit, a member more, one less, two in another order.
struct Channel {
	bool on = false;
	float gain = 1;
	std::uint8_t filter = 0;
};

struct Move {
	float x, y;
};

struct Place {
	float x = 0;
	float unset = std::numeric_limits<float>::quiet_NaN();
	float depth = 0;
};

inline Mode mode = Mode::Off;
inline std::array<Channel, 2> channels{};
inline Channel first{};
inline std::uint32_t rate = 100, count = 0;
inline float level = 0;
inline std::array<float, 4> steps{};
inline std::array<std::uint8_t, 12> pattern{};

inline telemetry::CommandResult go(const Move&) noexcept
{
	return telemetry::CommandResult::Executed;
}

inline telemetry::CommandResult stop(const Move&) noexcept
{
	return telemetry::CommandResult::Executed;
}

inline Place where() noexcept
{
	return {};
}
} // namespace after
} // namespace

template<>
struct telemetry::reflection::TypeReflection<before::Channel> {
	static constexpr auto name = telemetry::reflection::typeName("Channel");
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::unit("gain", "V"), telemetry::defaults("gain"));
};

template<>
struct telemetry::reflection::TypeReflection<after::Channel> {
	static constexpr auto name = telemetry::reflection::typeName("Channel");
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::unit("gain", "mV"), telemetry::defaults("gain"));
};

template<>
struct telemetry::reflection::TypeReflection<before::Mode> {
	static constexpr auto name = telemetry::reflection::typeName("Mode");
};

template<>
struct telemetry::reflection::TypeReflection<after::Mode> {
	static constexpr auto name = telemetry::reflection::typeName("Mode");
};

template<>
struct telemetry::reflection::TypeReflection<before::Move> {
	static constexpr auto name = telemetry::reflection::typeName("Move");
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("x", -1, 1));
};

template<>
struct telemetry::reflection::TypeReflection<after::Move> {
	static constexpr auto name = telemetry::reflection::typeName("Move");
	static constexpr auto limits = telemetry::memberLimits(telemetry::range("x", -2, 2));
};

template<>
struct telemetry::reflection::TypeReflection<before::Place> {
	static constexpr auto name = telemetry::reflection::typeName("Place");
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::decimals("x", 3), telemetry::range("depth", -0.0F, 1.0F),
	                            telemetry::defaults("unset"));
};

template<>
struct telemetry::reflection::TypeReflection<after::Place> {
	static constexpr auto name = telemetry::reflection::typeName("Place");
	static constexpr auto limits =
	    telemetry::memberLimits(telemetry::unit("x", "mm"), telemetry::range("depth", 0.0F, 1.0F),
	                            telemetry::defaults("unset"));
};

namespace {
constexpr std::array<std::uint8_t, 12> ones{1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
constexpr std::array<std::uint8_t, 12> oneTwo{1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1};

constexpr telemetry::Model was{
    telemetry::group("adc", telemetry::field("Channels", before::channels),
                     telemetry::field("First", before::first),
                     telemetry::field("Mode", before::mode).defaultValue(before::Mode::Off),
                     telemetry::field("Rate", before::rate).unit("Hz").range(1, 1000).step(1),
                     telemetry::field("Count", std::cref(before::count)),
                     telemetry::field("Level", before::level).range(0.1F, 1e10F).decimals(2),
                     telemetry::field("Steps", before::steps).unit("s"),
                     telemetry::field("Pattern", before::pattern).defaultValue(ones)),
    telemetry::group("move", telemetry::command<&before::go>("Go"),
                     telemetry::command<&before::stop>("Stop").ask(),
                     telemetry::service<&before::where>("Where").ask("The axis stands\u2026"))};
constexpr telemetry::Model is{
    telemetry::group("adc", telemetry::field("Channels", after::channels),
                     telemetry::field("First", after::first),
                     telemetry::field("Mode", after::mode).defaultValue(after::Mode::Auto),
                     telemetry::field("Count", after::count),
                     telemetry::field("Rate", after::rate).range(1, 2000).step(5),
                     telemetry::field("Level", after::level).unit("V").decimals(1),
                     telemetry::field("Steps", after::steps).unit("s").decimals(0),
                     telemetry::field("Pattern", after::pattern).defaultValue(oneTwo)),
    telemetry::group("move", telemetry::command<&after::go>("Go").ask("The axis moves."),
                     telemetry::command<&after::stop>("Stop"),
                     telemetry::service<&after::where>("Where").ask())};

// Names that meet those of the generated class.
constexpr telemetry::Model awkward{
    telemetry::group(
        "room",
        telemetry::group("room", telemetry::field("x", before::level),
                         telemetry::group("room", telemetry::field("y", before::rate))),
        telemetry::field("In_room", before::level)),
    telemetry::group("Device", telemetry::field("read", before::level)),
    telemetry::group("QObject", telemetry::field("emit", before::level),
                     telemetry::command<&before::stop>("call"))};

template<const auto& a, const auto& b>
qt::DescriptionChanges compared()
{
	return qt::descriptionChanges(describe<a>(), describe<b>());
}

void lines(const qt::DescriptionChanges& changes, const QStringList& expected, int line)
{
	const auto said = changes.lines();
	check(said == expected && changes.problem.isEmpty(), line, said);
}

#define LINES(changes, ...) lines(changes, QStringList __VA_ARGS__, __LINE__)

void firmwares()
{
	CHECK(compared<house::right, house::right>().rows.isEmpty());
	LINES((compared<house::right, house::grown>()), {u"system/Humidity is new"_s});
	LINES((compared<house::right, house::kelvin>()),
	      {u"room/Limit is in K now, was in \u00b0C"_s,
	       u"room/Limit has the range 278 to 303 now, was 5 to 30"_s});
	LINES((compared<house::right, house::renamed>()),
	      {u"room/Temperature is gone"_s, u"room/AirTemperature is new"_s});
	LINES((compared<house::right, house::whole>()), {u"room/Limit is i32 now, was f32"_s});
	const auto row = compared<house::right, house::kelvin>().rows[0];
	CHECK(row.what == What::Unit && row.path == u"room/Limit"_s && row.was == u"\u00b0C"_s &&
	      row.is == u"K"_s);
	const auto gone = compared<house::right, house::renamed>().rows[0];
	CHECK(gone.what == What::Gone && gone.was == u"f32"_s && gone.is.isEmpty());
}

void everyKind()
{
	// A program may have kept the number of a kind: those of 1.6.0 stay.
	static_assert(int(What::Added) == 0 && int(What::Unit) == 4 && int(What::Default) == 7 &&
	              int(What::Other) == 9);
	LINES(
	    (compared<was, is>()),
	    {
	        u"adc/Channels[].gain is in mV now, was in V"_s,
	        u"adc/Channels[].gain has the default 1 now, was 0.5"_s,
	        u"adc/Channels[].offset is gone and stood before on"_s,
	        u"adc/Channels[].filter is new"_s,
	        u"adc/Channels has its members in the order on, gain now, was gain, on"_s,
	        u"adc/First.gain is in mV now, was in V"_s,
	        u"adc/First.gain has the default 1 now, was 0.5"_s,
	        u"adc/First.offset is gone and stood before on"_s,
	        u"adc/First.filter is new"_s,
	        u"adc/First has its members in the order on, gain now, was gain, on"_s,
	        u"adc/Mode is Off (0), Auto (1), Eco (7) now, was Off (0), Auto (1)"_s,
	        u"adc/Mode has the default Auto (1) now, was Off (0)"_s,
	        u"adc/Rate has no unit now, was in Hz"_s,
	        u"adc/Rate has the range 1 to 2000 now, was 1 to 1000"_s,
	        u"adc/Rate has the step 5 now, was 1"_s,
	        u"adc/Count is read and written now, was only read"_s,
	        u"adc/Level is in V now, had no unit"_s,
	        u"adc/Level has no range now, was 0.1 to 1e+10"_s,
	        u"adc/Level is shown with 1 decimal now, was with 2 decimals"_s,
	        u"adc/Steps is f32[4] now, was f32[3]"_s,
	        u"adc/Steps is shown with 0 decimals now, had no number of decimals"_s,
	        u"adc/Pattern has the default 2 at [9] now, was 1 at [9]"_s,
	        u"move/Go asks before it runs now: \"The axis moves.\""_s,
	        u"move/Go.x has the range -2 to 2 now, was -1 to 1"_s,
	        u"move/Stop is a Command that takes Move now, was a Command"_s,
	        u"move/Stop does not ask before it runs now"_s,
	        u"move/Where asks without a sentence before it runs now, was \"The axis stands\u2026\""_s,
	        u"move/Where.x (its answer) is in mm now, had no unit"_s,
	        u"move/Where.x (its answer) has no number of decimals now, was with 3 decimals"_s,
	        u"move/Where.depth (its answer) has the range 0 to 1 now, was -0 to 1"_s,
	        u"the same things stand in the order ..., adc/Count, adc/Rate, ... (11 things) now, "
	        u"was ..., adc/Rate, adc/Count, ... (11 things)"_s,
	    });
	CHECK(!compared<was, is>().otherDevice);
	const auto back = compared<is, was>();
	const auto lines = back.lines();
	CHECK(
	    lines.contains(u"move/Go does not ask before it runs now"_s) &&
	    lines.contains(u"move/Stop asks before it runs now"_s) &&
	    lines.contains(
	        u"move/Where asks \"The axis stands\u2026\" before it runs now, was without a sentence"_s));
	for (const auto& row : back.rows)
		CHECK(row.what != What::Ask || row.path != u"move/Where"_s ||
		      (row.was == u"yes"_s && row.is == u"\"The axis stands\u2026\""_s));
}

// The same names over other bytes. Each side is read by its own sizes, and a default that
// reads as it did is no change: the type has its row already.
void otherLayouts()
{
	LINES((compared<layouts::was, layouts::is>()),
	      {
	          u"ways/Slow is u8 now, was u16"_s,
	          u"ways/Fast is u8 now, was u16"_s,
	          u"ways/Speed is u8 now, was u16"_s,
	          u"ways/Turn is i16 now, was i8"_s,
	          u"ways/Parts[].spare is gone"_s,
	          u"ways/Grid is u8 now, was u16"_s,
	          u"ways/Grid has the default Fast (1) at [9][11] now, was Slow (0) at [9][11]"_s,
	          u"ways/Holder.speed is u8 now, was u16"_s,
	          u"ways/Holder.plan has the default 2 at end now, was 1 at end"_s,
	          u"order/Gains has its members in the order Ki, Kp, Kd now, was Kp, Ki, Kd"_s,
	          u"order/Loop has its members in the order ..., Ki, Kp, ... (12 members) now, "
	          u"was ..., Kp, Ki, ... (12 members)"_s,
	          u"order/Ring.gone is gone"_s,
	          u"order/Ring.added is new and stands before second"_s,
	          u"order/Ring has its members in the order second, third, fourth, fifth, ... "
	          u"(9 members) now, was first, second, third, fourth, ... (9 members)"_s,
	          u"order/Tail has its members in the order ..., ninth, eighth (9 members) now, "
	          u"was ..., eighth, ninth (9 members)"_s,
	      });
	LINES((compared<layouts::is, layouts::was>()),
	      {
	          u"ways/Slow is u16 now, was u8"_s,
	          u"ways/Fast is u16 now, was u8"_s,
	          u"ways/Speed is u16 now, was u8"_s,
	          u"ways/Turn is i8 now, was i16"_s,
	          u"ways/Parts[].spare is new"_s,
	          u"ways/Grid is u16 now, was u8"_s,
	          u"ways/Grid has the default Slow (0) at [9][11] now, was Fast (1) at [9][11]"_s,
	          u"ways/Holder.speed is u16 now, was u8"_s,
	          u"ways/Holder.plan has the default 1 at end now, was 2 at end"_s,
	          u"order/Gains has its members in the order Kp, Ki, Kd now, was Ki, Kp, Kd"_s,
	          u"order/Loop has its members in the order ..., Kp, Ki, ... (12 members) now, "
	          u"was ..., Ki, Kp, ... (12 members)"_s,
	          u"order/Ring.added is gone and stood before second"_s,
	          u"order/Ring.gone is new"_s,
	          u"order/Ring has its members in the order first, second, third, fourth, ... "
	          u"(9 members) now, was second, third, fourth, fifth, ... (9 members)"_s,
	          u"order/Tail has its members in the order ..., eighth, ninth (9 members) now, "
	          u"was ..., ninth, eighth (9 members)"_s,
	      });
	const auto order = compared<layouts::was, layouts::is>().rows[9];
	CHECK(order.what == What::Order && order.was == u"Kp, Ki, Kd"_s && order.is == u"Ki, Kp, Kd"_s);
}

// A member that is new or gone says before which one it stands. That one may have moved by it, as gain
// has, or not, as limit has not: two are new before it, and two are gone.
void newAndGone()
{
	const auto changes = compared<places::was, places::is>();
	LINES(changes, {
	                   u"g/Set.start is gone and stood before gain"_s,
	                   u"g/Set.between is gone and stood before limit"_s,
	                   u"g/Set.end is gone"_s,
	                   u"g/Set.one is new and stands before limit"_s,
	                   u"g/Set.two is new and stands before limit"_s,
	                   u"g/Set.last is new"_s,
	                   u"g/Apply.more is new and stands before rate"_s,
	                   u"g/Ask.more (its answer) is new and stands before rate"_s,
	                   u"g/Fresh is new"_s,
	               });
	CHECK(changes.rows[0].standsBefore == u"gain"_s && changes.rows[2].standsBefore.isEmpty() &&
	      changes.rows[4].standsBefore == u"limit"_s && changes.rows[8].standsBefore.isEmpty());
	const qt::DescriptionChange strange{What::Added, u"g/Set.x"_s, {}, {}, false, u"a\nb"_s};
	CHECK(strange.text() == u"g/Set.x is new and stands before a\\u000ab"_s);
	// C++ may name what it gives and leave out the rest, with every warning an error.
	const qt::DescriptionChange named{.what = What::Gone, .standsBefore = u"b"_s};
	const qt::DescriptionChange whole{.what = What::Added, .path = u"g/Set.x"_s};
	CHECK(named.path.isEmpty() && named.was.isEmpty() && named.is.isEmpty() && !named.answer &&
	      whole.text() == u"g/Set.x is new"_s);
}

void anotherProduct()
{
	CHECK((compared<house::right, house::pump>().otherDevice));
	CHECK((compared<house::pump, house::right>().otherDevice));
	CHECK((!compared<house::right, house::whole>().otherDevice));
	// A group with another name takes its values along; every path of it is gone all the same.
	const auto moved = compared<house::right, house::moved>();
	CHECK(!moved.otherDevice && moved.rows.size() == 12 &&
	      moved.rows[0].text() == u"room/Temperature is gone"_s);
}

// A description made by hand: Fields of one group, each a number with a unit, and an
// array of numbers with a default.
struct Fields {
	std::uint32_t count = 0, elements = 0;
	const char* unit = "V";
	float odd = 0; // the default's element 9999
	std::uint8_t applicationTag = 0;
	std::uint8_t applicationValue = 0;
};

class Writer {
public:
	std::vector<std::byte> bytes;

	void u8(std::uint8_t value)
	{
		bytes.push_back(static_cast<std::byte>(value));
	}

	void u16(std::uint16_t value)
	{
		u8(static_cast<std::uint8_t>(value));
		u8(static_cast<std::uint8_t>(value >> 8));
	}

	void u32(std::uint32_t value)
	{
		u16(static_cast<std::uint16_t>(value));
		u16(static_cast<std::uint16_t>(value >> 16));
	}

	void text(const std::string& value)
	{
		u32(static_cast<std::uint32_t>(value.size()));
		for (const char each : value)
			u8(static_cast<std::uint8_t>(each));
	}

	void put(std::size_t at, std::uint64_t value, int size)
	{
		for (int i = 0; i < size; ++i)
			bytes[at + static_cast<std::size_t>(i)] = static_cast<std::byte>(value >> (8 * i));
	}
};

QByteArray made(const Fields& fields)
{
	Writer out;
	out.bytes.resize(64);
	const auto record = [&](std::uint8_t kind, bool attributes, auto payload) {
		out.u8(kind);
		out.u8(1);
		out.u16(attributes ? 1 : 0);
		const auto at = out.bytes.size();
		out.u32(0);
		payload();
		out.put(at, out.bytes.size() - at - 4, 4);
	};
	constexpr std::array<std::uint8_t, 12> sizes{0, 1, 1, 1, 2, 2, 4, 4, 8, 8, 4, 8};
	for (std::uint32_t id = 0; id != 12; ++id)
		record(1, false, [&] {
			out.u32(id);
			out.u32(id ? 1 : 0);
			out.u32(sizes[id]);
			if (id)
				out.u32(id);
		});
	if (fields.elements)
		record(1, false, [&] {
			out.u32(12);
			out.u32(4);
			out.u32(4 * fields.elements);
			out.u32(10);
			out.u32(fields.elements);
		});
	const auto catalogs = out.bytes.size();
	const auto total = fields.count + (fields.elements ? 1 : 0);
	record(2, false, [&] {
		out.u32(1);
		out.u32(0);
		out.u32(0);
		out.u32(total);
		out.text("big");
	});
	const auto endpoints = out.bytes.size();
	for (std::uint32_t i = 0; i != total; ++i)
		record(3, true, [&] {
			const bool array = i == fields.count;
			out.u32(i);
			out.u32(array ? 12 : 10);
			out.u32(1);
			out.text(array ? "Table" : "Value" + std::to_string(i));
			if (array) {
				out.u8(3);
				out.u32(4 * fields.elements);
				for (std::uint32_t k = 0; k != fields.elements; ++k)
					out.u32(std::bit_cast<std::uint32_t>(k == 9999 ? fields.odd : 0.0F));
			} else {
				const std::string unit(fields.unit);
				out.u8(2);
				out.u32(static_cast<std::uint32_t>(unit.size()) + 4);
				out.text(unit);
				if (fields.applicationTag) {
					out.u8(fields.applicationTag);
					out.u32(1);
					out.u8(fields.applicationValue);
				}
			}
		});
	std::memcpy(out.bytes.data(), "TDS3", 4);
	out.put(4, 3, 2);
	out.put(6, 1, 2);
	out.put(8, 64, 2);
	out.put(12, out.bytes.size(), 4);
	out.put(24, fields.elements ? 13 : 12, 4);
	out.put(28, 1, 4);
	out.put(32, total, 4);
	out.put(52, 64, 4);
	out.put(56, catalogs, 4);
	out.put(60, endpoints, 4);
	std::uint64_t hash = 0xcbf29ce484222325u;
	for (const auto byte : out.bytes)
		hash = (hash ^ std::to_integer<std::uint8_t>(byte)) * 0x100000001b3u;
	out.put(16, hash, 8);
	return {reinterpret_cast<const char*>(out.bytes.data()),
	        static_cast<qsizetype>(out.bytes.size())};
}

void byHand()
{
	// An application's own attribute has no words here, and is said to be another.
	const auto plain = made({.count = 1, .applicationTag = 0x40, .applicationValue = 1});
	const auto other = made({.count = 1, .applicationTag = 0x40, .applicationValue = 2});
	LINES(qt::descriptionChanges(plain, other),
	      {u"big/Value0 has another attribute of the application's own"_s});

	// As many values as a device may have, each with another unit, and a long array of
	// which one number is another.
	const auto large = made({.count = 20000, .elements = 16000, .unit = "V"});
	const auto changed = made({.count = 20000, .elements = 16000, .unit = "mV", .odd = 2.5F});
	QElapsedTimer clock;
	clock.start();
	const auto changes = qt::descriptionChanges(large, changed);
	const auto milliseconds = clock.elapsed();
	CHECK(changes.problem.isEmpty() && changes.rows.size() == 20001);
	CHECK(changes.rows[0].text() == u"big/Value0 is in mV now, was in V"_s &&
	      changes.rows.back().text() ==
	          u"big/Table has the default 2.5 at [9999] now, was 0 at [9999]"_s);
	std::printf("20000 changed values and an array of 16000 numbers: %lld ms\n",
	            static_cast<long long>(milliseconds));
	CHECK(milliseconds < 5000);
}

void notDescriptions()
{
	const auto good = describe<house::right>();
	auto cut = good;
	cut.chop(1);
	auto old = good;
	old[6] = 0;
	const auto broken = qt::descriptionChanges(good, cut);
	CHECK(broken.rows.isEmpty() && !broken.otherDevice &&
	      broken.problem.startsWith(u"it is not a description a device gives"_s));
	CHECK(qt::descriptionChanges(good, old).problem ==
	      u"Descriptor v3.0 is not supported: this SDK reads descriptor v3.1 only"_s);
	CHECK(!qt::descriptionChanges({}, good).problem.isEmpty());

	// A name may hold anything; a line is one line.
	const qt::DescriptionChange strange{What::Unit, u"a\nb/\u20ac"_s, {}, u"\u03a9"_s};
	CHECK(strange.text() == u"a\\u000ab/\u20ac is in \u03a9 now, had no unit"_s);
}

template<const auto& model>
void write(const QString& folder, const char* name)
{
	QFile file(folder + u'/' + QLatin1StringView(name));
	const auto bytes = describe<model>();
	CHECK(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
}

QByteArray content(const QString& name)
{
	QFile file(name);
	CHECK(file.open(QIODevice::ReadOnly));
	return file.readAll();
}
} // namespace

int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	const auto arguments = app.arguments();
	if (arguments.size() == 3 && arguments[1] == u"--write"_s) {
		write<house::right>(arguments[2], "right.bin");
		write<house::grown>(arguments[2], "grown.bin");
		write<house::kelvin>(arguments[2], "kelvin.bin");
		write<house::renamed>(arguments[2], "renamed.bin");
		write<house::whole>(arguments[2], "whole.bin");
		write<house::moved>(arguments[2], "moved.bin");
		write<house::pump>(arguments[2], "pump.bin");
		write<was>(arguments[2], "was.bin");
		write<is>(arguments[2], "is.bin");
		write<awkward>(arguments[2], "awkward.bin");
		write<layouts::was>(arguments[2], "layout_was.bin");
		write<layouts::is>(arguments[2], "layout_is.bin");
		write<places::was>(arguments[2], "places_was.bin");
		write<places::is>(arguments[2], "places_is.bin");
		return 0;
	}
	if (arguments.size() == 3 && arguments[1] == u"--pairs"_s) {
		const auto all = content(arguments[2]);
		qsizetype at = 0;
		const auto next = [&] {
			std::uint32_t size = 0;
			CHECK(at + 4 <= all.size());
			std::memcpy(&size, all.constData() + at, 4);
			CHECK(size <= std::size_t(all.size() - at - 4));
			at += 4 + qsizetype(size);
			return all.mid(at - qsizetype(size), qsizetype(size));
		};
		while (at < all.size()) {
			const auto before = next(), now = next();
			const auto changes = qt::descriptionChanges(before, now);
			std::printf("# %s\n", qUtf8Printable(changes.problem));
			for (const auto& line : changes.lines())
				std::printf("%s\n", qUtf8Printable(line));
		}
		return 0;
	}
	if (arguments.size() == 3) {
		const auto changes = qt::descriptionChanges(content(arguments[1]), content(arguments[2]));
		for (const auto& line : changes.lines())
			std::printf("%s\n", qUtf8Printable(line));
		return 0;
	}
	firmwares();
	everyKind();
	otherLayouts();
	newAndGone();
	anotherProduct();
	byHand();
	notDescriptions();
	std::printf("Changes: %u checks, 0 failures\n", checks);
	return 0;
}
