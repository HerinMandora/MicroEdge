#include "microedge/dashboard.hpp"
#include "microedge/json.hpp"
#include <cmath>
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>
using namespace edge;
namespace {
std::string fixture() {
    std::ifstream f(FIXTURE);
    std::string s;
    std::getline(f, s);
    return s;
}
Event book(Ns t) {
    return {Kind::Frame, t, 0, 0, fixture()};
}
const Score &first(const Engine &e) {
    return e.pairs.at("BTC/USD").research.horizons[0].scores[0];
}
} // namespace
TEST(Engine, DisconnectOverflowAndRecovery) {
    Engine e({}, {"BTC/USD"});
    e.consume({Kind::Open, 0, 0, 0, "BTC/USD"});
    EXPECT_TRUE(e.consume(book(0)));
    e.consume({Kind::Gap, 5 * ms, 0, 0, "queue_overflow"});
    EXPECT_EQ(e.overflows, 1u);
    EXPECT_FALSE(e.connected);
    EXPECT_EQ(first(e).invalid, 1u);
    EXPECT_TRUE(e.consume(book(120 * ms)));
    EXPECT_EQ(e.updates, 1u);
    EXPECT_EQ(e.ignored, 1u);
    e.consume({Kind::Open, 200 * ms, 0, 0, "BTC/USD"});
    auto bad = book(201 * ms);
    bad.payload.replace(bad.payload.find("3310070434"), 10, "3310070435");
    EXPECT_FALSE(e.consume(bad));
    EXPECT_EQ(e.failures, 1u);
    EXPECT_FALSE(e.pairs.at("BTC/USD").latest);
    e.consume({Kind::Open, 300 * ms, 0, 0, "BTC/USD"});
    EXPECT_TRUE(e.consume(book(301 * ms)));
    EXPECT_EQ(e.updates, 2u);
}
TEST(Engine, StalenessPrecedesLabelsAndHeartbeatCannotEvaluate) {
    Settings c;
    c.stale = 110 * ms;
    c.max_delay = 500 * ms;
    Engine e(c, {"BTC/USD"});
    e.consume({Kind::Open});
    e.consume(book(0));
    e.consume({Kind::Frame, 100 * ms, 0, 0, R"({"channel":"heartbeat"})"});
    EXPECT_EQ(first(e).evaluated(), 0u);
    e.consume({Kind::Tick, 111 * ms});
    EXPECT_TRUE(e.pairs.at("BTC/USD").stale);
    EXPECT_EQ(first(e).invalid, 1u);
    EXPECT_FALSE(e.pairs.at("BTC/USD").latest);
    auto update = book(130 * ms);
    update.payload.replace(update.payload.find("snapshot"), 8, "update");
    EXPECT_TRUE(e.consume(update));
    EXPECT_FALSE(e.pairs.at("BTC/USD").stale);
    EXPECT_EQ(first(e).evaluated(), 0u);
}
TEST(Engine, SnapshotTimeoutAndMalformedFrameRequestFreshEpoch) {
    Engine e({}, {"BTC/USD"});
    e.consume({Kind::Open, 0, 0, 0, "BTC/USD"});
    EXPECT_FALSE(e.consume({Kind::Tick, 12001 * ms}));
    EXPECT_FALSE(e.connected);
    e.consume({Kind::Open, 13000 * ms});
    e.consume(book(13001 * ms));
    EXPECT_FALSE(e.consume({Kind::Frame, 13002 * ms, 0, 0, "invalid"}));
    EXPECT_EQ(first(e).invalid, 1u);
}
TEST(Engine, PurgeTargetsCrossingChronologicalSplit) {
    Engine e({}, {"BTC/USD"});
    e.from = 100 * ms;
    e.until = 200 * ms;
    e.consume({Kind::Open});
    e.consume(book(0));
    auto update = book(110 * ms);
    update.payload.replace(update.payload.find("snapshot"), 8, "update");
    e.consume(update);
    update.time = 210 * ms;
    e.consume(update);
    EXPECT_EQ(first(e).total, 1u);
    EXPECT_EQ(first(e).invalid, 1u);
    EXPECT_EQ(first(e).evaluated(), 0u);
}
TEST(Recording, EscapedFrameRoundTripAndTimestampValidation) {
    Event in{Kind::Frame, 123, 456, 0, "bad\nwire \"text\"\\"};
    std::ostringstream o;
    write_event(o, in);
    auto out = read_event(o.str());
    EXPECT_EQ(in.payload, out.payload);
    EXPECT_EQ(out.time, 123);
    EXPECT_EQ(out.utc, 456);
    EXPECT_THROW(read_event(R"({"kind":"frame","ns":-1,"utc_us":0,"payload":""})"),
                 std::invalid_argument);
    Engine e({}, {"BTC/USD"});
    e.consume({Kind::Tick, 10});
    EXPECT_THROW(e.consume({Kind::Tick, 9}), std::invalid_argument);
}
TEST(Indicators, IndependentDepthsAndSampleStandardDeviation) {
    Book b;
    b.apply(decode(fixture()).books.at(0));
    Window w;
    auto f = measure(b, w);
    EXPECT_NEAR(f.bid_volume[1], .1 + 1.54582015 + .1 + .1 + 1.54592586, 1e-12);
    EXPECT_NEAR(f.ask_volume[1], .001 + 1.54571953 + 1.54571109 + 1.54560911 + .1589066, 1e-12);
    EXPECT_GT(f.obi[0], .9);
    EXPECT_LT(f.obi[1], 0);
    EXPECT_NE(f.obi[1], f.obi[2]);
    EXPECT_NEAR(f.micro, (f.ask * .1 + f.bid * .001) / .101, 1e-10);
    Window returns;
    returns.observe(100);
    returns.observe(101);
    EXPECT_NEAR(*returns.observe(100), std::sqrt(2.) * std::log(1.01), 1e-14);
}
TEST(Performance, NearestRankAndEmptyWindow) {
    EXPECT_EQ(summarize({}).n, 0u);
    auto d = summarize({5, 1, 3, 2, 4});
    EXPECT_EQ(d.mean, 3);
    EXPECT_EQ(d.p50, 3);
    EXPECT_EQ(d.p95, 5);
    EXPECT_EQ(d.maximum, 5);
}
TEST(Replay, AllCapturedChecksumsAndDashboardContract) {
    std::ifstream f(CAPTURE);
    ASSERT_TRUE(f);
    Engine e({}, {"BTC/USD"});
    std::string line;
    while (std::getline(f, line))
        ASSERT_TRUE(e.consume(read_event(line))) << e.status;
    e.finish("session_end");
    EXPECT_EQ(e.messages, 377u);
    EXPECT_EQ(e.updates, 301u);
    EXPECT_EQ(e.failures, 0u);
    for (const auto &h : e.pairs.at("BTC/USD").research.horizons)
        for (const auto &s : h.scores)
            EXPECT_EQ(s.total, s.evaluated() + s.invalid);
    auto doc = json::parse(view(e, {}, "Replay"));
    auto &pair = json::get(json::get(*doc, "pairs"), "BTC/USD");
    EXPECT_EQ(json::string(json::get(pair, "status")), "Verified");
    EXPECT_TRUE(json::find(pair, "research"));
}

