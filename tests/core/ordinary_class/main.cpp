// Every binding of Shapes.hpp called by path and through encoded bytes: a setter
// that returns nothing answers Applied, and a read shows what it kept. With an
// argument the program lets an exception leave a bound function: the thunks are
// noexcept, so it must end in std::terminate. MIT.
#include "Shapes.hpp"
#include <telemetry/descriptor/Descriptor.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <string_view>

namespace {
using namespace shapes;
using WR = ts::WriteResult;
using CR = ts::CommandResult;
unsigned checks = 0, failures = 0;

void check(bool ok, int line)
{
	++checks;
	if (!ok) {
		++failures;
		std::printf("Ordinary class: FAILED at line %d\n", line);
	}
}

#define CHECK(...) check(bool(__VA_ARGS__), __LINE__)

alignas(std::max_align_t) std::array<std::byte, model.maxScratch() + 16> scratch{};
ts::Workspace workspace{scratch};

template<class T>
ts::EncodedWriteResult writeBytes(std::uint32_t id, const T& value)
{
	std::array<std::byte, ts::wireSize<T>> bytes{};
	CHECK(ts::encode(value, bytes) == ts::CodecStatus::Ok);
	return ts::writeFieldEncoded(model.view(), id, bytes, workspace);
}

template<class T>
T readBytes(std::uint32_t id)
{
	std::array<std::byte, ts::wireSize<T>> bytes{};
	T value{};
	CHECK(ts::readFieldEncoded(model.view(), id, bytes, workspace).dispatch ==
	      ts::DispatchStatus::Ok);
	CHECK(ts::decode(bytes, value) == ts::CodecStatus::Ok);
	return value;
}

// One writable float Field: written and read by path, then through its bytes.
template<const auto& field>
void setter()
{
	CHECK(field.write(12.5f) == WR::Applied && field.read() && *field.read() == 12.5f);
	const auto written = writeBytes(field.id, 7.5f);
	CHECK(written.dispatch == ts::DispatchStatus::Ok && written.endpointStatus == WR::Applied);
	CHECK(readBytes<float>(field.id) == 7.5f);
}

template<const auto& command>
void executes()
{
	CHECK(command.call() == CR::Executed);
	const auto sent = ts::executeCommandEncoded(model.view(), command.id, {}, workspace);
	CHECK(sent.dispatch == ts::DispatchStatus::Ok && sent.endpointStatus == CR::Executed);
}

template<const auto& service>
void responds(float speed)
{
	const auto reply = service.call();
	CHECK(reply.hasValue() && reply.value().speed == speed);
	std::array<std::byte, ts::wireSize<Status>> bytes{};
	Status value{};
	const auto sent = ts::callServiceEncoded(model.view(), service.id, {}, bytes, workspace);
	CHECK(sent.dispatch == ts::DispatchStatus::Ok &&
	      ts::decode(bytes, value) == ts::CodecStatus::Ok && value.speed == speed);
}

template<ts::EndpointPath path>
inline constexpr auto at = ts::endpoint<model, path>;

void methods()
{
	setter<at<"motor/Speed">>();
	// It clamps and says nothing: the write is Applied, the read shows what it kept.
	CHECK(at<"motor/Speed">.write(1.0e6f) == WR::Applied && *at<"motor/Speed">.read() == 3000.0f);
	CHECK(writeBytes(at<"motor/Speed">.id, -5.0f).endpointStatus == WR::Applied &&
	      readBytes<float>(at<"motor/Speed">.id) == 0.0f);
	CHECK(at<"motor/Limits">.write(Limits{0, 100}) == WR::Applied && motor.limits().high == 100.0f);
	CHECK(writeBytes(at<"motor/Limits">.id, Limits{0, 200}).endpointStatus == WR::Applied &&
	      at<"motor/Limits">.read()->high == 200.0f);
	CHECK(at<"motor/Configure">.call(Limits{0, 300}) == CR::Executed &&
	      motor.limits().high == 300.0f);
	motor.setSpeed(20);
	responds<at<"motor/Status">>(20);
	const auto before = motor.status().starts;
	const auto since = at<"motor/Since">.call(Query{1});
	CHECK(since.hasValue() && since.value().starts == before - 1);
	CHECK(at<"motor/Clear">.call().status() == ts::ServiceStatus::Ok && motor.status().starts == 0);
	executes<at<"motor/Stop">>();
	CHECK(motor.speed() == 0.0f);
}

void ownerSlot()
{
	CHECK(at<"late/Speed">.write(1.0f) == WR::Unavailable && !at<"late/Speed">.read());
	CHECK(writeBytes(at<"late/Speed">.id, 1.0f).dispatch == ts::DispatchStatus::Unavailable);
	CHECK(at<"late/Stop">.call() == CR::Unavailable);
	late.bind(other);
	setter<at<"late/Speed">>();
	responds<at<"late/Status">>(7.5f);
	executes<at<"late/Stop">>();
	CHECK(other.speed() == 0.0f);
	late.reset();
	CHECK(at<"late/Speed">.write(1.0f) == WR::Unavailable && other.speed() == 0.0f);
}

void functionsAndCallables()
{
	setter<at<"functions/Known">>();
	setter<at<"functions/Pointer">>();
	setter<at<"functions/Checked">>();
	CHECK(at<"functions/Checked">.write(-1.0f) == WR::InvalidValue && level == 7.5f);
	CHECK(at<"functions/Slot">.write(1.0f) == WR::Unavailable && level == 7.5f);
	CHECK(writeBytes(at<"functions/Slot">.id, 1.0f).dispatch == ts::DispatchStatus::Unavailable);
	laterSetter.bind(&setLater);
	setter<at<"functions/Slot">>();
	responds<at<"functions/Status">>(7.5f);
	responds<at<"functions/StatusPointer">>(7.5f);
	executes<at<"functions/Reset">>();
	executes<at<"functions/ResetPointer">>();
	CHECK(level == 1.0f);
	setter<at<"callables/Plain">>();
	responds<at<"callables/PlainStatus">>(7.5f);
	executes<at<"callables/Reset">>();
	setter<at<"callables/Capturing">>();
	setter<at<"callables/Wrapped">>();
	responds<at<"callables/CapturingStatus">>(7.5f);
	executes<at<"callables/Stop">>();
	CHECK(other.speed() == 0.0f);
}

void variables()
{
	setter<at<"variables/Gain">>();
	CHECK(recomputed == 2);
	CHECK(at<"variables/Gain">.write(-1.0f) == WR::InvalidValue && gain == 7.5f && recomputed == 2);
	setter<at<"variables/Trim">>();
	CHECK(at<"variables/Trim">.write(-1.0f) == WR::InvalidValue && trim == 7.5f && recomputed == 4);
	CHECK(at<"variables/Samples">.write(std::uint32_t{9}) == WR::Applied && samples == 9);
	CHECK(at<"variables/Samples">.read() == std::uint32_t{9} && guard.depth == 0 &&
	      guard.taken == 2);
}

// What a host sees is the same as for a setter that returns a WriteResult.
struct Telling {
	float value = 0;

