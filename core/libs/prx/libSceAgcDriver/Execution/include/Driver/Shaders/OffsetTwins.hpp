#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SHADERS_OFFSETTWINS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SHADERS_OFFSETTWINS_HPP

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace AgcDriver::DriverDetail {

struct MaskedOffset {
    std::uint32_t programCounter;
    std::int32_t value;

    bool operator==(const MaskedOffset&) const = default;
};

struct OffsetMaskedCode {
    std::uint64_t hash = 0;
    std::size_t words = 0;
    std::vector<MaskedOffset> offsets;
};

OffsetMaskedCode MaskImmediateOffsets(std::span<const std::uint32_t> code);

class OffsetTwinTable {
public:
    std::optional<std::string> Note(std::uint64_t address, std::span<const std::uint32_t> code) noexcept;

private:
    std::optional<std::string> Record(std::uint64_t address, std::span<const std::uint32_t> code);

    struct First {
        std::uint64_t address;
        std::size_t words;
        std::vector<MaskedOffset> offsets;
        std::unordered_set<std::uint64_t> variants;
    };

    std::mutex mutex;
    std::unordered_map<std::uint64_t, First> firsts;
    std::unordered_set<std::uint64_t> reported;
    std::size_t families = 0;
    std::size_t extraCopies = 0;
};

}

#endif
