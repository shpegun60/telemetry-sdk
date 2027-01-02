// Does a value of a list ever stand under another name, or an old one for longer than a heartbeat? A
// real DeviceServer, a real COBS link each way, and a host that holds its list. Every leaf of every Field is a
// hash of its place and of the millisecond that its push carries, so each byte that comes can be
// said to be right or not. Meanwhile lists change, half of them to one of the same length, pieces
// and pushes are lost, doubled, late and damaged, the device restarts and the host begins anew. MIT.
//
//   names <pushes> <seed> [one frame damaged in so many, 20]
#include <cobs/Cobs.h>
#include <integration/serial/Profile.hpp>
#include <integration/tcp/DeviceServer.hpp>
#include <resource/protocol/Packets.hpp>
#include <telemetry/Telemetry.hpp>
#include <wire/ListWire.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <optional>
#include <random>
#include <tuple>
#include <utility>
#include <vector>

namespace {
namespace ts = telemetry;
namespace tcp = telemetry::integration::tcp;
namespace lists = telemetry::protocol::encoded::lists;
namespace sw = telemetry::protocol::encoded::subscribe;
namespace rc = resource::protocol::client;
using Input = std::span<const std::byte>;
using Bytes = std::vector<std::byte>;
using lists::Item;

// ---- What a value says ----
std::uint32_t moment = 0; // the device's millisecond as its getters run

constexpr std::uint64_t mixed(std::uint64_t x) noexcept
{
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9u;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebu;
	return x ^ (x >> 31);
}

// Some values are another one each millisecond, some now and then, some never; those of one
// struct or array each at its own pace, so that only its end may be news.
constexpr unsigned slower(std::uint32_t field, std::uint32_t at) noexcept
{
	constexpr std::array<unsigned, 5> shifts{0, 3, 6, 10, 31};
	return shifts[(field ^ (field >> 16) ^ (at * 7)) % shifts.size()];
}

constexpr std::uint64_t said(std::uint32_t field, std::uint32_t at, std::uint32_t ms) noexcept
{
	return mixed((std::uint64_t{field} << 32 | at) + 0x9e3779b97f4a7c15u) ^
	       mixed((ms >> slower(field, at)) * 0x2545f4914f6cdd1du + at);
}

enum class Way : std::uint8_t {
	North,
	East,
	South,
	West
};

template<class T>
T as(std::uint64_t value) noexcept
{
	if constexpr (std::is_same_v<T, bool>)
		return (value & 1) != 0;
	else if constexpr (std::is_same_v<T, Way>)
		return static_cast<Way>(value & 3);
	else if constexpr (std::is_same_v<T, float>)
		return std::bit_cast<float>(static_cast<std::uint32_t>(value));
	else if constexpr (std::is_same_v<T, double>)
		return std::bit_cast<double>(value);
	else
		return static_cast<T>(value);
}

template<class T>
void fill(T& into, std::uint32_t field, std::uint32_t& at) noexcept
{
	into = as<T>(said(field, at, moment));
	at += sizeof(T);
}

template<class T, std::size_t N>
void fill(std::array<T, N>& into, std::uint32_t field, std::uint32_t& at) noexcept
{
	for (auto& each : into)
		fill(each, field, at);
}

struct Inner {
	std::uint16_t Count;
	std::uint64_t Total;
};

// Its members begin at bytes that are no multiple of anything.
struct Mixed {
	std::uint8_t A;
	std::uint32_t B;
	std::uint16_t C;
	double D;
	std::array<std::uint8_t, 5> E;
	Inner F;
	float G;
	bool H;
	Way I;
	std::int16_t J;
};

void fill(Inner& into, std::uint32_t field, std::uint32_t& at) noexcept
{
	fill(into.Count, field, at);
	fill(into.Total, field, at);
}

void fill(Mixed& into, std::uint32_t field, std::uint32_t& at) noexcept
{
	fill(into.A, field, at);
	fill(into.B, field, at);
	fill(into.C, field, at);
	fill(into.D, field, at);
	fill(into.E, field, at);
	fill(into.F, field, at);
	fill(into.G, field, at);
	fill(into.H, field, at);
	fill(into.I, field, at);
	fill(into.J, field, at);
}

template<std::size_t N>
void fill(std::array<Mixed, N>& into, std::uint32_t field, std::uint32_t& at) noexcept
{
	for (auto& each : into)
		fill(each, field, at);
}

template<class T, std::uint32_t Field>
T value() noexcept
{
	T made{};
	std::uint32_t at = 0;
	fill(made, Field, at);
	return made;
}

// ---- The device's list ----
template<std::size_t Count>
struct Names {
	char text[Count][4]{};

