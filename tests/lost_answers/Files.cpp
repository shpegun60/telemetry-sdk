// Whole files over a line that damages a byte in a hundred thousand: here a mistake
// would be silent, so every byte is looked at. MIT.
#include "Bench.hpp"
#include "Device.hpp"

#include <integration/files/Client.hpp>

namespace lost_answers {
namespace files = telemetry::integration::files;

void checkFiles()
{
	constexpr unsigned count = 100;
	constexpr double damage = 1e-5;
	Bench bench;
	unsigned damaged = 0, asked = 0, proved = 0;
	for (unsigned seed = 1; seed <= count; ++seed) {
		// Other bytes each time, on the same connection: what one file leaves behind, the
		// next one has to bear.
		bench.play({.damage = damage, .seed = seed});
		std::size_t at = 0;
		bool same = true;
		const auto sink = [&](cl::Input piece) noexcept {
			for (const auto byte : piece)
				same = same && at < logBytes && byte == logByte(at++);
			return true;
		};
		files::FileReader<qt::ConnectionSession, decltype(sink)> reader(bench.session, sink);
		const auto what = "the file with seed " + std::to_string(seed);
		CHECK(reader.start(logFile) == cl::Status::Ok, what + " was not begun");
		CHECK(await(
		          [&] {
			          (void)reader.poll();
			          return reader.finished();
		          },
		          60000, Loop::Runs),
		      what + " came to no end");
		CHECK(reader.state() == files::ReadState::Complete && same && at == logBytes,
		      what + ": " + std::to_string(at) + " bytes, " + (same ? "the same" : "another"));
		CHECK(bench.session.ready(), what + ": the connection ended");
		if (!bench.session.ready())
			return;
		const auto seen = bench.line->seen();
		damaged += seen.damagedBytes;
		asked += seen.requests;
		proved += seen.probeAnswers;
	}
	CHECK(bench.session.lostAnswers() >= proved / 2 && bench.session.lostAnswers() <= proved,
	      "the session counted " + std::to_string(bench.session.lostAnswers()));
	// 67 KB each: about two in three meet a damaged byte.
	CHECK(damaged > 30 && proved > 20, "a line that damaged " + std::to_string(damaged) +
	                                       " bytes and lost " + std::to_string(proved) +
	                                       " answers");
	std::printf("files: %u of 64 KiB, %u bytes damaged, %u requests, %u probes answered\n", count,
	            damaged, asked, proved);
}
} // namespace lost_answers
