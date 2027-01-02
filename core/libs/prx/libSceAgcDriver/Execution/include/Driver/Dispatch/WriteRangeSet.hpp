#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DISPATCH_WRITERANGESET_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DISPATCH_WRITERANGESET_HPP

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <utility>
#include <vector>

namespace AgcDriver::DriverDetail {

class WriteRangeSet {
public:
    using Range = std::pair<std::uint64_t, std::uint64_t>;

    void Add(std::uint64_t begin, std::uint64_t end) {
        if (begin >= end) {
            points.emplace_back(begin, end);
            return;
        }
        auto first = ranges.lower_bound(begin);
        if (first != ranges.begin()) {
            const auto previous = std::prev(first);
            if (previous->second > begin) first = previous;
        }
        while (first != ranges.end() && first->first < end) {
            begin = std::min(begin, first->first);
            end = std::max(end, first->second);
            first = ranges.erase(first);
        }
        ranges.emplace(begin, end);
    }

    bool Overlaps(std::uint64_t begin, std::uint64_t end) const {
        if (begin > end) return true;
        if (begin == end) {
            auto found = ranges.upper_bound(begin);
            if (found == ranges.begin()) return false;
            --found;
            if (found->first < begin && begin < found->second) return true;
        } else {
            const auto first = ranges.lower_bound(begin);
            if (first != ranges.begin()) {
                const auto previous = std::prev(first);
                if (previous->second > begin) return true;
            }
            if (first != ranges.end() && first->first < end) return true;
        }
        return std::any_of(points.begin(), points.end(), [&](const Range& point) { return point.first < end && begin < point.second; });
    }

private:
    std::map<std::uint64_t, std::uint64_t> ranges;
    std::vector<Range> points;
};

}

#endif
