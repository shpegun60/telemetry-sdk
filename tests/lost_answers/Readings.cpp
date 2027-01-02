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
	// Of a request that has a number. A file's answer is known by its place alone, and a
	// second copy of it is no answer to anything, as it always was: nothing on a line
	// makes one.
	bool numbered = false;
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
     1, 0, 1, 0, 200, true},
};
} // namespace

void checkReading(const Kind& kind)
{
	const auto runs = [&kind](const Bench& bench) {
		return kind.done(bench.line->done());
	};
	// A good line: nothing is asked after.
	{
		Bench bench;
		for (int i = 0; i < 100; ++i)
			CHECK(bench.asked(kind).good, "a reading on a good line");
		const auto seen = bench.line->seen();
		CHECK(seen.requests == 100 && seen.probes == 0 && runs(bench) == 100 * kind.eachTime,
		      told("a good line", kind, seen, runs(bench)));
	}

	// Each fault on a line of its own, all at once: most of it is waiting.
	struct Running {
		const Fault* fault;
		std::unique_ptr<Bench> bench;
		std::shared_ptr<Ended> ended;
	};

	std::vector<Running> running;
	for (const auto& fault : faults) {
		if (fault.numbered && !kind.numbered)
			continue;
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
		const auto done = runs(*bench);
		CHECK(ended->good && seen.requests == fault->requests && seen.probes == fault->probes &&
		          done == fault->runs * kind.eachTime,
		      told(fault->name, kind, seen, done));
		CHECK(ended->tookMs >= fault->atLeastMs && ended->tookMs <= fault->atMostMs,
		      std::string(fault->name) + " took " + std::to_string(ended->tookMs) + " ms");
		// The session says how many, and when the last was.
		const auto lost = bench->session.lostAnswers();
		CHECK(lost == fault->requests - 1 &&
		          bench->session.lastLostAnswer().isValid() == (lost != 0) && bench->told == lost,
		      std::string(fault->name) + ": " + std::to_string(lost) + " lost answers, told " +
		          std::to_string(bench->told) + " times");
		// The connection is the same, and as good as before.
		CHECK(bench->session.ready() && bench->asked(kind).good &&
		          runs(*bench) == (fault->runs + 1) * kind.eachTime,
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
		          runs(bench) == kind.eachTime,
		      told("1 s late", kind, seen, runs(bench)));
		CHECK(bench.session.lostAnswers() == 0, "a late answer is not a lost one");
		// The probe's answer comes behind it, while the next one is on its way.
		CHECK(bench.asked(kind).good && runs(bench) == 2 * kind.eachTime,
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
		      told("lost behind a late one", kind, seen, runs(bench)));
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
		CHECK(seen.requests == 2 && seen.probes == 2 && runs(bench) == 2 * kind.eachTime,
		      told("a probe of the one before", kind, seen, runs(bench)));
	}
	// Lost each time it is asked: three times, and then the connection ends. Once with a
	// device that is long about the third, and answers two probes in one go: one is lost.
	for (const int third : {0, 1500}) {
		Bench bench;
		bench.play({[](const Frame& f) {
			            return !f.toDevice && !f.probe ? Fate::Lost : Fate::Passes;
		            },
		            [third, n = 0](const Frame& f) mutable {
			            return !f.probe && ++n == 3 ? third : 0;
		            }});
		const auto ended = bench.ask(kind);
		// A session looks after itself at every turn that it is given, and so here at
		// each, right behind what came.
		(void)await([&] {
			QMetaObject::invokeMethod(&bench.session, &qt::ConnectionSession::process,
			                          Qt::QueuedConnection);
			return !bench.session.ready();
		});
		const auto lost = *ended;
		const auto seen = bench.line->seen();
		CHECK(!lost.good && lost.status == cl::Status::Timeout && seen.requests == 3 &&
		          seen.probes == (third ? 4 : 3) && runs(bench) == 3 * kind.eachTime &&
		          lost.tookMs < 2500 + third,
		      told("lost three times", kind, seen, runs(bench)));
		CHECK(
		    await([&] {
			    return !bench.session.ready();
		    }) &&
		        bench.session.lastError().contains(
		            QStringLiteral("loses answers: %1 was asked").arg(QLatin1String(kind.inWords))),
		    "what is said of an answer that was lost three times: " +
		        bench.session.lastError().toStdString());
		// The last one is counted too, whenever the session looks; the count stays to be
		// read, and begins anew with the next connection.
		CHECK(bench.session.lostAnswers() == 3,
		      "three lost answers and an end: " + std::to_string(bench.session.lostAnswers()));
		bench.play({});
		CHECK(bench.session.connectTransport(bench.line->transport()) && await([&] {
			      return bench.session.ready();
		      }) &&
		          bench.session.lostAnswers() == 0 && !bench.session.lastLostAnswer().isValid(),
		      "the next connection begins at nought");
	}
	// A program whose own limit is over before the first doubt: as it was.
	{
		Bench bench;
		bench.play({[](const Frame& f) {
			            return first(f, false, false) ? Fate::Lost : Fate::Passes;
		            },
		            {}});
		const auto lost = bench.asked(kind, 100);
		CHECK(!lost.good && lost.status == cl::Status::Timeout && bench.line->seen().probes == 0,
		      told("a limit of 100 ms", kind, bench.line->seen(), runs(bench)));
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
		      told("1.5 s late over TCP", kind, bench.line->seen(), runs(bench)));
	}
}

