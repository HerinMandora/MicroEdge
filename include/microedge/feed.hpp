#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
namespace edge {
using Clock = std::chrono::steady_clock;
using Ns = std::int64_t;
inline Ns steady_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}
inline Ns utc_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}
constexpr Ns ms = 1'000'000;
enum class Kind { Open, Frame, Tick, Gap };
struct Event {
    Kind kind{};
    Ns time{}, utc{}, queued{};
    std::string payload;
    std::uint64_t epoch{};
};
// Executes one attempt on the caller's thread. An exception or a false sink
// return ends the connection. The supervisor owns retry and epoch boundaries.
using Sink = std::function<bool(Kind, std::string)>;
void connect_once(const std::vector<std::string> &symbols, const Sink &sink,
                  const std::function<bool()> &stop);
} // namespace edge
