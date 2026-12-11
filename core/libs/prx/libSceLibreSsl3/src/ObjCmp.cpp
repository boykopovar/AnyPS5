#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceLibreSsl3/include/Api.hpp"

namespace {
struct Object {
    const char* shortName;
    const char* longName;
    int nid;
    int length;
    const unsigned char* data;
    int flags;
};
static_assert(sizeof(Object) == 40 && offsetof(Object, length) == 20 && offsetof(Object, data) == 24);
}

extern "C" int APS5_VABI OBJ_cmp_nid_postfix(const void* first, const void* second) {
    if (!first || !second) throw std::invalid_argument(std::string(__func__) + ": null object");
    Object left{};
    Object right{};
    if (!GuestCopyIn_nid_no_patch(&left, first, sizeof(left)))
        throw std::invalid_argument(std::string(__func__) + ": unreadable object");
    if (!GuestCopyIn_nid_no_patch(&right, second, sizeof(right)))
        throw std::invalid_argument(std::string(__func__) + ": unreadable object");
    const std::int64_t difference = static_cast<std::int64_t>(left.length) - right.length;
    if (difference < std::numeric_limits<int>::min() || difference > std::numeric_limits<int>::max()) {
        throw std::overflow_error(std::string(__func__) + ": length difference overflows int");
    }
    if (difference != 0) return static_cast<int>(difference);
    if (left.length < 0) throw std::invalid_argument(std::string(__func__) + ": negative encoded length");
    if (left.length > 0 && (!left.data || !right.data)) throw std::invalid_argument(std::string(__func__) + ": invalid encoded data");
    unsigned char leftChunk[4096];
    unsigned char rightChunk[4096];
    for (std::size_t index = 0; index < static_cast<std::size_t>(left.length);) {
        const std::size_t step = std::min(sizeof(leftChunk), static_cast<std::size_t>(left.length) - index);
        const auto leftAddress = reinterpret_cast<std::uintptr_t>(left.data) + index;
        const auto rightAddress = reinterpret_cast<std::uintptr_t>(right.data) + index;
        if (!GuestCopyIn_nid_no_patch(leftChunk, reinterpret_cast<const void*>(leftAddress), step))
            throw std::invalid_argument(std::string(__func__) + ": unreadable encoded data");
        if (!GuestCopyIn_nid_no_patch(rightChunk, reinterpret_cast<const void*>(rightAddress), step))
            throw std::invalid_argument(std::string(__func__) + ": unreadable encoded data");
        for (std::size_t offset = 0; offset < step; ++offset) {
            if (leftChunk[offset] != rightChunk[offset])
                return static_cast<int>(leftChunk[offset]) - static_cast<int>(rightChunk[offset]);
        }
        index += step;
    }
    return 0;
}