	consteval explicit Names(char letter)
	{
		for (std::size_t i = 0; i < Count; ++i) {
			text[i][0] = letter;
			text[i][1] = static_cast<char>('0' + i / 10);
			text[i][2] = static_cast<char>('0' + i % 10);
		}
	}
};

using Scalars = std::tuple<std::uint8_t, float, std::int16_t, double, bool, std::uint32_t, Way,
                           std::int8_t, std::uint64_t, std::uint16_t, std::int32_t, std::int64_t>;
inline constexpr std::size_t scalarCount = 60, mixedCount = 12, slotCount = 4;
inline constexpr Names<scalarCount> scalarNames{'N'};
inline constexpr Names<mixedCount> mixedNames{'S'};
inline constexpr Names<slotCount> slotNames{'X'};

template<std::size_t... I>
constexpr auto scalarGroup(std::index_sequence<I...>) noexcept
{
	return ts::group(
	    "n", ts::field<&value<std::tuple_element_t<I % 12, Scalars>, I>>(scalarNames.text[I])...);
}

template<std::size_t... I>
constexpr auto mixedGroup(std::index_sequence<I...>) noexcept
{
	return ts::group("s", ts::field<&value<Mixed, 1u << 16 | I>>(mixedNames.text[I])...);
}

constexpr std::uint32_t arrayAt(std::uint32_t i) noexcept
{
	return 2u << 16 | i;
}

// Fields behind which there is nobody at times.
std::array<ts::FunctionSlot<std::uint32_t() noexcept>, slotCount> slots;

inline constexpr auto arrays =
    ts::group("a", ts::field<&value<std::array<std::uint16_t, 60>, arrayAt(0)>>("A0"),
              ts::field<&value<std::array<float, 100>, arrayAt(1)>>("A1"),
              ts::field<&value<std::array<std::uint8_t, 300>, arrayAt(2)>>("A2"),
              ts::field<&value<std::array<Mixed, 6>, arrayAt(3)>>("A3"),
              ts::field<&value<std::array<double, 32>, arrayAt(4)>>("A4"),
              ts::field<&value<std::array<std::uint32_t, 1024>, arrayAt(5)>>("A5"));

inline constexpr ts::Model model{
    scalarGroup(std::make_index_sequence<scalarCount>{}),
    mixedGroup(std::make_index_sequence<mixedCount>{}), arrays,
    ts::group("x", ts::field(slotNames.text[0], slots[0]), ts::field(slotNames.text[1], slots[1]),
              ts::field(slotNames.text[2], slots[2]), ts::field(slotNames.text[3], slots[3]))};

template<std::size_t... I>
void fillSlots(std::uint32_t there, std::index_sequence<I...>) noexcept
{
	((there >> I & 1 ? slots[I].bind(&value<std::uint32_t, 3u << 16 | I>) : slots[I].reset()), ...);
}

// The device's buffers for a request and a reply; a list that is longer comes in pieces.
#ifndef LISTS_BUFFERS
#define LISTS_BUFFERS 2048
#endif
constexpr std::size_t buffers = LISTS_BUFFERS;
using Server = tcp::DeviceServer<model, {.rxBytes = buffers,
                                         .txBytes = buffers,
                                         .pushFields = 300,
                                         .pushBytes = 2048,
                                         .partOfModel = true,
                                         .partBytes = 4096}>;
constexpr resource::FileIndex sessionFile = 1, subscribeFile = 4;
constexpr std::size_t pushBytes = 2048, maxItems = 300;

// ---- What the host knows of a Field: where its values stand ----
struct Leaf {
	std::uint32_t at, bytes;
	std::uint64_t mask;
};

void walk(const ts::TypeRegistryView& types, ts::TypeId id, std::uint32_t& at,
          std::vector<Leaf>& leaves)
{
	const auto& type = *types.find(id);
	if (type.kind == ts::TypeKind::Array) {
		for (std::uint32_t i = 0; i < type.elementCount; ++i)
			walk(types, type.relatedTypeId, at, leaves);
	} else if (type.kind == ts::TypeKind::Struct) {
		for (std::uint32_t i = 0; i < type.memberCount; ++i)
			walk(types, type.memberData[i].typeId, at, leaves);
	} else {
		const auto bits = type.wireBytes * 8;
		auto mask = bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1;
		if (type.kind == ts::TypeKind::Enum)
			mask = 3;
		else if (type.scalarCode == ts::ScalarCode::Bool)
			mask = 1;
		leaves.push_back({at, type.wireBytes, mask});
		at += type.wireBytes;
	}
}

struct Known {
	std::uint32_t id = 0, bytes = 0;
	std::vector<Leaf> leaves;
};

struct Counts {
	std::uint64_t made = 0, taken = 0, values = 0, leaves = 0;
	std::uint64_t otherList = 0, otherSession = 0, older = 0;
	std::uint64_t lost = 0, doubled = 0, late = 0, damaged = 0, dropped = 0;
	std::uint64_t lists = 0, pieces = 0, sameLength = 0, refusedRight = 0, renewals = 0,
	              restarts = 0, sessions = 0;
	// Changed on the way, and the frame's own check sum agreed; and of those the ones that the
	// stamp let through as well.
	std::array<std::uint64_t, 6> damagedSo{}, slipped{}, slippedTaken{};
	std::uint64_t givenUp = 0;
	std::uint64_t partial = 0, troubled = 0, unchanged = 0, old = 0;
	// What must be 0.
	std::uint64_t falseName = 0, falseValue = 0, length = 0, stale = 0, falseState = 0,
	              takenWrong = 0;
};

class Trial {
	using Link = cobs::Endpoint<::wire::Pool<8, 2>, telemetry::integration::serial::FrameFormat>;
	using Random = std::mt19937_64;

public:
	Trial(std::uint64_t seed, unsigned damagedOneIn) : random_(seed), damagedOneIn_(damagedOneIn)
	{
		const auto view = model.view();
		for (std::uint32_t group = 0; group < view.fieldCatalogCount; ++group)
			for (std::uint32_t i = 0; i < view.fieldTypes[group].count; ++i) {
				Known known{group << 16 | i, 0, {}};
				walk(view.types, *view.fieldTypeId(known.id), known.bytes, known.leaves);
				if (known.bytes != view.fields.find(known.id)->wireBytes)
					fail("a Field is not as long as its values");
				fields_.push_back(std::move(known));
			}
		if (!toHost_.bind(
		        [this](std::span<const std::uint8_t> bytes) noexcept {
			        sent_.assign(bytes.begin(), bytes.end());
			        return true;
		        },
		        []() noexcept {
			        return false;
		        }) ||
		    !toDevice_.bind(
		        [this](std::span<const std::uint8_t> bytes) noexcept {
			        sent_.assign(bytes.begin(), bytes.end());
			        return true;
		        },
		        []() noexcept {
			        return false;
		        }))
			fail("the links do not bind");
		for (auto* end : {&atHost_, &atDevice_}) // they only take in
			if (!end->bind(
			        [](std::span<const std::uint8_t>) noexcept {
				        return false;
			        },
			        []() noexcept {
				        return false;
			        }))
				fail("the links do not bind");
		restart();
		begin();
	}

