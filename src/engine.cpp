#include "microedge/engine.hpp"
#include <algorithm>
#include <iostream>
namespace edge {
Pair::Pair(const Settings &cfg, Audit audit) : research(cfg, std::move(audit)) {}
Engine::Engine(Settings cfg, const std::vector<std::string> &symbols, Archive *out, Timings *perf,
               bool display)
    : config(std::move(cfg)), archive(out), timings(perf), visuals(display) {
    for (const auto &symbol : symbols) {
        auto [it, ok] = pairs.try_emplace(symbol, config,
                                          [this, symbol](const Prediction &p, Ns t, auto a, auto why) {
                                              audit(symbol, p, t, a, why);
                                          });
        if (!ok)
            throw std::invalid_argument("Duplicate symbol");
        if (perf)
            it->second.research.signal_timing = [perf](Ns n) { perf->signal.push_back(n); };
    }
}
void Engine::audit(const std::string &symbol, const Prediction &p, Ns t, std::optional<Direction> actual,
                   std::string_view why) {
    auto &pair = pairs.at(symbol);
    if (archive)
        archive->prediction(symbol, p, t, actual, why, pair.latest ? &*pair.latest : nullptr);
    if (!visuals)
        return;
    if (why.empty())
        pair.latest_call = p;
    else {
        pair.history.push_back(
            {p.at, p.horizon, t - p.at - p.horizon, p.calls[4], actual, std::string(why)});
        if (pair.history.size() > 180)
            pair.history.pop_front();
    }
}
void Pair::reset(Ns t, std::string_view why) {
    research.invalidate(t, why);
    book.clear();
    window = {};
    last.reset();
    latest.reset();
    new_chart_segment = true;
    latest_call.reset();
    stale = false;
    expected = false;
}
void Engine::boundary(Ns t, std::string_view why) {
    for (auto &[_, p] : pairs)
        p.reset(t, why);
    connected = false;
    status = why;
}
void Engine::finish(std::string_view why) {
    for (auto &[_, p] : pairs)
        p.research.invalidate(now, why);
}
void Engine::age(Ns t) {
    for (auto &[_, p] : pairs) {
        if (p.last && !p.stale && t - *p.last > config.stale) {
            ++stale_events;
            p.stale = true;
            p.research.invalidate(t, "stale");
            p.latest.reset();
            p.latest_call.reset();
            p.window = {};
            p.new_chart_segment = true;
        }
        p.research.expire(t);
    }
}
bool Engine::consume(const Event &e) {
    if (e.time < now)
        throw std::invalid_argument("Non-monotonic recording");
    now = e.time;
    if (archive && archive->raw.is_open())
        write_event(archive->raw, e);
    if (e.kind == Kind::Open) {
        boundary(now, "new_epoch");
        connected = true;
        status = "Subscribed";
        opened = now;
        ++opens;
        for (auto &[symbol, p] : pairs)
            p.expected = e.payload.find(symbol) != std::string::npos;
        return true;
    }
    if (e.kind == Kind::Gap) {
        if (e.payload == "queue_overflow")
            ++overflows;
        boundary(now, e.payload);
        return true;
    }
    if (connected && now - opened > 12000 * ms &&
        std::any_of(pairs.begin(), pairs.end(),
                    [](const auto &entry) { return entry.second.expected && !entry.second.last; })) {
        boundary(now, "snapshot_timeout");
        return false;
    }
    age(now);
    if (e.kind == Kind::Tick)
        return true;
    ++messages;
    if (!connected) {
        ++ignored;
        return true;
    }
    auto start = steady_ns();
    Message message;
    auto &changes = message.books;
    try {
        message = decode(e.payload);
        if (timings)
            timings->parse.push_back(steady_ns() - start);
        if (auto it = pairs.find(message.unsubscribed); it != pairs.end())
            it->second.reset(now, "unsubscribed");
        for (const auto &c : changes) {
            auto it = pairs.find(c.symbol);
            if (it == pairs.end())
                continue;
            auto &p = it->second;
            if (c.snapshot) {
                p.research.invalidate(now, "snapshot");
                p.window = {};
                p.new_chart_segment = true;
                p.latest_call.reset();
            }
            auto begin = steady_ns();
            p.book.apply(c);
            if (timings)
                timings->update.push_back(steady_ns() - begin);
        }
    } catch (const std::ios_base::failure &) {
        throw;
    } catch (const std::exception &err) {
        if (dynamic_cast<const ChecksumError *>(&err))
            ++failures;
        ++invalid_frames;
        boundary(now, err.what());
        return false;
    }
    // One observation per symbol per wire message, after every CRC in it passed.
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        auto found = pairs.find(it->symbol);
        if (found == pairs.end() || std::any_of(std::next(it), changes.end(),
                                                [&](const Change &c) { return c.symbol == it->symbol; }))
            continue;
        auto &p = found->second;
        auto begin = steady_ns();
        p.latest = measure(p.book, p.window);
        if (timings)
            timings->indicators.push_back(steady_ns() - begin);
        auto &f = *p.latest;
        p.last = now;
        p.stale = false;
        p.exchange = it->timestamp;
        if (visuals) {
            p.displayed_book = p.book;
            p.last_verified = f;
            if (p.new_chart_segment) {
                p.chart.clear();
                p.new_chart_segment = false;
            }
        }
        ++updates;
        if (archive)
            archive->observe(it->symbol, e, it->timestamp, f);
        if (until && now >= until)
            p.research.invalidate(now, "period_end");
        else if (now >= from)
            p.research.observe(now, e.utc, f);
        if (visuals && (p.chart.empty() || now - p.chart.back().ns >= 100 * ms)) {
            p.chart.push_back({now, f.mid, f.micro, f.obi});
            if (p.chart.size() > 300)
                p.chart.pop_front();
        }
    }
    if (timings)
        timings->local.push_back(steady_ns() - start);
    return true;
}
void Engine::scores(std::ostream &out) const {
    bool header = true;
    for (auto &[symbol, p] : pairs) {
        write_scores(out, symbol, p.research, header);
        header = false;
    }
}
} // namespace edge
