#pragma once
#include "microedge/market.hpp"
#include <algorithm>
namespace edge {
template <class Compare>
void edit_levels(std::vector<Level> &levels, const std::vector<Level> &changes, Compare before) {
    for (const auto &row : changes) {
        auto it =
            std::lower_bound(levels.begin(), levels.end(), row.price.units,
                             [&](const Level &l, std::int64_t p) { return before(l.price.units, p); });
        if (it != levels.end() && it->price.units == row.price.units) {
            if (row.qty.units)
                *it = row;
            else
                levels.erase(it);
        } else if (row.qty.units)
            levels.insert(it, row);
    }
    if (levels.size() > 10)
        levels.resize(10);
}
} // namespace edge