	void run(std::uint64_t pushes)
	{
		while (counts.taken < pushes) {
			tick();
			if (one(60))
				newList();
			if (one(400))
				renew();
			if (one(3000))
				off();
			if (one(5000))
				wrongList();
			if (one(20000))
				restart(); // and the host does not know it yet
			if (one(20000) || troubles_ > 3)
				begin();
		}
	}

	Counts counts;

private:
	[[noreturn]] static void fail(const char* what)
	{
		std::printf("FAILED: %s\n", what);
		std::exit(2);
	}

	std::uint32_t pick(std::uint64_t below)
	{
		return std::uint32_t(random_() % below);
	}

	bool one(std::uint64_t in)
	{
		return random_() % in == 0;
	}

	// ---- The line: whole frames as bytes, each with its fate ----
	struct Late {
		std::uint64_t when;
		std::vector<std::uint8_t> bytes;
	};

	std::vector<std::uint8_t> framed(Link& link, Input body)
	{
		auto message = link.make_message(body.size());
		if (!message ||
		    !message.append_bytes(
		        {reinterpret_cast<const std::uint8_t*>(body.data()), body.size()}) ||
		    link.send(message) != ::wire::SendResult::Sent)
			fail("a frame could not be made");
		message = {};
		link.poll(now_);
		return sent_;
	}

