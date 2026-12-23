/* my_device/MyDevice.hpp on the board's real server and COBS link, HAL faked. MIT.
 *
 * Everything is found by its name in the descriptor the link gives, as a client
 * finds it, so a line added to MyDevice.hpp breaks nothing here. The same file is
 * built three times: as it is, with a slow setter, and with README.md's lines in
 * MyDevice.hpp (MY_DEVICE_README_LINES). */
#include "Harness.hpp"
#include <telemetry/encoded/Batch.hpp>
#include <telemetry/encoded/ReadMany.hpp>
#include <bit>
#include <cmath>
#include <string_view>

namespace {
namespace rt = telemetry::runtime;
constexpr std::uint32_t slowMs = TELEMETRY_NUCLEO_SLOW_SETTER_MS;

// One pass of main.cpp's loop at a time; every request is answered after it.
struct Client {
	Harness h;
	std::uint32_t session = 0, requestId = 0;
	std::array<std::byte, 8192> descriptor{}; // the schema's names are read from here
	std::array<rt::RuntimeType, 64> types{};
	std::array<rt::RuntimeMember, 64> members{};
	std::array<rt::RuntimeEnumEntry, 64> enums{};
	std::array<rt::RuntimeCatalog, 32> catalogs{};
	std::array<rt::RuntimeEndpoint, 64> endpoints{};
	rt::RuntimeSchemaWorkspace workspace{types, members, enums, catalogs, endpoints};
	rt::RuntimeSchema schema; // lives in the workspace

	struct Reply {
		ew::Header header{};
		std::array<std::byte, 64> value{};
		std::size_t bytes = 0;

		template<class T>
		T as() const
		{
			CHECK(bytes == sizeof(T));
			std::array<std::byte, sizeof(T)> raw{};
			std::memcpy(raw.data(), value.data(), sizeof(T));
			return std::bit_cast<T>(raw); // the checks run on little-endian hosts
		}
	};

	void connect(std::uint32_t chosen)
	{
		open(h, chosen);
		session = chosen;
		requestId = 0;
		const auto parsed = rt::RuntimeSchema::parse(readFile(0, descriptor), workspace);
		CHECK(bool(parsed));
		schema = parsed.schema;
	}

	Input readFile(resource::FileIndex index, std::span<std::byte> file)
	{
		std::size_t size = 0;
		for (;;) {
			std::array<std::byte, 32> request{};
			const auto built = rc::makeRead(request, index, size);
			h.request(Input{request}.first(built.written));
			const auto packet = h.reply();
			const auto reply = rc::parseRead(input(packet));
			CHECK(reply && reply.response.status == resource::Status::Ok);
			CHECK(size + reply.response.data.size() <= file.size());
			std::memcpy(file.data() + size, reply.response.data.data(), reply.response.data.size());
			size += reply.response.data.size();
			if (reply.response.eof)
				return file.first(size);
		}
	}

	std::span<const std::byte> frame(std::span<std::byte> to, ew::Operation operation,
	                                 std::uint32_t endpoint, Input payload = {},
	                                 std::uint32_t replyBytes = 0)
	{
		ew::Header header{};
		header.operation = operation;
		header.session = session;
		header.requestId = ++requestId;
		header.endpoint = endpoint;
		header.expectedResponseBytes = replyBytes;
		const auto built = ew::write(to, header, payload);
		CHECK(bool(built));
		return std::span<const std::byte>{to}.first(built.written);
	}

	Reply answer()
	{
		const auto packet = h.reply();
		const auto parsed = ew::parse(input(packet));
		CHECK(parsed && parsed.header.reply && parsed.header.requestId == requestId);
		Reply reply{.header = parsed.header, .bytes = parsed.payload.size()};
		CHECK(reply.bytes <= reply.value.size());
		std::memcpy(reply.value.data(), parsed.payload.data(), reply.bytes);
		return reply;
	}

	const rt::RuntimeEndpoint& field(std::string_view path)
	{
		const auto* found = schema.findEndpoint(path);
		CHECK(found && found->category == telemetry::descriptor::Category::Field);
		return *found;
	}

