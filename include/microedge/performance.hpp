#pragma once
#include "microedge/engine.hpp"
namespace edge {
struct Distribution {
    std::size_t n{};
    double mean{};
    Ns p50{}, p95{}, p99{}, maximum{};
};
Distribution summarize(std::vector<Ns> values);
void benchmark(const std::filesystem::path &capture, const std::filesystem::path &output,
               unsigned passes, const Settings &, const std::vector<std::string> &);
} // namespace edge
