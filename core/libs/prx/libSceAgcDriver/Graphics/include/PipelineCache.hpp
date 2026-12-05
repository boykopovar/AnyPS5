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
    static bool AffordsSave(std::uint64_t available, std::uint64_t held, std::uint64_t reserve, std::uint64_t putOffInARow);
    static std::optional<std::uint64_t> ParseSetting(std::string_view text, unsigned shift);
    void NoteComputeCreate(std::chrono::steady_clock::duration elapsed);
    bool BackgroundCheckpointActive();
    void WaitForBackgroundCheckpoint();
    void DisableBackgroundCheckpoints();
    void SetBackgroundCheckpointsSuspended(bool suspended);
    void SetForegroundPrebuildPending(bool pending);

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
    std::optional<FileHeader> readHeader() const;
    void load(std::vector<std::byte>& initialData);
    void save(bool final, bool waitForPipelines);
    void saveSnapshot(bool final, bool waitForPipelines, bool retried, bool& busy);
    void armCheckpointLocked();
    void run();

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
    std::mutex mutex;
    std::condition_variable wake;
    unsigned busyAttempts = 0;
    bool foregroundPrebuildPending = false;
    bool checkpointsDisabled = false;
    bool checkpointsSuspended = false;
    std::chrono::steady_clock::duration pendingComputeTime{};
    std::chrono::steady_clock::time_point checkpointUntil{};
    bool stopping = false;
    std::atomic<bool> skippedSave{false};
    std::thread saver;
};

struct PipelineCacheTestAccess {
    static bool HasHeader(const PipelineCache& cache) {
        return cache.readHeader().has_value();
    }
};

}

#endif
