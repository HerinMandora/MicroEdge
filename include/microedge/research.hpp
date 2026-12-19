#pragma once
#include "microedge/feed.hpp"
#include "microedge/market.hpp"
#include <deque>
#include <functional>
#include <optional>

namespace edge {
enum class Direction : unsigned { Down, Neutral, Up };
constexpr std::array names{"DOWN", "NEUTRAL", "UP"};
constexpr std::array strategies{"A / OBI 1",    "B / OBI 5",        "C / OBI 10",   "D / Microprice",
                                "E / Combined", "Always unchanged", "Past majority"};
constexpr std::array depths{1, 5, 10, 1, 5, 0, 0};
constexpr std::size_t count = strategies.size();
using Calls = std::array<Direction, count>;
struct Settings {
    double imbalance = .25, deviation_bps = .01;
    Ns sample = 100 * ms, max_delay = 250 * ms, stale = 3000 * ms;
    std::optional<unsigned> delay_percent;
    std::vector<Ns> horizons{100 * ms, 500 * ms, 1000 * ms};
};
Calls signal(const Indicators &, const Settings &, Direction historical);
struct Prediction {
    Ns at{}, utc{}, horizon{};
    Indicators features;
    Calls calls;
};
struct Score {
    std::uint64_t total{}, neutral{}, invalid{};
    std::array<std::array<std::uint64_t, 3>, 3> matrix{}; // predictions x outcomes
    void evaluated(Direction predicted, Direction outcome);
    std::uint64_t evaluated() const;
    std::uint64_t correct() const;
    std::array<std::uint64_t, 3> outcomes() const;
    std::optional<double> accuracy() const;
    std::optional<double> moving_accuracy() const;
    std::optional<double> called_moving_accuracy() const;
    std::optional<double> coverage() const;
    std::array<std::optional<double>, 3> class_metrics(unsigned klass) const;
};
struct Horizon {
    Ns duration{}, tolerance{};
    std::deque<Prediction> pending;
    std::array<Score, count> scores{};
    std::array<std::uint64_t, 3> history{};
    Direction majority() const;
};
// No outcome means invalid when finalized. An empty reason denotes issuance.
using Audit = std::function<void(const Prediction &, Ns, std::optional<Direction>, std::string_view)>;
class Research {
    Settings cfg;
    Audit audit;
    std::optional<Ns> last_sample;
    void finish(Horizon &, Ns, const Indicators *, std::string_view);

  public:
    std::vector<Horizon> horizons;
    std::function<void(Ns)> signal_timing;
    explicit Research(Settings, Audit = {});
    void observe(Ns time, Ns utc, const Indicators &);
    void expire(Ns time);
    void invalidate(Ns time, std::string_view reason);
};
} // namespace edge
