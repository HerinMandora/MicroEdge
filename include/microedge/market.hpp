#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace edge {
struct Decimal {
    std::int64_t units{}; // scale 10^-8
    unsigned scale{};     // exchange's printed fractional precision
    static Decimal parse(std::string_view);
    double value() const {
        return static_cast<double>(units) / 1e8;
    }
    std::string digits() const;
};
struct Level {
    Decimal price, qty;
};
struct Change {
    std::string symbol, timestamp;
    bool snapshot{};
    std::uint32_t crc{};
    std::vector<Level> bids, asks;
};
struct Message {
    std::vector<Change> books;
    std::string unsubscribed;
};
Message decode(std::string_view wire);
struct ChecksumError : std::runtime_error {
    using runtime_error::runtime_error;
};
class Book {
    std::vector<Level> bids_, asks_;
    bool ready_{};

  public:
    Book();
    void apply(const Change &);
    void clear();
    bool ready() const {
        return ready_;
    }
    std::span<const Level> bids() const {
        return bids_;
    }
    std::span<const Level> asks() const {
        return asks_;
    }
    std::uint32_t checksum() const;
};
struct Indicators {
    double bid{}, ask{}, mid{}, spread{}, bps{}, micro{}, deviation{};
    std::uint64_t mid_key{};
    std::array<double, 3> obi{}, bid_volume{}, ask_volume{};
    std::optional<double> volatility;
};
class Window {
    std::array<double, 64> returns_{};
    std::size_t next_{}, count_{};
    double previous_{};

  public:
    std::optional<double> observe(double mid);
};
Indicators measure(const Book &, Window &);
} // namespace edge
