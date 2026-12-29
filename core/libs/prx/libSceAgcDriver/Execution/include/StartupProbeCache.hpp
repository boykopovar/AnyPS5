#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_STARTUPPROBECACHE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_STARTUPPROBECACHE_HPP

#include "prx/libSceAgcDriver/Graphics/src/CacheFileLock.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace AgcDriver {

struct StartupProbeDeviceKey {
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t driverVersion = 0;
    std::uint32_t driverId = 0;
    std::uint32_t subgroupSize = 0;
    bool subgroupControlBarriers = false;
    std::uint64_t sourceVersion = 0;
    std::uint64_t probeSourceVersion = 0;
    std::array<std::uint8_t, 16> pipelineCacheUuid{};
    std::string_view deviceName;
    std::string_view driverInfo;
    std::span<const std::byte> switchKey;
};

std::filesystem::path StartupProbeCacheDirectory();
std::uint64_t StartupProbeSourceVersion();
std::uint64_t HashStartupProbeKey(const StartupProbeDeviceKey& device, std::string_view probe, std::span<const std::uint64_t> extra = {});
std::filesystem::path StartupProbeEntryPath(const std::filesystem::path& directory, std::string_view probe, std::uint64_t key);
std::optional<std::string> LoadStartupProbeEntry(const std::filesystem::path& directory, std::string_view probe, std::uint64_t key);
bool StoreStartupProbeEntry(const std::filesystem::path& directory, std::string_view probe, std::uint64_t key, std::string_view payload);

template<typename TRun, typename TSerialize, typename TDeserialize>
auto CachedStartupProbe(const std::filesystem::path& directory, std::string_view probe, std::uint64_t key, bool& cacheHit, TRun&& run, TSerialize&& serialize, TDeserialize&& deserialize) {
    if (!directory.empty()) {
        if (const auto raw = LoadStartupProbeEntry(directory, probe, key)) {
            if (auto parsed = deserialize(*raw)) {
                cacheHit = true;
                return *parsed;
            }
        }
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (std::filesystem::is_directory(directory, error)) {
            auto lockPath = StartupProbeEntryPath(directory, probe, key);
            lockPath += ".lock";
            Graphics::CacheFileLock lock(lockPath, true);
            if (lock.Held()) {
                if (const auto raw = LoadStartupProbeEntry(directory, probe, key)) {
                    if (auto parsed = deserialize(*raw)) {
                        cacheHit = true;
                        return *parsed;
                    }
                }
                auto result = run();
                if (const auto payload = serialize(result)) {
                    (void)StoreStartupProbeEntry(directory, probe, key, *payload);
                }
                cacheHit = false;
                return result;
            }
        }
    }
    cacheHit = false;
    return run();
}

}

#endif
