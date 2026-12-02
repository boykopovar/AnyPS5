#ifndef CORE_SHADER_RECOMPILER_SHADERCACHEBUDGET_HPP
#define CORE_SHADER_RECOMPILER_SHADERCACHEBUDGET_HPP

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ShaderRecompiler::ShaderCacheBudget {

using Clock = std::chrono::system_clock;

inline constexpr std::uint64_t DefaultMaxMiB = 32768;
inline constexpr std::size_t DefaultKeepVersions = 1;
inline constexpr auto UnusedVersionAge = std::chrono::hours(24 * 14);
inline constexpr auto InUseWindow = std::chrono::hours(1);
inline constexpr auto StampInterval = std::chrono::minutes(10);

struct Settings {
    std::uint64_t maxBytes = DefaultMaxMiB << 20u;
    std::size_t keepVersions = DefaultKeepVersions;
};

[[nodiscard]] Settings ReadSettings();

[[nodiscard]] std::uint64_t TrimTarget(std::uint64_t maxBytes);

struct Version {
    std::filesystem::path path;
    std::optional<Clock::time_point> used;
};

[[nodiscard]] bool IsVersionName(const std::filesystem::path& name);
[[nodiscard]] bool IsRetiredName(const std::filesystem::path& name);
[[nodiscard]] std::filesystem::path RetiredName(const std::filesystem::path& version);
[[nodiscard]] std::vector<std::filesystem::path> StaleVersions(std::vector<Version> siblings, std::size_t keepVersions, Clock::time_point now);

struct EntryId {
    std::uint64_t high = 0;
    std::uint64_t low = 0;
    friend bool operator==(const EntryId&, const EntryId&) = default;
};

[[nodiscard]] std::string EntryFileName(EntryId id);
[[nodiscard]] std::optional<EntryId> ParseEntryName(const std::filesystem::path& name);

void ScanEntries(const std::filesystem::path& directory, const std::atomic<bool>& stop, const std::function<void(EntryId, std::uint64_t, Clock::time_point)>& visit);
bool RemoveRetired(const std::filesystem::path& retired, const std::atomic<bool>& stop);

class Index {
public:
    struct Victim {
        EntryId id;
        std::uint64_t bytes = 0;
    };

    enum class Touched {
        Recent,
        Refreshed,
        Unknown,
    };

    void Note(EntryId id, std::uint64_t bytes, Clock::time_point used);
    void Discover(EntryId id, std::uint64_t bytes, Clock::time_point used);
    [[nodiscard]] Touched Touch(EntryId id, Clock::time_point since, Clock::time_point now);
    [[nodiscard]] std::vector<Victim> TakeOldest(std::uint64_t targetBytes);
    [[nodiscard]] std::uint64_t Bytes() const;
    [[nodiscard]] std::size_t Count() const;

private:
    struct Hash {
        std::size_t operator()(const EntryId& id) const noexcept { return static_cast<std::size_t>(id.high ^ (id.low * 0x9e3779b97f4a7c15ull)); }
    };
    struct Slot {
        std::uint64_t bytes = 0;
        Clock::time_point used;
    };

    mutable std::mutex mutex;
    std::unordered_map<EntryId, Slot, Hash> slots;
    std::uint64_t bytes = 0;
};

}

#endif