	void damage(std::vector<std::uint8_t>& bytes)
	{
		++counts.damaged;
		const auto other = [this](std::uint8_t& byte) {
			byte ^= std::uint8_t(1 + pick(255));
		};
		kind_ = pick(6);
		++counts.damagedSo[kind_];
		switch (kind_) {
			case 0:
				other(bytes[pick(bytes.size())]);
				break;
			case 1: { // a burst, as a drive makes it
				const auto from = pick(bytes.size());
				const auto to = std::min<std::size_t>(from + 2 + pick(30), bytes.size());
				for (auto i = std::size_t{from}; i < to; ++i)
					bytes[i] = std::uint8_t(pick(256));
				break;
			}
			case 2: // here and there
				for (auto n = 2 + pick(3); n != 0; --n)
					other(bytes[pick(bytes.size())]);
				break;
			case 3: // cut short: it runs into what comes next
				bytes.resize(bytes.size() - 1 - pick(std::min<std::size_t>(bytes.size() - 1, 40)));
				break;
			case 4: { // some are missing in the middle
				const auto from = pick(bytes.size());
				const auto count = std::min<std::size_t>(1 + pick(30), bytes.size() - from);
				bytes.erase(bytes.begin() + from, bytes.begin() + std::ptrdiff_t(from + count));
				break;
			}
			default: // or come from nowhere
				for (auto n = 1 + pick(8); n != 0; --n)
					bytes.insert(bytes.begin() + pick(bytes.size()), std::uint8_t(pick(256)));
		}
	}

	// One frame with its fate, and those whose time has come.
	void carry(std::vector<std::uint8_t> bytes, Link& to, std::deque<Late>& late)
	{
		if (one(40)) {
			++counts.lost;
		} else {
			if (one(40)) {
				++counts.doubled;
				if (one(2)) {
					++counts.late;
					late.push_back({ticks_ + pick(300), bytes});
				} else {
					to.consume(bytes);
				}
			}
			if (one(damagedOneIn_))
				damage(bytes);
			to.consume(bytes);
		}
		deliver(to, late);
	}

	void deliver(Link& to, std::deque<Late>& late)
	{
		for (std::size_t i = late.size(); i != 0; --i) {
			auto next = std::move(late.front());
			late.pop_front();
			if (next.when <= ticks_)
				to.consume(next.bytes);
			else
				late.push_back(std::move(next));
		}
	}

	// ---- The device ----
	void restart()
	{
		++counts.restarts;
		server_ = std::make_unique<Server>();
		if (server_->fault() != tcp::DeviceServerFault::None)
			fail("the device does not begin");
		server_->accept();
		now_ = one(2) ? pick(100000) : now_; // its clock begins anew, or is what it was
	}

	// What the device does in one turn of its loop.
	void tick()
	{
		++ticks_;
		now_ += pick(25);
		if (one(50))
			fillSlots(pick(16), std::make_index_sequence<slotCount>{});
		toDevice_.poll(now_);
		toHost_.poll(now_);
		moment = now_;
		const auto out = server_->outgoing(now_, !one(8));
		if (!out.empty()) {
			if (lists::load<std::uint32_t>(out, 0) == telemetry::protocol::encoded::magic &&
			    sw::isPush(out)) {
				++counts.made;
				remember(out);
			}
			const auto bytes = framed(toHost_, out);
			server_->sent();
			carry(bytes, atHost_, lateToHost_);
		} else {
			deliver(atHost_, lateToHost_);
		}
		hear();
	}

	// What the device gets of a request, and whether it answers.
	void request(Input body)
	{
		// A delimiter first: what was cut short before ends there.
		auto bytes = framed(toDevice_, body);
		bytes.insert(bytes.begin(), 0);
		carry(bytes, atDevice_, lateToDevice_);
		while (atDevice_.has_packet()) {
			const auto packet = atDevice_.pop_packet();
			for (int i = 0; i < 4; ++i) {
				if (server_->receiveFrame(bodyOf(packet)).status != tcp::Status::Blocked)
					break;
				tick();
			}
			tick();
		}
	}

	static Input bodyOf(const Link::Packet& packet)
	{
		return {reinterpret_cast<const std::byte*>(packet.data().data()), packet.data().size()};
	}

