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
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver::Graphics {

class PipelineCache {
public:
    static constexpr int SaveIntervalSeconds = 10;
    static constexpr int SkippedSaveRetryMilliseconds = 100;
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
    static std::uint64_t BusySkippedSaves();
    static std::uint64_t AlongsideSaves();
    static bool AffordsSave(std::uint64_t available, std::uint64_t held, std::uint64_t reserve, std::uint64_t putOffInARow);
    static std::optional<std::uint64_t> ParseSetting(std::string_view text, unsigned shift);
    static std::uint64_t SaveBusySeconds(std::uint32_t vendorID, const char* text);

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
    using BusyClock = std::chrono::steady_clock::time_point (*)();
    struct File {
        FileState state = FileState::Missing;
        const char* invalidReason = nullptr;
        FileHeader header{};
        std::vector<std::byte> contents;
        std::span<const std::byte> Payload() const;
    };

    File readFile() const;
    std::optional<FileHeader> readHeader() const;
    void load(std::vector<std::byte>& initialData);
    void save(bool final, bool waitForPipelines);
    static std::chrono::seconds SaveInterval();
    void run();
    static std::chrono::steady_clock::time_point busyNow();

    static inline std::atomic<BusyClock> busyClock{nullptr};
    Context context;
    VkPhysicalDeviceProperties properties{};
    VkPipelineCache cache = VK_NULL_HANDLE;
    PipelineCacheSynchronization synchronization;
    std::filesystem::path path;
    bool holdsFile = false;
    std::size_t loadedBytes = 0;
    std::size_t settledBytes = 0;
    std::optional<FileHeader> settledFile;
    std::uint64_t putOffInARow = 0;
    std::optional<std::chrono::steady_clock::time_point> busySince;
    std::uint64_t busyPutOff = 0;
    std::mutex mutex;
    std::condition_variable wake;
    bool stopping = false;
    std::atomic<bool> skippedSave{false};
    std::thread saver;
};

struct PipelineCacheTestAccess {
    static std::chrono::seconds SaveInterval() {
        return PipelineCache::SaveInterval();
    }
    static bool HasHeader(const PipelineCache& cache) {
        return cache.readHeader().has_value();
    }
    static void SetBusyClock(PipelineCache::BusyClock clock) {
        PipelineCache::busyClock.store(clock, std::memory_order_release);
    }
};

}

#endif
