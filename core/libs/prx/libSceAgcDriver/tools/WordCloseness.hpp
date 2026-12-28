#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_WORDCLOSENESS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_WORDCLOSENESS_HPP

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace AgcDriver {

struct WordCloseness {
    std::string_view format;
    std::uint64_t same = 0;
    std::uint64_t rounding = 0;
    std::uint64_t minor = 0;
    std::uint64_t major = 0;
    double higher = 0;

    std::uint64_t Words() const { return same + rounding + minor + major; }
};

WordCloseness CompareWords(std::span<const std::byte> reference, std::span<const std::byte> tested);

}

#endif
