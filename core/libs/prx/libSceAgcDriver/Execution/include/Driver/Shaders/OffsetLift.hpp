#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SHADERS_OFFSETLIFT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_SHADERS_OFFSETLIFT_HPP

#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace AgcDriver::DriverDetail {

using OffsetLiftRecord = std::map<std::uint64_t, std::vector<std::uint32_t>>;

inline constexpr std::string_view OffsetLiftRecordHeader = "aps5-offset-lift-families 1";

std::string FormatOffsetLiftRecord(const OffsetLiftRecord& record);
OffsetLiftRecord ParseOffsetLiftRecord(std::string_view text);
OffsetLiftRecord LoadOffsetLiftRecord(const std::filesystem::path& path);
bool SaveOffsetLiftRecord(const std::filesystem::path& path, const OffsetLiftRecord& record);
bool IsLiftedOffsetFailure(const std::exception& failure) noexcept;
std::filesystem::path OffsetLiftRecordPath();

class OffsetLiftRegistry {
public:
    explicit OffsetLiftRegistry(OffsetLiftRecord record = {});

    std::vector<std::uint32_t> Plan(std::uint64_t address, std::span<const std::uint32_t> code);
    void Refuse(std::span<const std::uint32_t> code, bool forget);
    OffsetLiftRecord Record() const;
    bool TakeChanged();

    struct Counts {
        std::size_t families = 0;
        std::size_t liftedPlans = 0;
        std::size_t widenings = 0;
        std::size_t fromRecord = 0;
        std::size_t refused = 0;
    };
    Counts Totals() const;

private:
    struct Family {
        std::uint64_t firstAddress = 0;
        std::size_t words = 0;
        std::vector<std::uint32_t> programCounters;
        std::vector<std::int32_t> values;
        std::vector<bool> liftable;
        std::vector<std::uint32_t> varying;
        bool literal = false;
        bool differed = false;
        std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> plans;
    };

    mutable std::mutex mutex;
    OffsetLiftRecord record;
    std::unordered_map<std::uint64_t, Family> families;
    std::unordered_set<std::uint64_t> refused;
    bool changed = false;
    Counts counts;
};

class OffsetLiftPlanner {
public:
    struct Result {
        std::vector<std::uint32_t> plan;
        bool announce = false;
        std::optional<std::string> failure;
    };
    explicit OffsetLiftPlanner(OffsetLiftRecord record = {});
    Result Plan(std::uint64_t address, const std::shared_ptr<const void>& owner, std::size_t codeOffset, std::span<const std::uint32_t> code);
    void Refuse(std::uint64_t address, std::span<const std::uint32_t> code, bool forget);
    OffsetLiftRegistry& Registry() { return registry; }

private:
    struct Known {
        std::weak_ptr<const void> owner;
        std::size_t codeOffset = 0;
        std::size_t refusals = 0;
        std::vector<std::uint32_t> plan;
    };
    OffsetLiftRegistry registry;
    std::mutex mutex;
    std::unordered_map<std::uint64_t, Known> known;
};

}

#endif
