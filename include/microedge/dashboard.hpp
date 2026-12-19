#pragma once
#include "microedge/performance.hpp"
#include <atomic>
#include <memory>
#include <thread>
namespace edge {
struct Telemetry {
    double rate{};
    std::size_t occupancy{}, peak{};
    Distribution latency;
    std::uint64_t retries{};
};
std::string view(const Engine &, const Telemetry &, std::string_view mode);
std::string dashboard_report(const std::string &json);
class Dashboard {
    int fd;
    std::atomic<std::shared_ptr<const std::string>> state;
    std::jthread thread;

  public:
    explicit Dashboard(unsigned port);
    ~Dashboard();
    void publish(std::string json);
    Dashboard(const Dashboard &) = delete;
    Dashboard &operator=(const Dashboard &) = delete;
};
} // namespace edge
