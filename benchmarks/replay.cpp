#include "microedge/levels.hpp"
#include "microedge/performance.hpp"
#include "microedge/ring.hpp"
#include <algorithm>
#include <array>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <thread>

namespace edge {
namespace {
struct Ticket {
    std::size_t index{};
    Ns admitted{};
};
class LockedQueue {
    std::array<Ticket, 1024> slots{};
    std::size_t head{}, tail{};
    std::mutex mutex;

  public:
    bool push(Ticket item) {
        std::lock_guard guard(mutex);
        if (head - tail == slots.size())
            return false;
        slots[head++ & (slots.size() - 1)] = item;
        return true;
    }
    bool pop(Ticket &item) {
        std::lock_guard guard(mutex);
        if (head == tail)
            return false;
        item = slots[tail++ & (slots.size() - 1)];
        return true;
    }
    auto occupancy() {
        std::lock_guard guard(mutex);
        return head - tail;
    }
};
struct Throughput {
    double frames_s;
    std::uint64_t frames, invalid, overflow;
    std::size_t peak;
    std::vector<Ns> latency;
};
template <class Q>
Throughput pipeline(const std::vector<Event> &events, unsigned passes, const Settings &cfg,
                    const std::vector<std::string> &symbols) {
    Q q;
    std::vector<Ns> latency;
    latency.reserve(events.size() * passes);
    std::uint64_t frames = 0, invalid = 0, overflow = 0;
    std::size_t peak = 0;
    std::atomic<bool> abort{};
    auto start = steady_ns();
    std::jthread producer([&] {
        for (unsigned n = 0; n < passes && !abort.load(); ++n)
            for (std::size_t i = 0; i < events.size(); ++i) {
                while (!q.push(Ticket{i, steady_ns()})) {
                    if (abort.load())
                        return;
                    std::this_thread::yield();
                }
            }
    });
    try {
        for (unsigned n = 0; n < passes; ++n) {
            Engine e(cfg, symbols, nullptr, nullptr, false);
            for (std::size_t i = 0; i < events.size(); ++i) {
                Ticket ticket;
                peak = std::max(peak, q.occupancy());
                while (!q.pop(ticket))
                    std::this_thread::yield();
                if (ticket.index != i)
                    throw std::logic_error("Queue FIFO violation");
                e.consume(events[i]);
                if (events[i].kind == Kind::Frame)
                    latency.push_back(steady_ns() - ticket.admitted);
            }
            frames += e.messages;
            invalid += e.invalid_frames;
            overflow += e.overflows;
        }
    } catch (...) {
        abort.store(true);
        throw;
    }
    producer.join();
    return {
        frames / (1e-9 * (steady_ns() - start)), frames, invalid, overflow, peak, std::move(latency)};
}
struct Containers {
    std::map<std::int64_t, Level, std::greater<>> bids;
    std::map<std::int64_t, Level> asks;
    std::vector<Level> bv, av;
};
void storage(const Change &c, Containers &b, std::vector<Ns> &vector_ns, std::vector<Ns> &map_ns,
             bool reverse) {
    if (c.snapshot)
        b = {};
    auto tree = [](auto &levels, const auto &changes) {
        for (const auto &l : changes) {
            if (l.qty.units)
                levels.insert_or_assign(l.price.units, l);
            else
                levels.erase(l.price.units);
        }
        while (levels.size() > 10)
            levels.erase(std::prev(levels.end()));
    };
    auto run_map = [&] {
        auto t = steady_ns();
        tree(b.asks, c.asks);
        tree(b.bids, c.bids);
        map_ns.push_back(steady_ns() - t);
    };
    auto run_vector = [&] {
        auto t = steady_ns();
        edit_levels(b.av, c.asks, std::less<>{});
        edit_levels(b.bv, c.bids, std::greater<>{});
        vector_ns.push_back(steady_ns() - t);
    };
    if (reverse) {
        run_map();
        run_vector();
    } else {
        run_vector();
        run_map();
    }
    auto equal = [](const auto &m, const auto &v) {
        return std::equal(m.begin(), m.end(), v.begin(), v.end(), [](const auto &a, const auto &l) {
            auto &r = a.second;
            return r.price.units == l.price.units && r.price.scale == l.price.scale &&
                   r.qty.units == l.qty.units && r.qty.scale == l.qty.scale;
        });
    };
    if (!equal(b.asks, b.av) || !equal(b.bids, b.bv))
        throw std::logic_error("Storage A/B diverged");
}
} // namespace
void benchmark(const std::filesystem::path &path, const std::filesystem::path &output, unsigned passes,
               const Settings &cfg, const std::vector<std::string> &symbols) {
    std::ifstream in(path);
    if (!in)
        throw std::runtime_error("Cannot read capture: " + path.string());
    std::vector<Event> events;
    std::string line;
    while (std::getline(in, line))
        events.push_back(read_event(line));
    if (in.bad())
        throw std::runtime_error("Capture read failed");
    Timings samples;
    std::vector<Ns> vectors, maps;
    std::uint64_t updated = 0;
    for (unsigned n = 0; n <= passes; ++n) {
        Engine engine(cfg, symbols, nullptr, n ? &samples : nullptr, false);
        std::map<std::string, Containers> shadow;
        for (auto &event : events) {
            if (event.kind == Kind::Open || event.kind == Kind::Gap)
                shadow.clear();
            auto before = engine.updates;
            if (!engine.consume(event) || engine.updates == before || n == 0)
                continue;
            for (auto &c : decode(event.payload).books)
                if (engine.pairs.contains(c.symbol))
                    storage(c, shadow[c.symbol], vectors, maps, n % 2);
        }
        if (!engine.updates)
            throw std::runtime_error("Capture contains no checksum-verified books for requested pairs");
        updated = engine.updates;
    }
    auto fast = pipeline<Ring<Ticket, 1024>>(events, passes, cfg, symbols);
    auto locked = pipeline<LockedQueue>(events, passes, cfg, symbols);
    if (fast.frames != locked.frames || fast.invalid != locked.invalid)
        throw std::logic_error("Queue workloads differ");
    if (!output.parent_path().empty())
        std::filesystem::create_directories(output.parent_path());
    if (!std::filesystem::create_directory(output))
        throw std::runtime_error("Benchmark output directory exists");
    std::ofstream csv(output / "latencies.csv");
    csv.exceptions(std::ios::failbit | std::ios::badbit);
    csv << "stage,n,mean_ns,p50_ns,p95_ns,p99_ns,max_ns\n";
    auto report = [&](std::string_view name, std::vector<Ns> &v) {
        auto d = summarize(std::move(v));
        csv << name << ',' << d.n << ',' << d.mean << ',' << d.p50 << ',' << d.p95 << ',' << d.p99 << ','
            << d.maximum << '\n';
        std::cout << name << "  p50 " << d.p50 << " ns  p99 " << d.p99 << " ns\n";
    };
    report("json_decode", samples.parse);
    report("book_with_crc", samples.update);
    report("indicators", samples.indicators);
    report("signal_cohort", samples.signal);
    report("frame_service", samples.local);
    report("vector_edits", vectors);
    report("map_edits", maps);
    report("spsc_queue_to_processed", fast.latency);
    report("mutex_queue_to_processed", locked.latency);
    std::ofstream queues(output / "queues.csv");
    queues.exceptions(std::ios::failbit | std::ios::badbit);
    queues << "queue,frames,frames_per_s,peak_slots,recorded_overflows,invalid_frames,transport_drops\n";
    auto expected_frames =
        static_cast<std::uint64_t>(std::count_if(events.begin(), events.end(),
                                                 [](const Event &e) { return e.kind == Kind::Frame; })) *
        passes;
    auto row = [&](const char *name, const Throughput &v) {
        queues << name << ',' << v.frames << ',' << v.frames_s << ',' << v.peak << ',' << v.overflow
               << ',' << v.invalid << ',' << (expected_frames - v.frames) << '\n';
    };
    row("spsc", fast);
    row("mutex", locked);
    utsname machine{};
    uname(&machine);
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    std::ifstream cpu("/proc/cpuinfo");
    std::string model;
    while (std::getline(cpu, model) && !model.starts_with("model name")) {
    }
    std::ofstream meta(output / "conditions.txt");
    meta.exceptions(std::ios::failbit | std::ios::badbit);
    meta << "capture=" << path << "\npasses=" << passes << "\nverified_books_per_pass=" << updated
         << "\ncompiler=" << __VERSION__ << "\nbuild=" << BUILD_INFO << "\nkernel=" << machine.release
         << "\narch=" << machine.machine << "\n"
         << model << "\nhardware_threads=" << std::thread::hardware_concurrency()
         << "\npeak_rss_kib=" << usage.ru_maxrss
         << "\nwarmup_passes=1\ninput_preloaded=true\ndashboard=false\nrecording=false\n";
    meta << "symbols=";
    for (const auto &symbol : symbols)
        meta << symbol << ' ';
    meta << "\nhorizons_ns=";
    for (auto h : cfg.horizons)
        meta << h << ' ';
    meta << "\nsample_ns=" << cfg.sample
         << "\nmax_delay_pct=" << (cfg.delay_percent ? std::to_string(*cfg.delay_percent) : "off")
         << "\nmax_delay_ns=" << cfg.max_delay << "\nstale_ns=" << cfg.stale
         << "\nimbalance=" << cfg.imbalance << "\ndeviation_bps=" << cfg.deviation_bps << '\n';
    csv.flush();
    queues.flush();
    meta.flush();
}
} // namespace edge