void checkRates()
{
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

// A device that is off in the middle is given up after ten seconds, pushes or none, and one
// whose getter takes longer as well. A limit of the program's own is waited for.
void checkSilence()
{
	struct Case {
		const char* name;
		bool pushes, silent;
		std::uint32_t limitMs;
		bool good;
		int atLeastMs, atMostMs;
		unsigned probes;
	};

	constexpr Case cases[]{
	    {"a silent device", false, true, 30000, false, 10200, 11500, 4},
	    {"a silent device that pushes", true, true, 30000, false, 10200, 11500, 4},
	    {"a getter of 15 s", false, false, 30000, false, 10200, 11500, 4},
	    {"a getter of 15 s with a limit of 60 s", false, false, 60000, true, 14900, 16500, 4},
	    {"a getter of 15 s with a limit of 20 s", false, false, 20000, true, 14900, 16500, 4},
	    // The session's own longest.
	    {"a silent device with a limit of 60 s", false, true, 60000, false, 29500, 31500, 6},
	    {"a silent device with the longest limit", false, true, cl::maxTimeoutMs, false, 29500,
	     31500, 6}};

	struct Running {
		std::unique_ptr<Bench> bench;
		std::shared_ptr<Ended> ended;
	};

	std::vector<Running> running;
	for (const auto& each : cases) {
		auto bench = std::make_unique<Bench>();
		if (each.pushes) {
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
		bench->play({[silent = each.silent](const Frame&) {
			             return silent ? Fate::Lost : Fate::Passes;
		             },
		             [silent = each.silent](const Frame& f) {
			             return silent || f.probe ? 0 : 15000;
		             }});
		auto ended = bench->ask(readings().front(), each.limitMs);
		running.push_back({std::move(bench), std::move(ended)});
	}
	// It goes on pushing and lets the renewal of its lease without an answer.
	Bench pushing;
	const auto second = pushing.session.endpoint(QStringLiteral("bench/Second")).id();
	CHECK(pushing.session.watch({&second, 1}, {.periodMs = 100, .leaseMs = 3000},
	                            [](const auto&, qint64) {
	                            }) &&
	          await([&] {
		          return pushing.line->seen().pushes > 2;
	          }),
	      "a subscription with a short lease");
	pushing.play({[](const Frame&) {
		              return Fate::Lost;
	              },
	              {}});
	for (std::size_t i = 0; i < running.size(); ++i) {
		const auto& each = cases[i];
		auto& [bench, ended] = running[i];
		(void)await(
		    [e = ended] {
			    return e->over;
		    },
		    40000);
		const auto seen = bench->line->seen();
		CHECK(ended->over && ended->good == each.good && ended->tookMs >= each.atLeastMs &&
		          ended->tookMs <= each.atMostMs &&
		          (each.good || ended->status == cl::Status::Timeout),
		      std::string(each.name) + " after " + std::to_string(ended->tookMs) + " ms");
		CHECK(seen.probes == each.probes && seen.requests == 1,
		      std::string(each.name) + " was probed " + std::to_string(seen.probes) + " times");
		if (each.good) {
			CHECK(bench->session.ready() && bench->session.lostAnswers() == 0 &&
			          bench->line->done().reads == 1,
			      std::string("the connection after ") + each.name);
			continue;
		}
		CHECK(await([b = bench.get()] {
			      return !b->session.ready();
		      }) &&
		          bench->session.lastError().contains(QStringLiteral("stopped answering. Connect")),
		      std::string("what is said of ") + each.name + ": " +
		          bench->session.lastError().toStdString());
	}
	CHECK(await([&] {
		      return !pushing.session.ready();
	      }) &&
	          pushing.line->seen().requests == 1 && pushing.line->seen().pushes != 0 &&
	          pushing.session.lastError().contains(QStringLiteral("stopped answering. Connect")),
	      "what is said of a device that only pushes: " +
	          pushing.session.lastError().toStdString());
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
	std::vector<std::string> times(lines);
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
		for (unsigned i = 0; i < lines; ++i)
			times[i] += " " + std::to_string(all[i]->tookMs);
	}
	for (unsigned i = 0; i < lines; ++i) {
		const auto& bench = benches[i];
		const auto seen = bench->line->seen();
		CHECK(bench->line->done().reads == rounds * kind.eachTime && seen.requests == rounds &&
		          seen.probes <= 2 * rounds && bench->session.ready(),
		      told("a getter of 2 s", kind, seen, bench->line->done().reads) + ", ms:" + times[i]);
	}
}
} // namespace lost_answers
