// What changes something on the device is sent once, whatever is lost; and the one
// exception that is none: a subscription, which the same write only renews. MIT.
#include "Bench.hpp"

namespace lost_answers {
void checkChanges()
{
	struct Loss {
		const char* name;
		bool request, answer;
	};

	constexpr Loss losses[]{
	    {"the answer", false, true}, {"the request", true, false}, {"both", true, true}};

	struct Running {
		Kind kind;
		const Loss* loss;
		std::unique_ptr<Bench> bench;
		std::shared_ptr<Ended> ended;
	};

	std::vector<Running> running;
	for (const auto& kind : changes()) {
		// It works when nothing is lost, and the device counts it.
		Bench good;
		CHECK(good.asked(kind).good && kind.done(good.line->done()) == 1,
		      std::string(kind.name) + " on a good line");
		for (const auto& loss : losses) {
			auto bench = std::make_unique<Bench>();
			bench->play({[&loss](const Frame& f) {
				             return (f.toDevice ? loss.request : loss.answer) ? Fate::Lost
				                                                              : Fate::Passes;
			             },
			             {}});
			// Far beyond the first doubt of a reading.
			auto ended = bench->ask(kind, 2000);
			running.push_back({kind, &loss, std::move(bench), std::move(ended)});
		}
	}
	for (auto& [kind, loss, bench, ended] : running) {
		const auto what = std::string(kind.name) + " with " + loss->name + " lost";
		(void)await([e = ended] {
			return e->over;
		});
		CHECK(ended->over && !ended->good && ended->status == cl::Status::OutcomeUnknown &&
		          ended->tookMs >= 1950,
		      what + ": ended after " + std::to_string(ended->tookMs) + " ms");
		CHECK(await([b = bench.get()] {
			      return !b->session.ready();
		      }),
		      what + ": the connection");
		const auto seen = bench->line->seen();
		CHECK(bench->session.lostAnswers() == 0, what + ": counted as asked again");
		CHECK(seen.requests == 1 && seen.probes == 0 &&
		          kind.done(bench->line->done()) == (loss->request ? 0u : 1u),
		      what + ": sent " + std::to_string(seen.requests) + " times, " +
		          std::to_string(seen.probes) + " probes, done " +
		          std::to_string(kind.done(bench->line->done())) + " times");
	}
}

void checkLease()
{
	using WatchState = qt::ConnectionSession::WatchState;

	struct Running {
		std::string what;
		std::unique_ptr<Bench> bench;
		std::shared_ptr<unsigned> pushes;
	};

	std::vector<Running> running;
	// The write that begins a subscription, and the one that renews its lease.
	for (const unsigned which : {0u, 1u})
		for (const bool request : {false, true}) {
			auto bench = std::make_unique<Bench>();
			bench->play({[which, request](const Frame& f) {
				             return f.toDevice == request && f.operation == 0 && f.nth == which
				                        ? Fate::Lost
				                        : Fate::Passes;
			             },
			             {}});
			const auto id = bench->session.endpoint(QStringLiteral("bench/Second")).id();
			auto pushes = std::make_shared<unsigned>(0);
			CHECK(bench->session.watch({&id, 1}, {.periodMs = 50, .leaseMs = 3000},
			                           [pushes](const auto&, qint64) {
				                           ++*pushes;
			                           }),
			      "a subscription");
			running.push_back({std::string(which == 0 ? "the beginning" : "the renewal") +
			                       " of a lease with its " + (request ? "request" : "answer") +
			                       " lost",
			                   std::move(bench), std::move(pushes)});
		}
	// Nearly two leases long: without its renewal the pushes would have stopped.
	(void)await(
	    [] {
		    return false;
	    },
	    5000);
	for (auto& [what, bench, pushes] : running) {
		CHECK(bench->session.ready() && bench->session.watchState() == WatchState::Running,
		      what + ": " + bench->session.watchProblem().toStdString());
		const auto before = *pushes;
		CHECK(await(
		          [p = pushes, before] {
			          return *p > before + 5;
		          },
		          1000),
		      what + ": the pushes");
		CHECK(bench->line->seen().probes == 1,
		      what + ": probed " + std::to_string(bench->line->seen().probes) + " times");
	}
}
} // namespace lost_answers
