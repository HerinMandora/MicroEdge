#include "microedge/dashboard.hpp"
#include "microedge/json.hpp"
#include <iomanip>
#include <sstream>
namespace edge {
namespace {
void val(std::ostream &o, std::optional<double> x) {
    if (x)
        o << *x;
    else
        o << "null";
}
template <class Range, class F> void array(std::ostream &o, const Range &range, F emit) {
    o << '[';
    bool first = true;
    for (const auto &v : range) {
        if (!first)
            o << ',';
        emit(v);
        first = false;
    }
    o << ']';
}
void numeric(std::ostream &o, const auto &range) {
    array(o, range, [&](auto v) { o << v; });
}
void levels(std::ostream &o, std::span<const Level> side, double maxvol) {
    double cum = 0;
    array(o, side, [&](const Level &l) {
        cum += l.qty.value();
        o << '[' << l.price.value() << ',' << l.qty.value() << ',' << cum << ',' << cum / maxvol << ']';
    });
}
void metrics(std::ostream &o, const Pair &p) {
    o << '[';
    bool first = true;
    for (auto &h : p.research.horizons)
        for (std::size_t i = 0; i < count; ++i) {
            auto &s = h.scores[i];
            if (!first)
                o << ',';
            first = false;
            o << "{\"name\":";
            json::quote(o, strategies[i]);
            o << ",\"h\":" << h.duration / ms << ",\"depth\":" << depths[i] << ",\"total\":" << s.total
              << ",\"n\":" << s.evaluated() << ",\"invalid\":" << s.invalid << ",\"accuracy\":";
            val(o, s.accuracy());
            o << ",\"moving\":";
            val(o, s.moving_accuracy());
            o << ",\"coverage\":";
            val(o, s.coverage());
            o << ",\"outcomes\":";
            const auto outcomes = s.outcomes();
            numeric(o, outcomes);
            o << ",\"actualMoves\":" << outcomes[0] + outcomes[2];
            o << ",\"correctMoves\":" << s.matrix[0][0] + s.matrix[2][2];
            o << ",\"invalidRate\":";
            auto finalized = s.evaluated() + s.invalid;
            val(o, finalized ? std::optional<double>(static_cast<double>(s.invalid) / finalized)
                             : std::nullopt);
            o << ",\"delayLimitMs\":" << h.tolerance / 1e6;
            o << ",\"matrix\":";
            array(o, s.matrix, [&](auto &row) { numeric(o, row); });
            o << '}';
        }
    o << ']';
}
void pair_view(std::ostream &o, const Pair &p, bool connected) {
    o << "{\"status\":";
    json::quote(o, p.stale                         ? "Stale"
                   : !connected && p.last_verified ? "Historical"
                   : p.latest                      ? "Verified"
                                                   : "Awaiting snapshot");
    o << ",\"historical\":" << (p.last_verified && (!connected || !p.latest) ? "true" : "false");
    o << ",\"exchange\":";
    json::quote(o, p.exchange);
    o << ",\"quote\":";
    if (p.last_verified) {
        const auto &f = *p.last_verified;
        o << "{\"bid\":" << f.bid << ",\"ask\":" << f.ask << ",\"mid\":" << f.mid
          << ",\"spread\":" << f.spread << ",\"bps\":" << f.bps << ",\"micro\":" << f.micro
          << ",\"vol\":";
        val(o, f.volatility);
        o << ",\"obi\":";
        numeric(o, f.obi);
        o << ",\"bidShare\":" << (1 + f.obi[2]) * .5;
        o << ",\"bidVolume\":" << f.bid_volume[2] << ",\"askVolume\":" << f.ask_volume[2];
        double maxvol = std::max(f.bid_volume[2], f.ask_volume[2]);
        o << ",\"bids\":";
        levels(o, p.displayed_book.bids(), maxvol);
        o << ",\"asks\":";
        levels(o, p.displayed_book.asks(), maxvol);
        o << '}';
    } else
        o << "null";
    o << ",\"chart\":";
    array(o, p.chart, [&](auto &pt) {
        o << '[' << pt.ns / ms << ',' << pt.mid << ',' << pt.micro;
        for (auto v : pt.obi)
            o << ',' << v;
        o << ']';
    });
    o << ",\"call\":";
    if (connected && p.latest && p.latest_call)
        json::quote(o, names[static_cast<unsigned>(p.latest_call->calls[4])]);
    else
        o << "null";
    o << ",\"history\":";
    array(o, p.history, [&](const auto &r) {
        o << "{\"t\":" << r.at / ms << ",\"h\":" << r.horizon / ms << ",\"p\":\""
          << names[static_cast<unsigned>(r.call)] << "\",\"a\":";
        if (r.actual)
            json::quote(o, names[static_cast<unsigned>(*r.actual)]);
        else
            o << "null";
        o << ",\"match\":" << (r.actual ? (*r.actual == r.call ? "true" : "false") : "null")
          << ",\"delay\":";
        if (r.actual)
            o << r.delay / 1e6;
        else
            o << "null";
        o << ",\"status\":";
        json::quote(o, r.status);
        o << '}';
    });
    o << ",\"research\":";
    metrics(o, p);
    o << '}';
}
} // namespace
std::string view(const Engine &e, const Telemetry &t, std::string_view mode) {
    std::ostringstream o;
    o << std::setprecision(15);
    o << "{\"mode\":";
    json::quote(o, mode);
    o << ",\"status\":";
    json::quote(o, e.status);
    o << ",\"connected\":" << (e.connected ? "true" : "false") << ",\"elapsed\":" << e.now / ms
      << ",\"uptime\":" << (e.connected ? (e.now - e.opened) / ms : 0) << ",\"frames\":" << e.messages
      << ",\"updates\":" << e.updates << ",\"crcFailures\":" << e.failures
      << ",\"invalid\":" << e.invalid_frames << ",\"overflows\":" << e.overflows
      << ",\"staleEvents\":" << e.stale_events << ",\"retries\":" << t.retries << ",\"rate\":" << t.rate
      << ",\"occupancy\":" << t.occupancy << ",\"peak\":" << t.peak << ",\"latency\":";
    if (t.latency.n)
        o << '[' << t.latency.p50 / 1000. << ',' << t.latency.p95 / 1000. << ',' << t.latency.p99 / 1000.
          << ']';
    else
        o << "null";
    o << ",\"pairs\":{";
    bool first = true;
    for (auto &[s, p] : e.pairs) {
        if (!first)
            o << ',';
        first = false;
        json::quote(o, s);
        o << ':';
        pair_view(o, p, e.connected);
    }
    o << "}}";
    return o.str();
}
} // namespace edge