// An observation on a busy pair must never label a prediction on a quiet pair.
TEST(Engine, IndependentPairLabelsAndStaleWindows) {
    Settings cfg;
    cfg.horizons = {100 * ms};
    cfg.stale = 150 * ms;
    Engine engine(cfg, {"BTC/USD", "ETH/USD"});
    engine.consume({Kind::Open, 0, 0, 0, "BTC/USD ETH/USD"});
    ASSERT_TRUE(engine.consume(book(0)));
    auto eth = book(10 * ms);
    eth.payload.replace(eth.payload.find("BTC/USD"), 7, "ETH/USD");
    ASSERT_TRUE(engine.consume(eth));
    eth.time = 120 * ms;
    eth.payload.replace(eth.payload.find("snapshot"), 8, "update");
    ASSERT_TRUE(engine.consume(eth));

    const auto &btc = engine.pairs.at("BTC/USD");
    const auto &ether = engine.pairs.at("ETH/USD");
    EXPECT_EQ(btc.research.horizons.front().scores[0].evaluated(), 0u);
    EXPECT_EQ(ether.research.horizons.front().scores[0].evaluated(), 1u);
    engine.consume({Kind::Tick, 151 * ms});
    EXPECT_TRUE(btc.stale);
    EXPECT_FALSE(ether.stale);
    EXPECT_EQ(btc.research.horizons.front().scores[0].invalid, 1u);
    EXPECT_EQ(ether.research.horizons.front().scores[0].invalid, 0u);
}

TEST(Engine, GapKeepsVerifiedDisplayButInvalidatesResearch) {
    Engine engine({}, {"BTC/USD"});
    engine.consume({Kind::Open});
    ASSERT_TRUE(engine.consume(book(0)));
    auto original = engine.pairs.at("BTC/USD").latest->mid;
    engine.consume({Kind::Gap, ms, 0, 0, "disconnected"});
    const auto &p = engine.pairs.at("BTC/USD");
    EXPECT_FALSE(p.book.ready());
    EXPECT_FALSE(p.latest);
    ASSERT_TRUE(p.last_verified);
    EXPECT_EQ(p.last_verified->mid, original);
    EXPECT_FALSE(p.chart.empty());
    auto doc = json::parse(view(engine, {}, "Live"));
    auto &pair = json::get(json::get(*doc, "pairs"), "BTC/USD");
    EXPECT_EQ(json::get(pair, "historical").type, json_type_true);
    EXPECT_EQ(json::get(pair, "call").type, json_type_null);
}