	// ---- The host ----
	struct Mine {
		bool held = false;
		lists::Mode mode = lists::Mode::Off;
		std::vector<Item> items;
		std::vector<const Known*> fields;
		lists::Held view{};
		std::uint32_t last = 0;
		// A push was lost at that time of the device, and none that had all items came since. How
		// long an old value may stand after it.
		bool doubtful = false;
		std::uint32_t doubtfulSince = 0, mendedMs = 0;
		std::vector<Bytes> image;
	};

	void begin()
	{
		++counts.sessions;
		troubles_ = 0;
		mine_.held = false;
		const auto session = std::uint32_t(random_()) | 1;
		std::array<std::byte, 4> said{};
		lists::store<std::uint32_t>(said, 0, session);
		for (int i = 0; i < 20; ++i) {
			session_ = session;
			if (write(sessionFile, said, 4) && server_->session() == session)
				return;
		}
		fail("no session");
	}

	// A file's write, in pieces, each asked for again when its answer does not come.
	bool write(resource::FileIndex file, Input content, std::size_t piece)
	{
		for (std::size_t at = 0; at < content.size();) {
			const auto room =
			    file == subscribeFile && content.size() > lists::listHeaderBytes
			        ? lists::pieceOf((content.size() - lists::listHeaderBytes) / lists::itemBytes,
			                         at, std::max(piece, std::size_t{32}))
			        : piece;
			const auto count = std::min(room, content.size() - at);
			Bytes packet(count + 32);
			const auto built = rc::makeWrite(packet, file, at, content.subspan(at, count),
			                                 at + count == content.size());
			bool good = false;
			for (int tries = 0; tries < 6 && !good; ++tries) {
				answered_ = false;
				answer_.clear();
				request(Input(packet).first(built.written));
				for (int i = 0; i < 3 && !answered_; ++i)
					tick();
				if (!answered_)
					continue;
				const auto parsed = rc::parseWrite(answer_, count);
				if (!parsed || parsed.response.status != resource::Status::Ok)
					return false;
				// A late answer to a piece before is none to this one.
				good = parsed.response.next == at + count;
			}
			if (!good)
				return false;
			at += count;
		}
		return true;
	}

	std::vector<Item> randomItems(std::vector<const Known*>& of)
	{
		std::vector<Item> items;
		const std::size_t most = one(4) ? maxItems : 1 + pick(40);
		std::size_t budget = pushBytes - lists::pushHeaderBytes - 2;
		const Known* field = nullptr;
		while (items.size() < most) {
			if (field == nullptr || !one(3))
				field = &fields_[pick(fields_.size())];
			const auto& leaves = field->leaves;
			std::size_t from = 0, to = leaves.size();
			if (!one(3)) {
				from = pick(leaves.size());
				to = from + 1 + pick(std::min<std::size_t>(leaves.size() - from, 1 + pick(40)));
			}
			const auto first = leaves[from].at;
			const auto bytes = leaves[to - 1].at + leaves[to - 1].bytes - first;
			// Its own bytes, a bit of its presence and two of its state.
			if (bytes + 1 > budget) {
				if (items.empty() || one(2))
					continue;
				break;
			}
			budget -= bytes + 1;
			items.push_back({field->id, first, bytes});
			of.push_back(field);
		}
		return items;
	}

	// Another list of the same length, whose pushes only the stamp tells from those of the one
	// before: two items change places, all are mixed, or one gives way to one as wide.
	void sameLength(Mine& mine)
	{
		auto& items = mine.items;
		const auto swap = [&mine](std::size_t a, std::size_t b) {
			std::swap(mine.items[a], mine.items[b]);
			std::swap(mine.fields[a], mine.fields[b]);
		};
		const auto first = pick(items.size());
		switch (pick(3)) {
			case 0:
				swap(first, pick(items.size()));
				break;
			case 1:
				for (std::size_t i = items.size(); i > 1; --i)
					swap(i - 1, pick(i));
				break;
			default:
				for (int tries = 0; tries < 200; ++tries) {
					const auto& field = fields_[pick(fields_.size())];
					const auto& leaf = field.leaves[pick(field.leaves.size())];
					const auto end = leaf.at + items[first].bytes;
					const bool fits = end == field.bytes ||
					                  std::ranges::binary_search(field.leaves, end, {}, &Leaf::at);
					if (!fits || end > field.bytes)
						continue;
					items[first] = {field.id, leaf.at, items[first].bytes};
					mine.fields[first] = &field;
					break;
				}
		}
	}

