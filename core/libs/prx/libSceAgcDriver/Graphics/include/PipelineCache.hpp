#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINECACHE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINECACHE_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver::Graphics {

class PayloadHash {
public:
    explicit PayloadHash(std::uint64_t bytes) : hash(bytes * Multiplier) {}

    void Update(std::span<const std::byte> bytes) {
        while (!bytes.empty()) {
            const auto take = std::min(bytes.size(), carry.size() - carryBytes);
            std::memcpy(carry.data() + carryBytes, bytes.data(), take);
            carryBytes += take;
            bytes = bytes.subspan(take);
            if (carryBytes == carry.size()) {
                std::uint64_t chunk = 0;
                std::memcpy(&chunk, carry.data(), sizeof(chunk));
                Mix(chunk);
                carryBytes = 0;
            }
        }
    }

    [[nodiscard]] std::uint64_t Finish() {
        if (carryBytes != 0) {
            std::uint64_t chunk = 0;
            std::memcpy(&chunk, carry.data(), carryBytes);
            Mix(chunk ^ 0x8000000000000000ull);
            carryBytes = 0;
        }
        hash ^= hash >> 33u;
        hash *= 0xff51afd7ed558ccdull;
        hash ^= hash >> 33u;
        hash *= 0xc4ceb9fe1a85ec53ull;
        hash ^= hash >> 33u;
        return hash;
    }

private:
    static constexpr std::uint64_t Multiplier = 0x9e3779b97f4a7c15ull;

    void Mix(std::uint64_t chunk) {
        chunk *= 0xff51afd7ed558ccdull;
        chunk ^= chunk >> 32u;
        hash = (hash ^ chunk) * Multiplier;
        hash = (hash << 27u) | (hash >> 37u);
    }

    std::uint64_t hash;
    std::array<std::byte, 8> carry{};
    std::size_t carryBytes = 0;
};

enum class PipelineCacheSaveOutcome { Saved, Unchanged, Failed, Busy };

class PipelineCache {
public:
    static constexpr int SaveIntervalSeconds = 10;
    static constexpr int LongestSaveIntervalSeconds = 300;
    static constexpr std::uint64_t PeriodicSaveBytesPerSecond = std::uint64_t{16} << 20u;
    static constexpr int SkippedSaveRetryMilliseconds = 100;
    static constexpr std::uint64_t PutOffsBeforeForcedSave = 6;

    PipelineCache(const Context& context, const VkPhysicalDeviceProperties& properties, bool loadFromFile = true, bool readOnly = false, bool synchronizedMerge = false);
    ~PipelineCache();

    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;
    VkPipelineCache Handle() const { return cache; }
    PipelineCacheSynchronization& Synchronization() { return synchronization; }
    void SaveNow();
    [[nodiscard]] PipelineCacheSaveOutcome Publish();
    void Seal();
    void SaveUnlessBusy();
    static std::uint64_t MappedSaves();
    static std::uint64_t MappedSaveWindows();
    static std::uint64_t PostponedSaves();
    static std::uint64_t LoadedBytes();
    static bool AffordsSave(std::uint64_t available, std::uint64_t held, std::uint64_t reserve, std::uint64_t putOffInARow);
    static bool StopsGrowing(std::uint32_t vendorID, std::uint64_t dataBytes);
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
    enum class FileState { Missing, Unreadable, Invalid, MemoryLimited, Valid };
    struct File {
        FileState state = FileState::Missing;
        const char* invalidReason = nullptr;
        FileHeader header{};
        std::vector<std::byte> contents;
        std::span<const std::byte> Payload() const;
    };

    File readFile(bool verifyUnchanged = false) const;
    File readSibling(const std::filesystem::path& folder) const;
    void check(File& file) const;
    bool seedLost(const std::filesystem::path& marker) const;
    void seedFromSibling();
    bool markSeeded(std::string_view note) const;
    std::optional<FileHeader> readHeader() const;
    void load(std::vector<std::byte>& initialData);
    PipelineCacheSaveOutcome save(bool final, bool waitForPipelines, bool verifyUnchanged = false);
    static std::chrono::seconds SaveInterval(std::uint64_t lastSaveBytes);
    void run();

    Context context;
    VkPhysicalDeviceProperties properties{};
    VkPipelineCache cache = VK_NULL_HANDLE;
    PipelineCacheSynchronization synchronization;
    std::filesystem::path path;
    std::string pendingSeed;
    bool holdsFile = false;
    bool readOnly = false;
    bool synchronizedMerge = false;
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
    std::atomic<bool> sealed{false};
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
};

}

#endif
