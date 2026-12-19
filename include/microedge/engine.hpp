#pragma once
#include "microedge/io.hpp"
#include <map>
namespace edge {
struct Point {
    Ns ns;
    double mid, micro;
    std::array<double, 3> obi;
};
struct Result {
    Ns at, horizon, delay;
    Direction call;
    std::optional<Direction> actual;
    std::string status;
};
struct Pair {
    Book book;
    Window window;
    Book displayed_book;
    std::optional<Indicators> last_verified;
    bool new_chart_segment{};
    std::optional<Indicators> latest;
    std::optional<Ns> last;
    bool stale{}, expected{};
    std::string exchange;
    std::deque<Point> chart;
    std::deque<Result> history;
    std::optional<Prediction> latest_call;
    Research research;
    void reset(Ns, std::string_view);
    Pair(const Settings &, Audit);
};
struct Timings {
    std::vector<Ns> parse, update, indicators, signal, local;
};
struct Engine {
    Settings config;
    std::map<std::string, Pair> pairs;
    Archive *archive;
    Timings *timings;
    bool visuals, connected{};
    Ns now{}, opened{}, from{}, until{};
    std::uint64_t messages{}, updates{}, failures{}, invalid_frames{}, opens{}, overflows{},
        stale_events{}, ignored{};
    std::string status = "Awaiting connection";
    explicit Engine(Settings, const std::vector<std::string> &, Archive * = nullptr, Timings * = nullptr,
                    bool visuals = true);
    Engine(const Engine &) = delete;
    Engine &operator=(const Engine &) = delete;
    bool consume(const Event &);
    void boundary(Ns, std::string_view);
    void finish(std::string_view reason);
    void scores(std::ostream &) const;

  private:
    void audit(const std::string &, const Prediction &, Ns, std::optional<Direction>, std::string_view);
    void age(Ns);
};
} // namespace edge