	float speed() const noexcept
	{
		return value;
	}

	ts::WriteResult setSpeed(float next) noexcept
	{
		value = next;
		return WR::Applied;
	}
};

struct Silent {
	float value = 0;

	float speed() const noexcept
	{
		return value;
	}

	void setSpeed(float next) noexcept
	{
		value = next;
	}
};

inline Telling telling;
inline Silent silent;
constexpr ts::Model tellingModel{
    ts::group("m", ts::field<&Telling::speed, &Telling::setSpeed>("Speed", telling))};
constexpr ts::Model silentModel{
    ts::group("m", ts::field<&Silent::speed, &Silent::setSpeed>("Speed", silent))};
static_assert(ts::descriptor::Descriptor{tellingModel}.fingerprint() ==
              ts::descriptor::Descriptor{silentModel}.fingerprint());

#if defined(__cpp_exceptions) && TELEMETRY_REQUIRE_NOEXCEPT == 0
struct Broken {
	float speed() const
	{
		return 0;
	}

	void setSpeed(float)
	{
		throw 1;
	}

	void stop()
	{
		throw 2;
	}
};

inline Broken broken;
constexpr ts::Model brokenModel{
    ts::group("m", ts::field<&Broken::speed, &Broken::setSpeed>("Speed", broken),
              ts::command<&Broken::stop>("Stop", broken))};

// Ends with 3 when std::terminate was reached, 4 when the exception came back.
int leave(std::string_view how)
{
	std::set_terminate([] {
		std::puts("terminated");
		std::fflush(stdout);
		std::_Exit(3);
	});
	try {
		if (how == "native")
			(void)ts::endpoint<brokenModel, "m/Speed">.write(1.0f);
		else if (how == "encoded") {
			std::array<std::byte, 4> bytes{};
			(void)ts::writeFieldEncoded(brokenModel.view(), ts::idOf<brokenModel, "m/Speed">(),
			                            bytes, workspace);
		} else
			(void)ts::endpoint<brokenModel, "m/Stop">.call();
	} catch (...) {
	}
	return 4;
}
#else
int leave(std::string_view)
{
	return 5;
}
#endif
} // namespace

// A range in front of a setter that returns nothing: what is outside is refused
// before the class hears of it.
void setting()
{
	constexpr const auto& speed = at<"kept/Speed">;
	setter<at<"kept/Speed">>();
	const auto starts = other.status().starts;
	CHECK(speed.write(101.0f) == WR::InvalidValue);
	CHECK(writeBytes(speed.id, std::numeric_limits<float>::quiet_NaN()).endpointStatus ==
	      WR::InvalidValue);
	CHECK(other.status().starts == starts && other.speed() == 7.5f);
}

int main(int argc, char** argv)
{
	if (argc > 1)
		return leave(argv[1]);
	methods();
	ownerSlot();
	functionsAndCallables();
	variables();
	setting();
	std::printf("Ordinary class: %u checks, %u failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
