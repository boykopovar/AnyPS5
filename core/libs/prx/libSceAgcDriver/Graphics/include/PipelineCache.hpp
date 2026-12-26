#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINECACHE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINECACHE_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver::Graphics {

class PipelineCache {
public:
    static constexpr int SaveIntervalSeconds = 10;
    static constexpr int LongestSaveIntervalSeconds = 300;
    static constexpr std::uint64_t PeriodicSaveBytesPerSecond = std::uint64_t{16} << 20u;
    static constexpr int SkippedSaveRetryMilliseconds = 100;
    static constexpr std::uint64_t PutOffsBeforeForcedSave = 6;
    static constexpr std::uint64_t MinimumPeriodicSaveGrowthBytes = std::uint64_t{32} << 20u;
    static constexpr int SaveDebounceSeconds = 30;
    static constexpr int PeriodicSaveCapSeconds = 300;
    static constexpr int SkippedSaveBackoffMilliseconds = 15000;

    PipelineCache(const Context& context, const VkPhysicalDeviceProperties& properties, bool loadFromFile = true, bool readOnly = false);
    ~PipelineCache();

    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;
    VkPipelineCache Handle() const { return cache; }
    PipelineCacheSynchronization& Synchronization() { return synchronization; }
    void SaveNow();
    void SaveUnlessBusy();
    static std::uint64_t MappedSaves();
    static std::uint64_t MappedSaveWindows();
    static std::uint64_t PostponedSaves();
    static std::uint64_t LoadedBytes();
    static bool AffordsSave(std::uint64_t available, std::uint64_t held, std::uint64_t reserve, std::uint64_t putOffInARow);
    static std::optional<std::uint64_t> ParseSetting(std::string_view text, unsigned shift);

    friend struct PipelineCacheTestAccess;

private:
    struct FileHeader {
        std::uint32_t magic;
        std::uint32_t format;
        std::uint64_t dataBytes;
        std::uint64_t dataHash;
        bool operator==(const FileHeader&) const = default;
    };
    enum class FileState { Missing, Unreadable, Invalid, Valid };
    struct File {
        FileState state = FileState::Missing;
        const char* invalidReason = nullptr;
        FileHeader header{};
        std::vector<std::byte> contents;
        std::span<const std::byte> Payload() const;
    };

    File readFile() const;
    File readFile(const std::filesystem::path& from) const;
    File readSibling(const std::filesystem::path& folder) const;
    void check(File& file) const;
    bool seedLost(const std::filesystem::path& marker) const;
    void seedFromSibling();
    bool markSeeded(std::string_view note) const;
    std::optional<FileHeader> readHeader() const;
    void load(std::vector<std::byte>& initialData);
    void save(bool final, bool waitForPipelines, bool periodic);
    static std::chrono::seconds SaveInterval(std::uint64_t lastSaveBytes);
    static bool PeriodicSaveWarranted(std::uint64_t liveBytes, std::uint64_t settledBytes, bool quiescent, bool capped);
    static std::chrono::milliseconds SkippedSaveBackoff();
    void run();

    Context context;
    VkPhysicalDeviceProperties properties{};
    VkPipelineCache cache = VK_NULL_HANDLE;
    PipelineCacheSynchronization synchronization;
    std::filesystem::path path;
    std::string pendingSeed;
    bool holdsFile = false;
    bool readOnly = false;
    bool saving = true;
    std::size_t loadedBytes = 0;
    std::size_t settledBytes = 0;
    std::optional<FileHeader> settledFile;
    std::uint64_t putOffInARow = 0;
    std::atomic<std::uint64_t> copiedBytes{0};
    std::mutex mutex;
    std::condition_variable wake;
    bool stopping = false;
    std::atomic<bool> skippedSave{false};
    std::uint64_t sampledBytes = 0;
    std::chrono::steady_clock::time_point sampledAt{};
    std::optional<std::chrono::steady_clock::time_point> unsavedSince{};
    bool skippedExplicitSave = false;
    std::thread saver;
};

struct PipelineCacheTestAccess {
    static std::chrono::seconds SaveInterval(std::uint64_t lastSaveBytes) {
        return PipelineCache::SaveInterval(lastSaveBytes);
    }
    static bool PeriodicSaveWarranted(std::uint64_t liveBytes, std::uint64_t settledBytes, bool quiescent, bool capped) {
        return PipelineCache::PeriodicSaveWarranted(liveBytes, settledBytes, quiescent, capped);
    }
    static std::uint64_t LastSaveBytes(const PipelineCache& cache) {
        return cache.copiedBytes.load(std::memory_order_relaxed);
    }
    static bool HasHeader(const PipelineCache& cache) {
        return cache.readHeader().has_value();
    }
};

}

#endif
