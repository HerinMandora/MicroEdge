#include "microedge/research.hpp"
#include "microedge/ring.hpp"
#include <gtest/gtest.h>
#include <thread>
using namespace edge;
namespace {
Indicators observation(std::uint64_t key) {
    Indicators f;
    f.mid_key = key;
    f.mid = 100;
    f.deviation = .1;
    f.obi = {.6, -.4, .1};
    return f;
}
} // namespace
TEST(Signals, IndependentRulesAndConflict) {
    auto f = observation(1);
    auto c = signal(f, {}, Direction::Down);
    EXPECT_EQ(c, (Calls{Direction::Up, Direction::Down, Direction::Neutral, Direction::Up,
                        Direction::Neutral, Direction::Neutral, Direction::Down}));
    f.obi[1] = .5;
    EXPECT_EQ(signal(f, {}, Direction::Neutral)[4], Direction::Up);
}
TEST(Research, FirstEligibleObservationAndCausalMajority) {
    Settings cfg;
    cfg.horizons = {100 * ms};
    cfg.sample = 100 * ms;
    Ns delay = -1;
    Research r(cfg, [&](const Prediction &p, Ns t, auto outcome, auto) {
        if (outcome)
            delay = t - p.at - p.horizon;
    });
    r.observe(0, 0, observation(100));
    r.observe(99 * ms, 0, observation(70));
    EXPECT_EQ(r.horizons[0].history[0], 0u);
    r.observe(111 * ms, 0, observation(110));
    EXPECT_EQ(delay, 11 * ms);
    auto &h = r.horizons[0];
    EXPECT_EQ(h.pending.back().calls[6], Direction::Up);
    EXPECT_EQ(h.scores[6].matrix[1][2], 1u);
    r.observe(211 * ms, 0, observation(110));
    EXPECT_EQ(h.scores[6].matrix[2][1], 1u);
}
TEST(Research, MissingLateAndBrokenEpochs) {
    Settings cfg;
    cfg.horizons = {100 * ms};
    cfg.max_delay = 10 * ms;
    Research r(cfg);
    r.observe(0, 0, observation(1));
    r.expire(110 * ms);
    EXPECT_EQ(r.horizons[0].pending.size(), 1u);
    r.expire(110 * ms + 1);
    r.observe(200 * ms, 0, observation(2));
    r.invalidate(201 * ms, "disconnect");
    auto &s = r.horizons[0].scores[0];
    EXPECT_EQ(s.invalid, 2u);
    EXPECT_EQ(s.evaluated(), 0u);
}
TEST(Stats, CoverageClassMetricsAndMovement) {
    Score s;
    EXPECT_FALSE(s.accuracy());
    EXPECT_FALSE(s.class_metrics(1)[2]);
    s.evaluated(Direction::Down, Direction::Down);
    s.evaluated(Direction::Neutral, Direction::Down);
    s.evaluated(Direction::Up, Direction::Neutral);
    s.evaluated(Direction::Neutral, Direction::Neutral);
    EXPECT_EQ(*s.accuracy(), .5);
    EXPECT_EQ(*s.moving_accuracy(), .5);
    EXPECT_EQ(*s.called_moving_accuracy(), 1);
    EXPECT_EQ(*s.coverage(), .5);
    auto m = s.class_metrics(0);
    EXPECT_EQ(*m[0], 1.);
    EXPECT_EQ(*m[1], .5);
    EXPECT_NEAR(*m[2], 2. / 3, 1e-12);
}
TEST(Ring, FullPreservesRejectedItem) {
    Ring<std::string, 2> q;
    std::string a = "retry", out;
    EXPECT_TRUE(q.push("first"));
    EXPECT_TRUE(q.push("second"));
    EXPECT_FALSE(q.push(std::move(a)));
    EXPECT_EQ(a, "retry");
    EXPECT_TRUE(q.pop(out));
    EXPECT_EQ(out, "first");
    EXPECT_TRUE(q.push(std::move(a)));
    EXPECT_TRUE(q.pop(out));
    EXPECT_TRUE(q.pop(out));
    EXPECT_EQ(out, "retry");
    EXPECT_FALSE(q.pop(out));
}
TEST(Ring, ConcurrentPublicationAndWrap) {
    Ring<unsigned, 32> q;
    std::jthread producer([&] {
        for (unsigned i = 0; i < 50000; ++i)
            while (!q.push(unsigned(i)))
                std::this_thread::yield();
    });
    for (unsigned i = 0; i < 50000; ++i) {
        unsigned value;
        while (!q.pop(value))
            std::this_thread::yield();
        ASSERT_EQ(value, i);
    }
}

TEST(Research, RelativeToleranceIsInclusiveAndCapped) {
    Settings cfg;
    cfg.delay_percent = 25;
    cfg.max_delay = 200 * ms;
    cfg.horizons = {100 * ms, 1000 * ms};
    Research research(cfg);
    research.observe(0, 0, observation(5));
    research.observe(125 * ms, 0, observation(6));
    EXPECT_EQ(research.horizons[0].scores[0].evaluated(), 1u);
    research.observe(250 * ms + 1, 0, observation(7));
    EXPECT_EQ(research.horizons[0].scores[0].invalid, 1u);
    research.expire(1200 * ms + 1);
    EXPECT_EQ(research.horizons[1].scores[0].invalid, 1u);
}