	void newList()
	{
		auto& mine = mine_;
		mine.held = false;
		if (mine.items.size() > 1 && one(2)) {
			++counts.sameLength;
			sameLength(mine);
		} else {
			mine.fields.clear();
			mine.items = randomItems(mine.fields);
		}
		mine.mode = one(3) ? lists::Mode::Changed : lists::Mode::Every;
		const lists::Settings settings{0,
		                               mine.mode,
		                               std::uint16_t(mine.items.size()),
		                               10 + pick(60),
		                               mine.mode == lists::Mode::Changed ? 200 + pick(3000) : 0,
		                               20000 + pick(40000)};
		Bytes content(lists::listBytes(mine.items.size()));
		lists::writePiece(content, settings, mine.items, 0);
		mine.view = lists::hold(session_, 0, mine.items);
		mine.last = 0;
		mine.doubtful = false;
		// A heartbeat waits for the next period, and then for the transmitter.
		mine.mendedMs = settings.heartbeatMs + settings.periodMs + 400;
		mine.image.assign(mine.items.size(), {});
		// Held from the first piece on: what comes is taken by its stamp, and by nothing else.
		mine.held = true;
		++counts.lists;
		const auto piece = one(2) ? buffers - 16 : std::size_t{20} + pick(300);
		counts.pieces += (content.size() + piece - 1) / piece;
		if (!write(subscribeFile, content, piece)) {
			mine.held = false;
			++troubles_;
			++counts.givenUp;
		}
	}

	void renew()
	{
		auto& mine = mine_;
		if (!mine.held)
			return;
		std::array<std::byte, lists::renewalBytes> content{};
		lists::writeRenewal(content, 0, mine.view.crc());
		++counts.renewals;
		if (!write(subscribeFile, content, content.size()))
			newList();
	}

	void off()
	{
		mine_.held = false;
		Bytes content(lists::listHeaderBytes);
		lists::writePiece(content, {}, {}, 0);
		(void)write(subscribeFile, content, content.size());
	}

	// A part that begins or ends within a value, or lies outside: the device has to refuse it.
	void wrongList()
	{
		const auto& field = fields_[pick(fields_.size())];
		const auto& leaf = field.leaves[pick(field.leaves.size())];
		Item item{field.id, leaf.at, field.bytes - leaf.at + 1};
		if (leaf.bytes > 1 && one(2))
			item = {field.id, leaf.at + 1, leaf.bytes - 1};
		else if (leaf.bytes > 1 && one(2))
			item = {field.id, leaf.at, leaf.bytes - 1};
		else if (one(3))
			item = {field.id + 0x40000, 0, leaf.bytes};
		Bytes content(lists::listBytes(1));
		lists::writePiece(content, {0, lists::Mode::Every, 1, 50, 0, 20000}, std::span(&item, 1),
		                  0);
		mine_.held = false;
		(void)write(subscribeFile, content, content.size());
		// Asked of the device itself, for an answer that came late may be another list's.
		const auto& push = server_->push();
		if (push.active() && push.crc() == lists::hold(session_, 0, {&item, 1}).crc())
			++counts.takenWrong;
		else
			++counts.refusedRight;
	}

	void hear()
	{
		while (atHost_.has_packet()) {
			const auto packet = atHost_.pop_packet();
			const auto body = bodyOf(packet);
			if (sw::isPush(body))
				take(body);
			else if (!body.empty()) {
				answer_.assign(body.begin(), body.end());
				answered_ = true;
			}
		}
	}

	// ---- Is it right? ----
	void take(Input body)
	{
		const bool slipped = !isKnown(body);
		counts.slipped[kind_] += slipped;
		auto& mine = mine_;
		if (!mine.held)
			return;
		const auto push = lists::readPush(body, mine.view);
		if (push.taken == lists::Taken::OtherSession) {
			++counts.otherSession;
		} else if (push.taken == lists::Taken::Stamp) {
			++counts.otherList;
		} else if (!push) {
			counts.length += !slipped;
		} else if (slipped) {
			++counts.slippedTaken[kind_];
			doubt(mine, push.deviceMs);
		} else if (mine.last != 0 && std::int32_t(push.sequence - mine.last) <= 0) {
			++counts.older; // a copy that comes late, or twice
		} else {
			judge(mine, push);
		}
	}

