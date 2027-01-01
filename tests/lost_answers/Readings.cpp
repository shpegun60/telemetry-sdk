// A reading whose answer does not come: asked after, and asked again once it is
// sure that nothing will come; and never twice without need. MIT.
#include "Bench.hpp"

namespace lost_answers {
namespace {
std::string told(const std::string& what, const Kind& kind, const Seen& seen, unsigned done)
{
	return what + ", " + kind.name + ": " + std::to_string(seen.requests) + " requests, " +
	       std::to_string(seen.probes) + " probes, " + std::to_string(done) + " getters";
}

// One fault, and what it has to cost: how often the request and the probes went, and
// how often the getters ran.
struct Fault {
	const char* name;
	std::function<Fate(const Frame&)> fate;
	unsigned requests, probes, runs;
	qint64 atLeastMs, atMostMs;
};

bool first(const Frame& frame, bool toDevice, bool probe, unsigned nth = 0)
{
	return frame.toDevice == toDevice && frame.probe == probe && frame.nth == nth;
}

const Fault faults[]{
    {"the request lost",
     [](const Frame& f) {
	     return first(f, true, false) ? Fate::Lost : Fate::Passes;
     },
     2, 1, 1, 250, 900},
    {"the answer lost",
     [](const Frame& f) {
	     return first(f, false, false) ? Fate::Lost : Fate::Passes;
     },
     2, 1, 2, 250, 900},
    {"the answer and the probe lost",
     [](const Frame& f) {
	     return first(f, false, false) || first(f, true, true) ? Fate::Lost : Fate::Passes;
     },
     2, 2, 2, 1250, 1900},
    {"the answer and the probe's answer lost",
     [](const Frame& f) {
	     return first(f, false, false) || first(f, false, true) ? Fate::Lost : Fate::Passes;
     },
     2, 2, 2, 1250, 1900},
    {"the end of the request damaged",
     [](const Frame& f) {
	     return first(f, true, false) ? Fate::EndDamaged : Fate::Passes;
     },
     2, 1, 1, 250, 900},
    {"the end of the answer damaged",
     [](const Frame& f) {
	     return first(f, false, false) ? Fate::EndDamaged : Fate::Passes;
     },
     // It takes the probe's answer with it, so the second probe is the one that proves.
     2, 2, 2, 1250, 1900},
    {"the answer lost and the end of the probe damaged",
     [](const Frame& f) {
	     return first(f, false, false) ? Fate::Lost
	            : first(f, true, true) ? Fate::EndDamaged
	                                   : Fate::Passes;
     },
     2, 2, 2, 1250, 1900},
    {"the answer lost and the end of the repeat damaged",
     [](const Frame& f) {
	     return first(f, false, false)     ? Fate::Lost
	            : first(f, true, false, 1) ? Fate::EndDamaged
	                                       : Fate::Passes;
     },
     3, 2, 2, 500, 1400},
    {"the answer lost twice",
     [](const Frame& f) {
	     return first(f, false, false) || first(f, false, false, 1) ? Fate::Lost : Fate::Passes;
     },
     3, 2, 3, 500, 1400},
    {"the answer twice",
     [](const Frame& f) {
	     return first(f, false, false) ? Fate::Twice : Fate::Passes;
     },
     1, 0, 1, 0, 200},
};
} // namespace

void checkReadings()
{
	for (const auto& kind : readings()) {
		// A good line: nothing is asked after.
		{
			Bench bench;
			for (int i = 0; i < 100; ++i)
				CHECK(bench.asked(kind).good, "a reading on a good line");
			const auto seen = bench.line->seen();
			CHECK(seen.requests == 100 && seen.probes == 0 &&
			          bench.line->done().reads == 100 * kind.eachTime,
			      told("a good line", kind, seen, bench.line->done().reads));
		}

		// Each fault on a line of its own, all at once: most of it is waiting.
		struct Running {
			const Fault* fault;
			std::unique_ptr<Bench> bench;
			std::shared_ptr<Ended> ended;
		};

		std::vector<Running> running;
		for (const auto& fault : faults) {
			auto bench = std::make_unique<Bench>();
			bench->play({fault.fate, {}});
			auto ended = bench->ask(kind);
			running.push_back({&fault, std::move(bench), std::move(ended)});
		}
		for (auto& [fault, bench, ended] : running) {
			CHECK(await([&, e = ended] {
				      return e->over;
			      }),
			      "a reading came to no end");
			const auto seen = bench->line->seen();
			const auto done = bench->line->done().reads.load();
			CHECK(ended->good && seen.requests == fault->requests && seen.probes == fault->probes &&
			          done == fault->runs * kind.eachTime,
			      told(fault->name, kind, seen, done));
			CHECK(ended->tookMs >= fault->atLeastMs && ended->tookMs <= fault->atMostMs,
			      std::string(fault->name) + " took " + std::to_string(ended->tookMs) + " ms");
			// The connection is the same, and as good as before.
			CHECK(bench->session.ready() && bench->asked(kind).good &&
			          bench->line->done().reads == (fault->runs + 1) * kind.eachTime,
			      std::string("the reading after: ") + fault->name);
		}
		// Late and not lost: the getter ran once, and its value is taken.
		{
			Bench bench;
			bench.play({{}, [n = 0](const Frame& f) mutable {
				            return !f.probe && n++ == 0 ? 1000 : 0;
			            }});
			const auto late = bench.asked(kind);
			auto seen = bench.line->seen();
			CHECK(late.good && late.tookMs >= 950 && seen.requests == 1 && seen.probes == 1 &&
			          bench.line->done().reads == kind.eachTime,
			      told("1 s late", kind, seen, bench.line->done().reads));
			// The probe's answer comes behind it, while the next one is on its way.
			CHECK(bench.asked(kind).good && bench.line->done().reads == 2 * kind.eachTime,
			      "the reading after a late one");
		}
		// The same, and the answer of the next one is lost: the probe of the one before
		// proves nothing for it.
		{
			Bench bench;
			bench.play({[](const Frame& f) {
				            return first(f, false, false, 1) ? Fate::Lost : Fate::Passes;
			            },
			            [n = 0](const Frame& f) mutable {
				            return !f.probe && n++ == 0 ? 1000 : 0;
			            }});
			CHECK(bench.asked(kind).good, "a late reading");
			const auto second = bench.asked(kind);
			const auto seen = bench.line->seen();
			CHECK(second.good && second.tookMs >= 250 && seen.requests == 3 && seen.probes == 2,
			      told("lost behind a late one", kind, seen, bench.line->done().reads));
		}
		// The device is long about that probe too, so that its answer comes when the next
		// reading is already doubted: it was sent before it, and proves nothing either.
		{
			Bench bench;
			bench.play({{}, [n = 0, probes = 0](const Frame& f) mutable {
				            return f.probe ? (probes++ == 0 ? 600 : 0) : n++ == 0 ? 1000 : 0;
			            }});
			CHECK(bench.asked(kind).good && bench.asked(kind).good, "two late readings");
			const auto seen = bench.line->seen();
			CHECK(seen.requests == 2 && seen.probes == 2 &&
			          bench.line->done().reads == 2 * kind.eachTime,
			      told("a probe of the one before", kind, seen, bench.line->done().reads));
		}
		// Lost each time it is asked: three times, and then the connection ends.
		{
			Bench bench;
			bench.play({[](const Frame& f) {
				            return !f.toDevice && !f.probe ? Fate::Lost : Fate::Passes;
			            },
			            {}});
			const auto lost = bench.asked(kind);
			const auto seen = bench.line->seen();
			CHECK(!lost.good && lost.status == cl::Status::Timeout && seen.requests == 3 &&
			          seen.probes == 3 && bench.line->done().reads == 3 * kind.eachTime &&
			          lost.tookMs < 2500,
			      told("lost three times", kind, seen, bench.line->done().reads));
			CHECK(await([&] {
				      return !bench.session.ready();
			      }) &&
			          !bench.session.lastError().isEmpty(),
			      "the connection after an answer was lost three times");
		}
		// A program whose own limit is over before the first doubt: as it was.
		{
			Bench bench;
			bench.play({[](const Frame& f) {
				            return first(f, false, false) ? Fate::Lost : Fate::Passes;
			            },
			            {}});
			const auto lost = bench.asked(kind, 100);
			CHECK(!lost.good && lost.status == cl::Status::Timeout &&
			          bench.line->seen().probes == 0,
			      told("a limit of 100 ms", kind, bench.line->seen(), bench.line->done().reads));
			CHECK(await([&] {
				      return !bench.session.ready();
			      }),
			      "the connection after a limit of 100 ms");
		}
		// Over TCP nothing is lost, and nothing is asked after.
		{
			Bench bench(makeTcpLine());
			bench.play({{}, [](const Frame&) {
				            return 1500;
			            }});
			const auto late = bench.asked(kind);
			CHECK(late.good && bench.line->seen().requests == 1 && bench.line->seen().probes == 0,
			      told("1.5 s late over TCP", kind, bench.line->seen(), bench.line->done().reads));
		}
	}
	// The doubt begins later on a slower line: 0.9 s for a Field at 1,200 baud.
	for (const auto& [baud, probes] : {std::pair{1200, 0u}, std::pair{115200, 1u}}) {
		Bench bench(makeSerialLine(baud));
		bench.play({{}, [n = 0](const Frame& f) mutable {
			            return !f.probe && n++ == 0 ? 700 : 0;
		            }});
		CHECK(bench.asked(readings().front()).good && bench.line->seen().probes == probes,
		      "the doubt at " + std::to_string(baud) + " baud");
	}
}

// A device that is off in the middle is given up after ten seconds, pushes or none.
void checkSilence()
{
	struct Running {
		std::unique_ptr<Bench> bench;
		std::shared_ptr<Ended> ended;
	};

	std::vector<Running> running;
	for (const bool pushes : {false, true}) {
		auto bench = std::make_unique<Bench>();
		if (pushes) {
			const auto id = bench->session.endpoint(QStringLiteral("bench/Second")).id();
			CHECK(bench->session.watch({&id, 1}, {.periodMs = 100, .leaseMs = 60000},
			                           [](const auto&, qint64) {
			                           }),
			      "a subscription");
			CHECK(await([&] {
				      return bench->line->seen().pushes > 2;
			      }),
			      "the first pushes");
		}
		bench->play({[](const Frame&) {
			             return Fate::Lost;
		             },
		             {}});
		auto ended = bench->ask(readings().front());
		running.push_back({std::move(bench), std::move(ended)});
	}
	for (auto& [bench, ended] : running) {
		(void)await([e = ended] {
			return e->over;
		});
		CHECK(ended->over && !ended->good && ended->status == cl::Status::Timeout &&
		          ended->tookMs >= 10200 && ended->tookMs < 11500,
		      "a silent device after " + std::to_string(ended->tookMs) + " ms");
		CHECK(bench->line->seen().probes == 4 && bench->line->seen().requests == 1,
		      "a silent device was probed " + std::to_string(bench->line->seen().probes) +
		          " times");
		CHECK(await([b = bench.get()] {
			      return !b->session.ready();
		      }) &&
		          bench->session.lastError().contains(QStringLiteral("stopped answering")),
		      "what is said of a silent device: " + bench->session.lastError().toStdString());
	}
}

// A getter of two seconds, a hundred times: no reading runs twice.
void checkSlowGetters()
{
	constexpr unsigned lines = 20, rounds = 5;
	const auto kind = readings()[1];
	std::vector<std::unique_ptr<Bench>> benches;
	for (unsigned i = 0; i < lines; ++i) {
		benches.push_back(std::make_unique<Bench>());
		benches.back()->play({{}, [](const Frame& f) {
			                      return f.probe ? 0 : 2000;
		                      }});
	}
	for (unsigned round = 0; round < rounds; ++round) {
		std::vector<std::shared_ptr<Ended>> all;
		for (auto& bench : benches)
			all.push_back(bench->ask(kind));
		for (auto& ended : all)
			CHECK(await([&] {
				      return ended->over;
			      }) &&
			          ended->good,
			      "a reading of two seconds");
	}
	for (auto& bench : benches) {
		const auto seen = bench->line->seen();
		CHECK(bench->line->done().reads == rounds * kind.eachTime && seen.requests == rounds &&
		          seen.probes <= 2 * rounds && bench->session.ready(),
		      told("a getter of 2 s", kind, seen, bench->line->done().reads));
	}
}
} // namespace lost_answers
