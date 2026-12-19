#include "microedge/dashboard.hpp"
#include "microedge/json.hpp"
#include "microedge/ring.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <csignal>
#include <iostream>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;
namespace {
using namespace edge;
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> interrupted{};
void handle_signal(int) {
    interrupted = 1;
}
struct Options {
    bool live{}, bench{}, record{}, dashboard = true, pace{}, hold{};
    fs::path replay, out;
    std::vector<std::string> symbols{"BTC/USD", "ETH/USD"};
    Settings cfg;
    Ns duration{}, from{}, until{};
    unsigned port = 8765, passes = 20;
};
constexpr auto help = R"(MicroEdge | Kraken Spot L2 research terminal
  microedge --live [--symbol BTC/USD] [--record] [--duration 300]
  microedge --replay data/session.jsonl [--pace] [--hold]
  microedge --benchmark [--replay data/session.jsonl] [--passes 20]

  --symbol BTC/USD|ETH/USD    Restrict the analysis and live subscription
  --record                    Save raw live frames and research CSVs
  --out DIR                   New output directory (enables CSV export)
  --duration SEC              Live acquisition time, including retries
  --sample-ms N               Minimum time between cohorts (100)
  --horizons-ms LIST          Comma-separated distinct horizons (100,500,1000)
  --max-delay-ms N            Last eligible observation after target (250)
  --max-delay-pct N           Also cap lateness at N percent of each horizon (0..100)
  --stale-ms N                Maximum book observation gap (3000)
  --imbalance X               Strict absolute imbalance threshold (0.25)
  --deviation-bps X           Strict absolute microprice offset in bps (0.01)
  --from-ms N --until-ms N    Replay scoring window [from, until)
  --pace                      Replay original receipt intervals
  --hold                      Keep final replay dashboard until Ctrl-C
  --port N                    Loopback HTTP port (8765)
  --no-dashboard              Headless acquisition or replay
  --passes N                  Measured benchmark passes after warm-up (20)
  --help                      Display usage
)";
Options options(int argc, char **argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::string_view a = argv[i];
        auto arg = [&]() -> std::string_view {
            if (++i >= argc)
                throw std::invalid_argument("Missing value for " + std::string(a));
            return argv[i];
        };
        auto number = [&](Ns lo, Ns hi) {
            auto v = json::integer<Ns>(arg());
            if (v < lo || v > hi)
                throw std::out_of_range(std::string(a));
            return v;
        };
        auto threshold = [&](double hi) {
            auto s = arg();
            double v;
            auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
            if (ec != std::errc{} || p != s.data() + s.size() || !std::isfinite(v) || v < 0 || v > hi)
                throw std::invalid_argument(std::string(a));
            return v;
        };
        if (a == "--help") {
            std::cout << help;
            std::exit(0);
        } else if (a == "--live")
            o.live = true;
        else if (a == "--benchmark")
            o.bench = true;
        else if (a == "--record")
            o.record = true;
        else if (a == "--replay")
            o.replay = arg();
        else if (a == "--out")
            o.out = arg();
        else if (a == "--no-dashboard")
            o.dashboard = false;
        else if (a == "--pace")
            o.pace = true;
        else if (a == "--hold")
            o.hold = true;
        else if (a == "--symbol") {
            auto v = arg();
            if (v != "BTC/USD" && v != "ETH/USD")
                throw std::invalid_argument("Expected BTC/USD or ETH/USD");
            o.symbols = {std::string(v)};
        } else if (a == "--port")
            o.port = number(1, 65535);
        else if (a == "--duration")
            o.duration = number(1, 31536000) * 1000 * ms;
        else if (a == "--passes")
            o.passes = number(1, 10000);
        else if (a == "--sample-ms")
            o.cfg.sample = number(1, 3600000) * ms;
        else if (a == "--stale-ms")
            o.cfg.stale = number(1, 3600000) * ms;
        else if (a == "--max-delay-ms")
            o.cfg.max_delay = number(0, 3600000) * ms;
        else if (a == "--max-delay-pct")
            o.cfg.delay_percent = static_cast<unsigned>(number(0, 100));
        else if (a == "--imbalance")
            o.cfg.imbalance = threshold(1.);
        else if (a == "--deviation-bps")
            o.cfg.deviation_bps = threshold(10000.);
        else if (a == "--from-ms")
            o.from = number(0, 31536000000) * ms;
        else if (a == "--until-ms")
            o.until = number(1, 31536000000) * ms;
        else if (a == "--horizons-ms") {
            std::string list(arg());
            o.cfg.horizons.clear();
            std::size_t start = 0;
            do {
                auto end = list.find(',', start);
                auto v = json::integer<Ns>(
                    std::string_view(list).substr(start, end == list.npos ? end : end - start));
                if (v <= 0 || v > 60000 || o.cfg.horizons.size() >= 10 ||
                    std::find(o.cfg.horizons.begin(), o.cfg.horizons.end(), v * ms) !=
                        o.cfg.horizons.end())
                    throw std::invalid_argument("Invalid or duplicate horizon (1..60000 ms, up to 10)");
                o.cfg.horizons.push_back(v * ms);
                if (end == list.npos)
                    break;
                start = end + 1;
            } while (true);
        } else
            throw std::invalid_argument("Unknown option " + std::string(a));
    }
    if (o.live == (!o.replay.empty() || o.bench))
        throw std::invalid_argument("Select --live, --replay FILE, or --benchmark");
    if (o.record && !o.live)
        throw std::invalid_argument("--record requires --live");
    if (o.duration && !o.live)
        throw std::invalid_argument("--duration requires --live");
    if ((o.pace || o.hold || o.from || o.until) && (o.live || o.bench))
        throw std::invalid_argument("Replay-only option");
    if (o.hold && !o.dashboard)
        throw std::invalid_argument("--hold requires the dashboard");
    if (o.until && o.until <= o.from)
        throw std::invalid_argument("Empty evaluation period");
    return o;
}
struct Channel {
    Ring<Event, 1024> queue;
    std::atomic<bool> done{};
    std::atomic<std::uint64_t> rejected{}, retries{};
    std::exception_ptr error; // written before release of done; read after join
};
void pause_until(Ns when, const std::function<bool()> &stop) {
    while (!stop()) {
        auto left = when - steady_ns();
        if (left <= 0)
            return;
        std::this_thread::sleep_for(std::chrono::nanoseconds(std::min(left, 20 * ms)));
    }
}
void reliable(Channel &ch, Event &&e, std::stop_token stop) {
    while (!stop.stop_requested()) {
        e.queued = steady_ns();
        if (ch.queue.push(std::move(e)))
            return;
        std::this_thread::yield();
    }
}
void replay(const Options &o, Channel &ch, std::stop_token stop) {
    std::ifstream in(o.replay);
    if (!in)
        throw std::runtime_error("Cannot open replay file: " + o.replay.string());
    std::string line;
    auto start = steady_ns();
    while (!interrupted && !stop.stop_requested() && std::getline(in, line)) {
        Event e = read_event(line);
        if (o.pace)
            pause_until(start + e.time, [&] { return interrupted || stop.stop_requested(); });
        reliable(ch, std::move(e), stop);
    }
    if (in.bad())
        throw std::runtime_error("Replay read failed");
}
#ifdef MICROEDGE_LIVE
void live(const Options &o, Channel &ch, std::stop_token stop) {
    auto start = steady_ns();
    auto ending = [&] {
        return interrupted || stop.stop_requested() || (o.duration && steady_ns() - start >= o.duration);
    };
    unsigned backoff = 1;
    for (std::uint64_t epoch = 1; !ending(); ++epoch) {
        if (epoch > 1)
            ++ch.retries;
        std::string reason = "disconnected";
        auto attempt = steady_ns();
        auto event = [&](Kind k, std::string payload) {
            auto t = steady_ns();
            return Event{k, t - start, utc_us(), t, std::move(payload), epoch};
        };
        auto stopped = [&] { return ending() || ch.rejected.load(std::memory_order_acquire) == epoch; };
        try {
            connect_once(
                o.symbols,
                [&](Kind k, std::string msg) {
                    if (stopped())
                        return false;
                    if (k == Kind::Open)
                        for (const auto &symbol : o.symbols)
                            msg += symbol + " ";
                    auto e = event(k, std::move(msg));
                    if (ch.queue.push(std::move(e)))
                        return true;
                    reason = "queue_overflow";
                    return false;
                },
                stopped);
        } catch (const std::exception &ex) {
            reason = ex.what();
        }
        if (reason != "queue_overflow" && ch.rejected.load() == epoch)
            reason = "resynchronizing";
        reliable(ch, event(Kind::Gap, reason), stop);
        if (ending())
            break;
        std::cerr << "Feed ended (" << reason << "). Retrying in " << backoff << " s\n";
        pause_until(steady_ns() + backoff * 1000 * ms, ending);
        if (steady_ns() - attempt > 60000 * ms)
            backoff = 1;
        else
            backoff = std::min(backoff * 2, 32u);
    }
}
#endif
void save(const fs::path &path, const auto &emit) {
    std::ofstream f(path);
    f.exceptions(std::ios::badbit | std::ios::failbit);
    f.precision(17);
    emit(f);
    f.flush();
}
int run(const Options &o) {
    auto output = o.out.empty()
                      ? fs::path("data") / ((o.bench ? "bench-" : "run-") + std::to_string(utc_us()))
                      : o.out;
    if (o.bench) {
        benchmark(o.replay.empty() ? fs::path(SAMPLE_CAPTURE) : o.replay, output, o.passes, o.cfg,
                  o.symbols);
        std::cout << "Report " << output << '\n';
        return 0;
    }
#ifndef MICROEDGE_LIVE
    if (o.live)
        throw std::runtime_error(
            "This build disables live transport. Install Boost and rebuild with -DMICROEDGE_LIVE=ON.");
#endif
    std::unique_ptr<Dashboard> dash;
    if (o.dashboard) {
        dash = std::make_unique<Dashboard>(o.port);
        std::cout << "Dashboard http://127.0.0.1:" << o.port << '\n';
    }
    std::unique_ptr<Archive> archive;
    if (o.record || !o.out.empty() || !o.live) {
        archive = std::make_unique<Archive>(output, o.record);
        std::cout << "Output " << output << '\n';
        save(output / "settings.txt", [&](auto &f) {
            f << "mode=" << (o.live ? "live" : "replay") << "\nsource=" << o.replay
              << "\nimbalance=" << o.cfg.imbalance << "\ndeviation_bps=" << o.cfg.deviation_bps
              << "\nsample_ns=" << o.cfg.sample << "\nstale_ns=" << o.cfg.stale << "\nmax_delay_pct="
              << (o.cfg.delay_percent ? std::to_string(*o.cfg.delay_percent) : "off")
              << "\nmax_delay_ns=" << o.cfg.max_delay << "\nfrom_ns=" << o.from
              << "\nuntil_ns=" << o.until << "\nhorizons_ns=";
            for (auto h : o.cfg.horizons)
                f << h << ' ';
            f << "\nsymbols=";
            for (auto &s : o.symbols)
                f << s << ' ';
            f << '\n';
        });
    }
    Engine engine(o.cfg, o.symbols, archive.get(), nullptr, dash || archive);
    engine.from = o.from;
    engine.until = o.until;
    Channel ch;
    Telemetry tele;
    std::vector<Ns> latency;
    latency.reserve(2048);
    std::size_t slot = 0;
    Ns previous = steady_ns();
    std::uint64_t frames = 0;
    auto publish = [&](bool force) {
        auto t = steady_ns();
        if (!force && t - previous < 250 * ms)
            return;
        tele.rate = (engine.messages - frames) * 1e9 / std::max<Ns>(1, t - previous);
        frames = engine.messages;
        previous = t;
        tele.retries = ch.retries.load();
        tele.latency = summarize(latency);
        tele.occupancy = ch.queue.occupancy();
        if (dash)
            dash->publish(view(engine, tele, o.live ? "Live" : "Replay"));
    };
    publish(true);
    std::jthread source([&](std::stop_token st) {
        try {
            if (!o.live)
                replay(o, ch, st);
#ifdef MICROEDGE_LIVE
            else
                live(o, ch, st);
#endif
        } catch (...) {
            ch.error = std::current_exception();
        }
        ch.done.store(true, std::memory_order_release);
    });
    for (;;) {
        bool done = ch.done.load(std::memory_order_acquire);
        Event e;
        tele.peak = std::max(tele.peak, ch.queue.occupancy());
        if (!ch.queue.pop(e)) {
            if (done)
                break;
            publish(false);
            std::this_thread::sleep_for(std::chrono::microseconds(50));
            continue;
        }
        if (!engine.consume(e)) {
            ch.rejected.store(e.epoch, std::memory_order_release);
            std::cerr << "Feed invalidated: " << engine.status << '\n';
        }
        if (e.kind == Kind::Frame) {
            auto n = steady_ns() - e.queued;
            if (latency.size() < 2048)
                latency.push_back(n);
            else {
                latency[slot] = n;
                slot = (slot + 1) % 2048;
            }
        }
        publish(false);
    }
    source.join();
    if (ch.error)
        std::rethrow_exception(ch.error);
    engine.finish("session_end");
    engine.connected = false;
    engine.status =
        o.live ? (engine.updates ? "Stopped" : "Stopped without verified data") : "Replay complete";
    publish(true);
    if (archive) {
        archive->flush();
        save(output / "scores.csv", [&](auto &f) { engine.scores(f); });
        save(output / "report.html",
             [&](auto &f) { f << dashboard_report(view(engine, tele, o.live ? "Live" : "Replay")); });
        save(output / "state.json",
             [&](auto &f) { f << view(engine, tele, o.live ? "Live" : "Replay"); });
    }
    std::cout << engine.messages << " frames, " << engine.updates << " verified books, "
              << engine.failures << " checksum failures, " << engine.invalid_frames
              << " invalid frames, " << engine.overflows << " overflow gaps\n";
    if (o.hold)
        while (!interrupted)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return engine.updates ? 0 : 2;
}
} // namespace
int main(int argc, char **argv) {
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);
    try {
        if (argc == 1) {
            std::cout << help;
            return 0;
        }
        return run(options(argc, argv));
    } catch (const std::exception &e) {
        std::cerr << "microedge: " << e.what() << '\n';
        return 1;
    }
}
