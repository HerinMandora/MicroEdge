#include "microedge/research.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace edge {
namespace {
Direction classify(double x, double threshold) {
    if (x > threshold)
        return Direction::Up;
    if (x < -threshold)
        return Direction::Down;
    return Direction::Neutral;
}
std::optional<double> ratio(double n, double d) {
    if (d == 0)
        return {};
    return n / d;
}
unsigned idx(Direction d) {
    return static_cast<unsigned>(d);
}
} // namespace
Calls signal(const Indicators &f, const Settings &cfg, Direction historical) {
    Calls result{};
    for (int i = 0; i < 3; ++i)
        result[i] = classify(f.obi[i], cfg.imbalance);
    result[3] = classify(f.deviation / f.mid * 10000., cfg.deviation_bps);
    result[4] = result[1] == result[3] ? result[1] : Direction::Neutral;
    result[5] = Direction::Neutral;
    result[6] = historical;
    return result;
}
void Score::evaluated(Direction p, Direction o) {
    ++matrix[idx(p)][idx(o)];
}
std::array<std::uint64_t, 3> Score::outcomes() const {
    std::array<std::uint64_t, 3> n{};
    for (const auto &row : matrix)
        for (unsigned j = 0; j < 3; ++j)
            n[j] += row[j];
    return n;
}
std::uint64_t Score::evaluated() const {
    auto n = outcomes();
    return n[0] + n[1] + n[2];
}
std::uint64_t Score::correct() const {
    return matrix[0][0] + matrix[1][1] + matrix[2][2];
}
std::optional<double> Score::accuracy() const {
    return ratio(correct(), evaluated());
}
std::optional<double> Score::moving_accuracy() const {
    auto n = outcomes();
    return ratio(matrix[0][0] + matrix[2][2], n[0] + n[2]);
}
std::optional<double> Score::called_moving_accuracy() const {
    return ratio(matrix[0][0] + matrix[2][2], matrix[0][0] + matrix[2][2] + matrix[0][2] + matrix[2][0]);
}
std::optional<double> Score::coverage() const {
    auto n = evaluated();
    return ratio(n - std::accumulate(matrix[1].begin(), matrix[1].end(), std::uint64_t{}), n);
}
std::array<std::optional<double>, 3> Score::class_metrics(unsigned k) const {
    const auto &row = matrix.at(k);
    auto predicted = std::accumulate(row.begin(), row.end(), std::uint64_t{});
    auto actual = outcomes()[k], tp = row[k];
    return {ratio(tp, predicted), ratio(tp, actual),
            ratio(2. * tp, static_cast<double>(predicted) + actual)};
}
Direction Horizon::majority() const {
    auto best = std::max_element(history.begin(), history.end());
    return std::count(history.begin(), history.end(), *best) == 1
               ? static_cast<Direction>(best - history.begin())
               : Direction::Neutral;
}
Research::Research(Settings settings, Audit sink) : cfg(std::move(settings)), audit(std::move(sink)) {
    for (auto d : cfg.horizons) {
        Horizon h;
        h.duration = d;
        h.tolerance =
            cfg.delay_percent ? std::min(cfg.max_delay, d * *cfg.delay_percent / 100) : cfg.max_delay;
        horizons.push_back(std::move(h));
    }
}
void Research::finish(Horizon &h, Ns t, const Indicators *f, std::string_view reason) {
    auto &p = h.pending.front();
    std::optional<Direction> actual;
    if (f) {
        auto a = f->mid_key, b = p.features.mid_key;
        actual = a > b ? Direction::Up : a < b ? Direction::Down : Direction::Neutral;
        ++h.history[idx(*actual)]; // once per cohort, independent of strategy count
    }
    for (std::size_t k = 0; k < count; ++k) {
        if (actual)
            h.scores[k].evaluated(p.calls[k], *actual);
        else
            ++h.scores[k].invalid;
    }
    if (audit)
        audit(p, t, actual, reason);
    h.pending.pop_front();
}
void Research::expire(Ns t) {
    for (auto &h : horizons)
        while (!h.pending.empty() && t - h.pending.front().at - h.duration > h.tolerance)
            finish(h, t, nullptr, "late");
}
void Research::observe(Ns t, Ns utc, const Indicators &f) {
    expire(t);
    bool sample = !last_sample || t - *last_sample >= cfg.sample;
    for (auto &h : horizons) {
        while (!h.pending.empty() && t - h.pending.front().at >= h.duration)
            finish(h, t, &f, "evaluated");
        if (!sample)
            continue;
        auto start = signal_timing ? steady_ns() : 0;
        Prediction p{t, utc, h.duration, f, signal(f, cfg, h.majority())};
        if (signal_timing)
            signal_timing(steady_ns() - start);
        for (std::size_t k = 0; k < count; ++k) {
            ++h.scores[k].total;
            if (p.calls[k] == Direction::Neutral)
                ++h.scores[k].neutral;
        }
        if (audit)
            audit(p, t, {}, "");
        h.pending.push_back(std::move(p));
    }
    if (sample)
        last_sample = t;
}
void Research::invalidate(Ns t, std::string_view reason) {
    for (auto &h : horizons)
        while (!h.pending.empty())
            finish(h, t, nullptr, reason);
    last_sample.reset();
}
} // namespace edge