	const rt::RuntimeEndpoint& command(std::string_view path)
	{
		const auto* found = schema.findEndpoint(path);
		CHECK(found && found->category == telemetry::descriptor::Category::Command);
		return *found;
	}

	template<class T>
	T read(std::string_view path)
	{
		std::array<std::byte, 64> request{};
		h.request(frame(request, ew::Operation::FieldRead, field(path).id, {}, sizeof(T)));
		const auto reply = answer();
		CHECK(reply.header.dispatch == 0);
		return reply.as<T>();
	}

	template<class T>
	std::span<const std::byte> writeFrame(std::span<std::byte> to, std::string_view path, T value)
	{
		const auto bytes = std::bit_cast<std::array<std::byte, sizeof(T)>>(value);
		return frame(to, ew::Operation::FieldWrite, field(path).id, bytes);
	}

	template<class T>
	telemetry::WriteResult write(std::string_view path, T value)
	{
		std::array<std::byte, 64> request{};
		h.request(writeFrame(request, path, value));
		const auto reply = answer();
		CHECK(reply.header.dispatch == 0);
		return telemetry::WriteResult{reply.header.endpointStatus};
	}

	telemetry::CommandResult call(std::string_view path)
	{
		std::array<std::byte, 64> request{};
		h.request(frame(request, ew::Operation::Command, command(path).id));
		const auto reply = answer();
		CHECK(reply.header.dispatch == 0);
		return telemetry::CommandResult{reply.header.endpointStatus};
	}

