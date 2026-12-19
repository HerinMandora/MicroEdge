#include "microedge/io.hpp"
#include "microedge/json.hpp"
#include <algorithm>
#include <iomanip>
#include <limits>

namespace edge {
namespace {
constexpr std::array<std::string_view, 4> kinds{"open", "frame", "tick", "gap"};
constexpr auto feature_header = "bid,ask,mid,spread,spread_bps,microprice,deviation,obi1,obi5,obi10,bid_"
                                "vol1,bid_vol5,bid_vol10,ask_vol1,ask_vol5,ask_vol10,volatility";
void open(std::ofstream &f, const std::filesystem::path &path) {
    f.exceptions(std::ios::badbit | std::ios::failbit);
    f.open(path);
    f << std::setprecision(17);
}
void optional(std::ostream &out, std::optional<double> v) {
    if (v)
        out << *v;
}
} // namespace
Event read_event(std::string_view line) {
    auto doc = json::parse(line);
    auto k = json::string(json::get(*doc, "kind"));
    auto pos = std::find(kinds.begin(), kinds.end(), k);
    if (pos == kinds.end())
        throw std::invalid_argument("Unknown recording event kind");
    Event e{static_cast<Kind>(pos - kinds.begin()),
            json::integer<Ns>(json::number(json::get(*doc, "ns"))),
            json::integer<Ns>(json::number(json::get(*doc, "utc_us"))), 0,
            std::string(json::string(json::get(*doc, "payload")))};
    if (e.time < 0 || e.time > std::numeric_limits<Ns>::max() / 2 || e.utc < 0)
        throw std::invalid_argument("Invalid recording timestamp");
    return e;
}
void write_event(std::ostream &o, const Event &e) {
    o << "{\"kind\":\"" << kinds[static_cast<unsigned>(e.kind)] << "\",\"ns\":" << e.time
      << ",\"utc_us\":" << e.utc << ",\"payload\":";
    json::quote(o, e.payload);
    o << "}\n";
}
void csv_text(std::ostream &o, std::string_view text) {
    o << '"';
    for (char c : text) {
        if (c == '"')
            o << '"';
        o << c;
    }
    o << '"';
}
void feature_values(std::ostream &o, const Indicators &f) {
    o << f.bid << ',' << f.ask << ',' << f.mid << ',' << f.spread << ',' << f.bps << ',' << f.micro
      << ',' << f.deviation;
    for (auto &a : {f.obi, f.bid_volume, f.ask_volume})
        for (double x : a)
            o << ',' << x;
    o << ',';
    optional(o, f.volatility);
}
Archive::Archive(const std::filesystem::path &path, bool record) : dir(path) {
    if (!dir.parent_path().empty())
        std::filesystem::create_directories(dir.parent_path());
    if (!std::filesystem::create_directory(dir))
        throw std::runtime_error("Output directory already exists: " + dir.string());
    if (record)
        open(raw, dir / "session.jsonl");
    open(indicators, dir / "indicators.csv");
    open(predictions, dir / "predictions.csv");
    open(evaluations, dir / "evaluations.csv");
    indicators << "symbol,ns,utc_us,exchange_time," << feature_header << '\n';
    predictions << "symbol,ns,utc_us,horizon_ms,strategy,predicted," << feature_header << '\n';
    evaluations << "symbol,ns,horizon_ms,strategy,predicted,finalized_ns,delay_ns,observed_mid,actual,"
                   "correct,status\n";
}
void Archive::observe(const std::string &symbol, const Event &e, std::string_view stamp,
                      const Indicators &f) {
    indicators << symbol << ',' << e.time << ',' << e.utc << ',';
    csv_text(indicators, stamp);
    indicators << ',';
    feature_values(indicators, f);
    indicators << '\n';
}
void Archive::prediction(const std::string &symbol, const Prediction &p, Ns t,
                         std::optional<Direction> actual, std::string_view why,
                         const Indicators *observed) {
    for (std::size_t k = 0; k < count; ++k) {
        auto pred = names[static_cast<unsigned>(p.calls[k])];
        if (why.empty()) {
            predictions << symbol << ',' << p.at << ',' << p.utc << ',' << p.horizon / ms << ','
                        << strategies[k] << ',' << pred << ',';
            feature_values(predictions, p.features);
            predictions << '\n';
        } else {
            evaluations << symbol << ',' << p.at << ',' << p.horizon / ms << ',' << strategies[k] << ','
                        << pred << ',' << t << ',';
            if (actual)
                evaluations << t - p.at - p.horizon << ',' << observed->mid << ','
                            << names[static_cast<unsigned>(*actual)] << ',' << (*actual == p.calls[k]);
            else
                evaluations << ",,,";
            evaluations << ',';
            csv_text(evaluations, why);
            evaluations << '\n';
        }
    }
}
void Archive::flush() {
    for (auto *f : {&raw, &indicators, &predictions, &evaluations})
        if (f->is_open())
            f->flush();
}
void write_scores(std::ostream &o, const std::string &symbol, const Research &research, bool header) {
    if (header) {
        o << "symbol,horizon_ms,strategy,depth,total,neutral,evaluated,correct,incorrect,invalid,"
             "accuracy,moving_accuracy,called_moving_accuracy,coverage,actual_down,actual_unchanged,"
             "actual_up";
        for (auto n : names)
            o << ",precision_" << n << ",recall_" << n << ",f1_" << n;
        for (auto p : names)
            for (auto a : names)
                o << ",pred_" << p << "_actual_" << a;
        o << '\n';
    }
    for (const auto &h : research.horizons)
        for (std::size_t k = 0; k < count; ++k) {
            auto &s = h.scores[k];
            auto n = s.evaluated();
            o << symbol << ',' << h.duration / ms << ',' << strategies[k] << ',' << depths[k] << ','
              << s.total << ',' << s.neutral << ',' << n << ',' << s.correct() << ',' << n - s.correct()
              << ',' << s.invalid;
            for (auto v :
                 {s.accuracy(), s.moving_accuracy(), s.called_moving_accuracy(), s.coverage()}) {
                o << ',';
                optional(o, v);
            }
            for (auto v : s.outcomes())
                o << ',' << v;
            for (unsigned i = 0; i < 3; ++i)
                for (auto v : s.class_metrics(i)) {
                    o << ',';
                    optional(o, v);
                }
            for (auto &row : s.matrix)
                for (auto v : row)
                    o << ',' << v;
            o << '\n';
        }
}
} // namespace edge
