#include "microedge/market.hpp"
#include "microedge/json.hpp"
#include "microedge/levels.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <zlib.h>

namespace edge {
namespace {
constexpr std::array<std::int64_t, 9> powers{1,      10,      100,      1000,     10000,
                                             100000, 1000000, 10000000, 100000000};
}
Decimal Decimal::parse(std::string_view token) {
    if (token.empty() || token.size() > 64 || token.front() == '-')
        throw std::invalid_argument("Invalid unsigned decimal");
    auto e = token.find_first_of("eE");
    int exponent = 0;
    if (e != token.npos) {
        auto exp = token.substr(e + 1);
        if (exp.starts_with('+'))
            exp.remove_prefix(1);
        exponent = json::integer<int>(exp);
        if (exponent < -32 || exponent > 32)
            throw std::out_of_range("Decimal exponent");
        token = token.substr(0, e);
    }
    auto dot = token.find('.');
    int scale = dot == token.npos ? 0 : static_cast<int>(token.size() - dot - 1);
    scale -= exponent;
    if (scale > 8)
        throw std::out_of_range("Unsupported decimal precision");
    std::string digits(token);
    if (dot != token.npos)
        digits.erase(dot, 1);
    if (scale < 0) {
        digits.append(static_cast<std::size_t>(-scale), '0');
        scale = 0;
    }
    auto raw = json::integer<std::uint64_t>(digits);
    auto factor = powers[8 - scale];
    if (raw > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max() / factor))
        throw std::out_of_range("Fixed-point overflow");
    return {static_cast<std::int64_t>(raw) * factor, static_cast<unsigned>(scale)};
}
std::string Decimal::digits() const {
    return std::to_string(units / powers.at(8 - scale));
}
Message decode(std::string_view wire) {
    using namespace json;
    auto doc = parse(wire);
    if (auto success = find(*doc, "success"); success && success->type != json_type_true)
        throw std::invalid_argument("Exchange rejected request");
    auto ch = find(*doc, "channel");
    if (!ch) {
        if (auto method = find(*doc, "method")) {
            const auto action = string(*method);
            if (action != "subscribe" && action != "unsubscribe")
                throw std::invalid_argument("Unexpected exchange response");
            if (get(*doc, "success").type != json_type_true)
                throw std::invalid_argument("Invalid acknowledgement");
            auto &ack = get(*doc, "result");
            if (string(get(ack, "channel")) != "book" ||
                integer<unsigned>(number(get(ack, "depth"))) != 10)
                throw std::invalid_argument("Unexpected subscription");
            Message m;
            if (action == "unsubscribe")
                m.unsubscribed = string(get(ack, "symbol"));
            return m;
        }
        throw std::invalid_argument("Missing channel");
    }
    auto channel = string(*ch);
    if (channel == "heartbeat" || channel == "status")
        return {};
    if (channel != "book")
        throw std::invalid_argument("Unexpected channel");
    auto type = string(get(*doc, "type"));
    if (type != "snapshot" && type != "update")
        throw std::invalid_argument("Unexpected book message type");
    Message result;
    each(get(*doc, "data"), [&](const Value &data) {
        Change c;
        c.snapshot = type == "snapshot";
        c.symbol = string(get(data, "symbol"));
        if (auto stamp = find(data, "timestamp"))
            c.timestamp = string(*stamp);
        c.crc = integer<std::uint32_t>(number(get(data, "checksum")));
        auto side = [&](const char *name, std::vector<Level> &levels) {
            auto p = find(data, name);
            if (!p && !c.snapshot)
                return;
            if (!p)
                throw std::invalid_argument("Incomplete snapshot");
            each(*p, [&](const Value &l) {
                Level row{Decimal::parse(number(get(l, "price"))),
                          Decimal::parse(number(get(l, "qty")))};
                if (row.price.units == 0)
                    throw std::invalid_argument("Zero price");
                levels.push_back(row);
            });
        };
        side("asks", c.asks);
        side("bids", c.bids);
        result.books.push_back(std::move(c));
    });
    if (result.books.empty())
        throw std::invalid_argument("Empty book message");
    return result;
}
Book::Book() {
    bids_.reserve(24);
    asks_.reserve(24);
}
void Book::clear() {
    ready_ = false;
    bids_.clear();
    asks_.clear();
}
void Book::apply(const Change &c) {
    if (c.snapshot)
        clear();
    else if (!ready_)
        throw std::runtime_error("Update before valid snapshot");
    try {
        edit_levels(asks_, c.asks, std::less<>{});
        edit_levels(bids_, c.bids, std::greater<>{});
        if (bids_.empty() || asks_.empty() || bids_[0].price.units >= asks_[0].price.units)
            throw std::runtime_error("Empty or crossed book");
        if (checksum() != c.crc)
            throw ChecksumError("Book checksum mismatch");
        ready_ = true;
    } catch (...) {
        clear();
        throw;
    }
}
std::uint32_t Book::checksum() const {
    uLong crc = crc32(0, Z_NULL, 0);
    auto append = [&](Decimal d) {
        char digits[32];
        auto [end, ec] = std::to_chars(digits, digits + sizeof digits, d.units / powers[8 - d.scale]);
        if (ec != std::errc{})
            throw std::logic_error("Checksum conversion");
        crc = crc32(crc, reinterpret_cast<const Bytef *>(digits), static_cast<uInt>(end - digits));
    };
    for (auto levels : {asks(), bids()})
        for (const auto &row : levels) {
            append(row.price);
            append(row.qty);
        }
    return static_cast<std::uint32_t>(crc);
}
std::optional<double> Window::observe(double mid) {
    if (!(mid > 0) || !std::isfinite(mid))
        throw std::domain_error("Invalid mid");
    if (previous_ > 0) {
        returns_[next_] = std::log1p((mid - previous_) / previous_);
        next_ = (next_ + 1) % returns_.size();
        count_ = std::min(count_ + 1, returns_.size());
    }
    previous_ = mid;
    if (count_ < 2)
        return {};
    double mean = std::accumulate(returns_.begin(), returns_.begin() + count_, 0.) / count_;
    double sum = 0;
    for (std::size_t i = 0; i < count_; ++i)
        sum += std::pow(returns_[i] - mean, 2);
    return std::sqrt(sum / (count_ - 1));
}
Indicators measure(const Book &book, Window &window) {
    if (!book.ready())
        throw std::domain_error("Unsynchronized book");
    auto b = book.bids(), a = book.asks();
    Indicators f;
    f.bid = b[0].price.value();
    f.ask = a[0].price.value();
    f.mid_key = static_cast<std::uint64_t>(b[0].price.units) + a[0].price.units;
    f.mid = static_cast<double>(f.mid_key) / 2e8;
    f.spread = static_cast<double>(a[0].price.units - b[0].price.units) / 1e8;
    f.bps = f.spread / f.mid * 10000;
    constexpr int depths[]{1, 5, 10};
    for (int k = 0; k < 3; ++k) {
        auto volume = [&](auto side) {
            double v = 0;
            for (auto &l : side.first(std::min<std::size_t>(depths[k], side.size())))
                v += l.qty.value();
            return v;
        };
        auto bv = f.bid_volume[k] = volume(b), av = f.ask_volume[k] = volume(a);
        f.obi[k] = (bv - av) / (bv + av);
    }
    f.deviation = f.spread * .5 * f.obi[0];
    f.micro = f.mid + f.deviation;
    f.volatility = window.observe(f.mid);
    return f;
}
} // namespace edge