	// A push was lost, and with it perhaps a value that is another since.
	static void doubt(Mine& mine, std::uint32_t ms)
	{
		mine.doubtful = true;
		mine.doubtfulSince = ms;
	}

	void judge(Mine& mine, const lists::Push& push)
	{
		++counts.taken;
		const bool full = push.there == mine.items.size();
		if (push.sequence != mine.last + 1)
			doubt(mine, push.deviceMs);
		mine.doubtful = mine.doubtful && !full;
		mine.last = push.sequence;
		counts.partial += !full;
		counts.troubled += (push.form & lists::withStates) != 0;
		for (const auto [i, state, bytes] : lists::PushItems(push, mine.view)) {
			++counts.values;
			const auto& field = *mine.fields[i];
			if (state != lists::State::Ok) {
				counts.falseState += field.id >> 16 != 3 || state != lists::State::Unavailable ||
				                     std::ranges::any_of(bytes, [](std::byte b) {
					                     return b != std::byte{0};
				                     });
				mine.image[i].clear();
				continue;
			}
			if (const auto wrong = differs(field, mine.items[i], bytes, push.deviceMs))
				report(mine, i, bytes, push, *wrong);
			if (mine.mode == lists::Mode::Changed)
				mine.image[i].assign(bytes.begin(), bytes.end());
		}
		if (mine.mode != lists::Mode::Changed || full)
			return;
		// What did not come has not changed, so what stands there is right. After a push that was lost
		// not at once: but when a heartbeat's time is over, whatever else went on changing.
		const bool mended = push.deviceMs - mine.doubtfulSince > mine.mendedMs;
		for (std::size_t i = 0; i < mine.items.size(); ++i) {
			if (mine.image[i].empty())
				continue;
			const bool right =
			    !differs(*mine.fields[i], mine.items[i], mine.image[i], push.deviceMs);
			counts.unchanged += right;
			counts.old += !right && mine.doubtful;
			counts.stale += !right && (!mine.doubtful || mended);
		}
	}

	std::optional<std::size_t> differs(const Known& field, const Item& item, Input bytes,
	                                   std::uint32_t ms)
	{
		auto leaf = std::ranges::lower_bound(field.leaves, item.first, {}, &Leaf::at);
		for (std::size_t at = 0; at < bytes.size(); ++leaf) {
			++counts.leaves;
			const auto right = said(field.id, leaf->at, ms) & leaf->mask;
			std::uint64_t came = 0;
			for (std::size_t b = 0; b < leaf->bytes; ++b)
				came |= std::to_integer<std::uint64_t>(bytes[at + b]) << (8 * b);
			if (came != right)
				return at;
			at += leaf->bytes;
		}
		return {};
	}

	// Whose is it? Another place's at this moment is the fault that this is all about.
	void report(const Mine& mine, std::size_t i, Input bytes, const lists::Push& push,
	            std::size_t at)
	{
		const auto& field = *mine.fields[i];
		const auto& leaf = *std::ranges::lower_bound(
		    field.leaves, mine.items[i].first + std::uint32_t(at), {}, &Leaf::at);
		std::uint64_t came = 0;
		for (std::size_t b = 0; b < leaf.bytes; ++b)
			came |= std::to_integer<std::uint64_t>(bytes[at + b]) << (8 * b);
		for (const auto& other : fields_)
			for (const auto& each : other.leaves)
				if (each.bytes == leaf.bytes &&
				    came == (said(other.id, each.at, push.deviceMs) & each.mask)) {
					if (counts.falseName++ < 5)
						std::printf("WRONG NAME: item %zu is %08x at %u, and holds %08x at %u\n", i,
						            unsigned(field.id), unsigned(leaf.at), unsigned(other.id),
						            unsigned(each.at));
					return;
				}
		if (counts.falseValue++ < 5)
			std::printf("WRONG VALUE: item %zu, %08x at %u, %u bytes\n", i, unsigned(field.id),
			            unsigned(leaf.at), unsigned(leaf.bytes));
	}