	// The same bytes again, as a line that repeats a frame would bring them.
	void repeated(Input bytes)
	{
		h.request(bytes);
		CHECK(h.loop.step(40) == nucleo_demo::Action::Refused);
		CHECK(!h.uart.tx_busy() && !h.host.has_packet());
	}
};

bool lamp(const GPIO_TypeDef* port, std::uint16_t pin)
{
	return port->high & pin;
}

// Every declared input converted once: one finishes and the next one starts.
void convertAll()
{
	for (unsigned pass = 0; pass < 8; ++pass) {
		nucleo_demo::poll(fake::tick);
		if (fakeAdc.converting)
			fakeAdc.finish();
	}
	nucleo_demo::poll(fake::tick);
}

void filesAndLimits(Client& client)
{
	auto& h = client.h;
	std::array<std::byte, 32> request{};
	const auto list = rc::makeList(request, 0);
	h.request(Input{request}.first(list.written));
	{
		const auto packet = h.reply();
		const auto reply = rc::parseList(input(packet));
		CHECK(reply && reply.response.paths.size() == 5 && reply.response.eof);
		auto path = reply.response.paths.begin();
		CHECK(*path++ == "/telemetry/descriptor.bin");
		CHECK(*path++ == "/telemetry/session.bin");
		CHECK(*path++ == "/telemetry/read-many.bin");
		CHECK(*path++ == "/telemetry/batch.bin");
		CHECK(*path == "/device/version.bin");
	}
	client.connect(5);
	// What the buffers of one serial frame leave after the frame's header.
	constexpr auto body = telemetry::integration::serial::maxBodyBytes - ew::headerBytes;
	std::array<std::byte, 64> file{};
	const auto many = ew::read_many::parseCapability(client.readFile(2, file));
	CHECK(many && many.value.requestLimit == ew::read_many::maxRequestPayload &&
	      many.value.replyLimit == ew::read_many::maxReplyPayload);
	const auto batch = ew::batch::parseCapability(client.readFile(3, file));
	CHECK(batch && batch.value.requestLimit == body && batch.value.replyLimit == body);
}

void descriptor(Client& client)
{
	const auto& schema = client.schema;
	const auto chip = schema.limits("board/ChipTemperature");
	CHECK(chip && chip.value.unit == "°C" && !chip.value.hasRange());
	const auto period = schema.limits("board/BlinkPeriod");
	CHECK(period && period.value.unit == "ms" && period.value.hasRange());
	const auto number = [](Input bytes) {
		std::uint32_t value = 0;
		CHECK(bytes.size() == sizeof(value));
		std::memcpy(&value, bytes.data(), sizeof(value));
		return value;
	};
	CHECK(number(period.value.low) == 100 && number(period.value.high) == 5000);
	CHECK(number(period.value.defaultValue) == 500);
	(void)client.command("board/ToggleLamp");
}

// The getter gives what the last conversion left and starts nothing itself.
void temperature(Client& client)
{
	CHECK(std::isnan(client.read<float>("board/ChipTemperature")));
	fakeAdc.input[ADC_CHANNEL_TEMPSENSOR] = 1000;
	convertAll();
	const auto before = fake::tick;
	CHECK(std::abs(client.read<float>("board/ChipTemperature") - 50.0f) < 0.01f);
	fakeAdc.input[ADC_CHANNEL_TEMPSENSOR] = 1030;
	CHECK(std::abs(client.read<float>("board/ChipTemperature") - 50.0f) < 0.01f);
	convertAll();
	CHECK(std::abs(client.read<float>("board/ChipTemperature") - 60.0f) < 0.01f);
	CHECK(fake::tick == before && fake::waitedMs == 0);
	// An ADC that does not start gives no old number as a new one, and is tried again.
	do {
		fakeAdc.failNextStart = true;
		fakeAdc.finish();
		nucleo_demo::poll(fake::tick);
	} while (fakeAdc.channel != ADC_CHANNEL_TEMPSENSOR);
	CHECK(std::isnan(client.read<float>("board/ChipTemperature")));
	convertAll();
	CHECK(std::abs(client.read<float>("board/ChipTemperature") - 60.0f) < 0.01f);
	CHECK(client.write("board/ChipTemperature", 20.0f) == telemetry::WriteResult::ReadOnly);
}

void greenLampFollows(std::uint32_t period)
{
	for (std::uint32_t at = 0; at < 2 * period; at += 10) {
		nucleo_demo::poll(at);
		CHECK(lamp(GPIOD, GPIO_PIN_10) == (at % period < period / 2));
	}
}

void settingInAndOutOfRange(Client& client)
{
	CHECK(client.read<std::uint32_t>("board/BlinkPeriod") == 500);
	greenLampFollows(500);
	std::uint32_t runs = client.read<std::uint32_t>("board/BlinkPeriodWrites");
	CHECK(runs == 0);
	for (const std::uint32_t taken : {100u, 5000u, 200u}) {
		const auto waited = fake::waitedMs;
		CHECK(client.write("board/BlinkPeriod", taken) == telemetry::WriteResult::Applied);
		CHECK(fake::waitedMs - waited == slowMs);
		CHECK(client.read<std::uint32_t>("board/BlinkPeriod") == taken);
		CHECK(client.read<std::uint32_t>("board/BlinkPeriodWrites") == ++runs);
	}
	greenLampFollows(200);
	for (const std::uint32_t refused : {0u, 99u, 5001u, UINT32_MAX}) {
		const auto waited = fake::waitedMs;
		CHECK(client.write("board/BlinkPeriod", refused) == telemetry::WriteResult::InvalidValue);
		CHECK(fake::waitedMs == waited);
		CHECK(client.read<std::uint32_t>("board/BlinkPeriod") == 200);
		CHECK(client.read<std::uint32_t>("board/BlinkPeriodWrites") == runs);
	}
}

void commandOncePerRequest(Client& client)
{
	const auto runs = client.read<std::uint32_t>("board/ToggleLampRuns");
	nucleo_demo::poll(fake::tick);
	const bool was = lamp(GPIOD, GPIO_PIN_13);
	std::array<std::byte, 64> request{};
	const auto bytes =
	    client.frame(request, ew::Operation::Command, client.command("board/ToggleLamp").id);
	client.h.request(bytes);
	const auto reply = client.answer();
	CHECK(reply.header.dispatch == 0 &&
	      reply.header.endpointStatus == std::uint8_t(telemetry::CommandResult::Executed));
	nucleo_demo::poll(fake::tick);
	CHECK(lamp(GPIOD, GPIO_PIN_13) == !was);
	client.repeated(bytes);
	nucleo_demo::poll(fake::tick);
	CHECK(lamp(GPIOD, GPIO_PIN_13) == !was);
	CHECK(client.read<std::uint32_t>("board/ToggleLampRuns") == runs + 1);
	CHECK(client.call("board/ToggleLamp") == telemetry::CommandResult::Executed);
	CHECK(client.read<std::uint32_t>("board/ToggleLampRuns") == runs + 2);
}

// The cable goes while the setter works: the device has taken the write, its
// reply reaches nobody, and the next connection finds it done once.
void replyLost(Client& client)
{
	const auto runs = client.read<std::uint32_t>("board/BlinkPeriodWrites");
	const auto waited = fake::waitedMs;
	std::array<std::byte, 64> request{};
	const auto bytes = client.writeFrame(request, "board/BlinkPeriod", std::uint32_t{750});
	client.h.request(bytes);
	CHECK(client.h.loop.step(50) == nucleo_demo::Action::Dispatched);
	CHECK(fake::waitedMs - waited == slowMs);
	CHECK(client.h.loop.step(51) == nucleo_demo::Action::Sent);
	client.h.uart.borrowed = {}; // nobody listens; the UART finishes all the same
	client.h.uart.busy = false;
	client.h.board.poll(52);
	CHECK(!client.h.host.has_packet());
	client.repeated(bytes);
	client.connect(client.session + 1);
	CHECK(client.read<std::uint32_t>("board/BlinkPeriod") == 750);
	CHECK(client.read<std::uint32_t>("board/BlinkPeriodWrites") == runs + 1);
	// The old connection's frame means nothing to the new one.
	client.repeated(bytes);
	CHECK(client.read<std::uint32_t>("board/BlinkPeriodWrites") == runs + 1);
}

#if MY_DEVICE_README_LINES
// What README.md's lines promise, once they stand in MyDevice.hpp.
void readmeLines(Client& client)
{
	fake::tick = 61000;
	CHECK(client.read<std::uint32_t>("board/Uptime") == 61);
	CHECK(GPIOC->analog == GPIO_PIN_0);
	fakeAdc.input[ADC_CHANNEL_10] = 4095;
	convertAll();
	CHECK(std::abs(client.read<float>("board/Light") - 3.3f) < 0.001f);
	fakeAdc.input[ADC_CHANNEL_10] = 0;
	convertAll();
	CHECK(client.read<float>("board/Light") == 0.0f);
	CHECK(std::abs(client.read<float>("board/ChipTemperature") - 60.0f) < 0.01f);
	const auto light = client.schema.limits("board/Light");
	CHECK(light && light.value.unit == "V");
	CHECK(client.read<float>("board/WarnAbove") == 40.0f && lamp(GPIOB, GPIO_PIN_7));
	CHECK(client.write("board/WarnAbove", 80.0f) == telemetry::WriteResult::Applied);
	nucleo_demo::poll(fake::tick);
	CHECK(!lamp(GPIOB, GPIO_PIN_7));
	for (const float refused : {-1.0f, 100.5f, std::numeric_limits<float>::quiet_NaN()})
		CHECK(client.write("board/WarnAbove", refused) == telemetry::WriteResult::InvalidValue);
	CHECK(client.read<float>("board/WarnAbove") == 80.0f);
	CHECK(client.read<std::uint32_t>("board/ToggleLampRuns") != 0);
	CHECK(client.call("board/ClearCounts") == telemetry::CommandResult::Executed);
	CHECK(client.read<std::uint32_t>("board/ToggleLampRuns") == 0);
	CHECK(client.read<std::uint32_t>("board/BlinkPeriodWrites") == 0);
}
#endif

Client client; // no heap, and too large for a small stack
} // namespace

int main()
{
	nucleo_demo::begin();
	CHECK((GPIOD->outputs & (GPIO_PIN_10 | GPIO_PIN_13)) == (GPIO_PIN_10 | GPIO_PIN_13));
	filesAndLimits(client);
	descriptor(client);
	temperature(client);
	settingInAndOutOfRange(client);
	commandOncePerRequest(client);
	replyLost(client);
#if MY_DEVICE_README_LINES
	readmeLines(client);
#endif
	std::printf("NUCLEO MyDevice checks=%u passed, slow setter %u ms, hardware=0\n", checks,
	            slowMs);
}
