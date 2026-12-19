#include "microedge/performance.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
namespace edge {
Distribution summarize(std::vector<Ns> v) {
    if (v.empty())
        return {};
    std::sort(v.begin(), v.end());
    auto q = [&](double p) { return v[static_cast<std::size_t>(std::ceil(v.size() * p)) - 1]; };
    return {v.size(), std::accumulate(v.begin(), v.end(), 0.) / v.size(), q(.5), q(.95), q(.99),
            v.back()};
}
} // namespace edge