	// The pushes that the device made, by a hash: one that is not among them was changed on the
	// way, and the frame's own check sum let it through.
	static std::uint64_t hashOf(Input body) noexcept
	{
		std::uint64_t hash = body.size();
		for (; body.size() >= 8; body = body.subspan(8)) {
			std::uint64_t word = 0;
			std::memcpy(&word, body.data(), 8);
			hash = (std::rotl(hash, 23) ^ word) * 0x9e3779b97f4a7c15u;
		}
		for (const auto byte : body)
			hash =
			    (std::rotl(hash, 23) ^ std::to_integer<std::uint64_t>(byte)) * 0x9e3779b97f4a7c15u;
		return hash;
	}

	void remember(Input body)
	{
		known_[madeAt_++ % known_.size()] = hashOf(body);
	}

	bool isKnown(Input body) const
	{
		const auto hash = hashOf(body);
		for (std::size_t i = 0; i < known_.size(); ++i)
			if (known_[(madeAt_ - 1 - i) % known_.size()] == hash)
				return true;
		return false;
	}

	Random random_;
	const unsigned damagedOneIn_;
	std::size_t kind_ = 0;
	std::vector<Known> fields_;
	std::unique_ptr<Server> server_;
	Link toHost_, toDevice_, atHost_, atDevice_;
	std::vector<std::uint8_t> sent_;
	std::deque<Late> lateToHost_, lateToDevice_;
	Mine mine_;
	Bytes answer_;
	bool answered_ = false;
	std::uint32_t session_ = 0, now_ = 1000;
	std::uint64_t ticks_ = 0;
	unsigned troubles_ = 0;
	std::array<std::uint64_t, 1024> known_{};
	std::size_t madeAt_ = 0;
};
} // namespace

int main(int argc, char** argv)
{
	const auto pushes = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 100000;
	const auto seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
	const auto damaged = argc > 3 ? std::strtoul(argv[3], nullptr, 10) : 20;
	Trial trial(seed, unsigned(std::max(1ul, damaged)));
	trial.run(pushes);
	const auto& c = trial.counts;
	const auto n = [](std::uint64_t value) {
		return static_cast<unsigned long long>(value);
	};
	std::printf("seed %llu: %llu pushes made, %llu taken with %llu items of %llu values; %llu with "
	            "only what changed, %llu with states\n",
	            n(seed), n(c.made), n(c.taken), n(c.values), n(c.leaves), n(c.partial),
	            n(c.troubled));
	std::printf(
	    "  buffers of %zu bytes; %llu lists in %llu pieces, %llu of them as long as the one before, %llu renewals, %llu restarts, %llu sessions; frames lost %llu, "
	    "doubled %llu, late %llu, damaged %llu\n",
	    buffers, n(c.lists), n(c.pieces), n(c.sameLength), n(c.renewals), n(c.restarts),
	    n(c.sessions), n(c.lost), n(c.doubled), n(c.late), n(c.damaged));
	std::printf(
	    "  not taken: %llu of another list, %llu of another session, %llu older; %llu wrong "
	    "lists refused; %llu values that did not come held against what stands there, %llu of them old for a while\n",
	    n(c.otherList), n(c.otherSession), n(c.older), n(c.refusedRight), n(c.unchanged), n(c.old));
	constexpr std::array kinds{"one byte",  "a burst",      "here and there",
	                           "cut short", "some missing", "some too many"};
	std::uint64_t slipped = 0, taken = 0;
	for (std::size_t i = 0; i < kinds.size(); ++i) {
		slipped += c.slipped[i];
		taken += c.slippedTaken[i];
		std::printf("  %s: %llu frames, %llu past their check sum, %llu of those past the stamp\n",
		            kinds[i], n(c.damagedSo[i]), n(c.slipped[i]), n(c.slippedTaken[i]));
	}
	std::printf(
	    "  DAMAGED CONTENT TAKEN %llu of %llu that came past the frame's check sum; %llu lists "
	    "given up\n",
	    n(taken), n(slipped), n(c.givenUp));
	const auto wrong =
	    c.falseName + c.falseValue + c.length + c.stale + c.falseState + c.takenWrong;
	std::printf(
	    "  UNDER A WRONG NAME %llu, wrong values %llu, wrong length %llu, stale %llu, wrong "
	    "states %llu, wrong lists taken %llu\n",
	    n(c.falseName), n(c.falseValue), n(c.length), n(c.stale), n(c.falseState), n(c.takenWrong));
	std::printf("%s\n", wrong == 0 ? "Good" : "NOT GOOD");
	return wrong != 0;
}
