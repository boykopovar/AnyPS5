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
    static constexpr int SkippedSaveRetryMilliseconds = 500;
    static constexpr int MaxSkippedSaveRetryMilliseconds = 10000;
    static constexpr std::uint64_t PutOffsBeforeForcedSave = 6;

    PipelineCache(const Context& context, const VkPhysicalDeviceProperties& properties, bool loadFromFile = true);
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
    void save(bool final, bool waitForPipelines, bool periodic = false);
    static std::chrono::seconds SaveInterval(std::uint64_t lastSaveBytes);
    static constexpr int QuietSaveSeconds = 10;
    static constexpr std::uint64_t GrowthSaveBytes = std::uint64_t{32} << 20u;
    static constexpr int MinimumPeriodicSeconds = 120;
    static bool PeriodicSaveDue(std::size_t liveBytes, std::size_t settledBytes, std::size_t observedBytes,
        std::chrono::steady_clock::duration sinceGrowth, std::chrono::steady_clock::duration sinceSave);
    void run();

    Context context;
    VkPhysicalDeviceProperties properties{};
    VkPipelineCache cache = VK_NULL_HANDLE;
    PipelineCacheSynchronization synchronization;
    std::filesystem::path path;
    std::string pendingSeed;
    bool holdsFile = false;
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
    std::atomic<bool> pendingExplicitSave{false};
    std::size_t observedBytes = 0;
    std::chrono::steady_clock::time_point growthSince{};
    std::chrono::steady_clock::time_point lastSavedAt{};
    std::thread saver;
};

struct PipelineCacheTestAccess {
    static std::chrono::seconds SaveInterval(std::uint64_t lastSaveBytes) {
        return PipelineCache::SaveInterval(lastSaveBytes);
    }
    static std::uint64_t LastSaveBytes(const PipelineCache& cache) {
        return cache.copiedBytes.load(std::memory_order_relaxed);
    }
    static bool HasHeader(const PipelineCache& cache) {
        return cache.readHeader().has_value();
    }
    static bool PeriodicSaveDue(std::size_t liveBytes, std::size_t settledBytes, std::size_t observedBytes,
        std::chrono::steady_clock::duration sinceGrowth, std::chrono::steady_clock::duration sinceSave) {
        return PipelineCache::PeriodicSaveDue(liveBytes, settledBytes, observedBytes, sinceGrowth, sinceSave);
    }
};

}

#endif
