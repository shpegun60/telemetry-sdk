// The device behind the ports of the serial checks. MIT.
#include "MeasuringDevice.hpp"
#include <integration/telemetry/v3/ValuesFile.hpp>
#include <resource/BytesFile.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <array>
#include <string_view>

namespace {
float voltage = 230.0f;
std::uint64_t counter = 0;
constexpr telemetry::Model model{telemetry::group("measure", telemetry::field("Voltage", voltage),
                                                  telemetry::field("Counter", counter))};
constexpr telemetry::descriptor::Descriptor descriptor{model};
constexpr auto packed = telemetry::descriptor::packDescriptor<descriptor>();
alignas(std::max_align_t) std::array<std::byte, model.maxScratch()> scratch{};
telemetry::Workspace workspace{scratch};
const resource::telemetry::v3::ValuesFile values{descriptor, workspace};
constexpr std::string_view events =
    "time_ms,level,event,value\n0,INFO,started,220\n250,INFO,sample,227\n";
const resource::BytesFile file{std::as_bytes(std::span<const char>(events))};
} // namespace

serial_bench::Served measuringDevice()
{
	return {.model = model.view(),
	        .workspace = &workspace,
	        .descriptor = packed,
	        .fingerprint = descriptor.fingerprint(),
	        .files = {resource::file("/telemetry/values.bin", values),
	                  resource::file("/logs/events.csv", file),
	                  resource::file("/config/settings.csv", file),
	                  resource::file("/data/capture.bin", file),
	                  resource::file("/readme.txt", file)},
	        .tick = [] {
		        ++counter;
	        }};
}

serial_bench::Served filesOnlyDevice()
{
	static constexpr auto damaged = [] {
		auto bytes = packed;
		bytes[0] = std::byte{0x7f};
		return bytes;
	}();
	auto served = measuringDevice();
	served.descriptor = damaged;
	return served;
}
