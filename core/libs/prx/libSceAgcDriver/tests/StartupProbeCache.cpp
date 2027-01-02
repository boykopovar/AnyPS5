#include "prx/libSceAgcDriver/Execution/include/StartupProbeCache.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

AgcDriver::StartupProbeDeviceKey BaseDevice() {
    AgcDriver::StartupProbeDeviceKey device;
    device.vendorId = 0x10deu;
    device.deviceId = 0x25a0u;
    device.driverVersion = 596u;
    device.driverId = 4u;
    device.subgroupSize = 32u;
    device.subgroupControlBarriers = true;
    device.sourceVersion = 0x123456789abcdef0ull;
    device.probeSourceVersion = 0x0fedcba987654321ull;
    device.pipelineCacheUuid = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    device.deviceName = "Test GPU";
    device.driverInfo = "1.0";
    return device;
}

struct TempDir {
    std::filesystem::path path;
    TempDir() : path(std::filesystem::temp_directory_path() / ("anyps5-startup-probe-cache-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

}

int main() {
    try {
        TempDir dir;
        const auto device = BaseDevice();
        const auto keyA = AgcDriver::HashStartupProbeKey(device, "f32-flush");
        auto otherDriver = device;
        otherDriver.driverVersion = 597u;
        const auto keyB = AgcDriver::HashStartupProbeKey(otherDriver, "f32-flush");
        const auto keyC = AgcDriver::HashStartupProbeKey(device, "f16-nan");
        auto otherProbeSource = device;
        otherProbeSource.probeSourceVersion ^= 1ull;
        const auto keyD = AgcDriver::HashStartupProbeKey(otherProbeSource, "f32-flush");
        Require(keyA != keyB, "driver version must change the probe cache key");
        Require(keyA != keyC, "probe name must change the probe cache key");
        Require(keyA != keyD, "probe source version must change the probe cache key");

        const std::array<std::uint64_t, 1> extra1{1u};
        const std::array<std::uint64_t, 1> extra2{2u};
        Require(AgcDriver::HashStartupProbeKey(device, "f32-flush", extra1) != AgcDriver::HashStartupProbeKey(device, "f32-flush", extra2), "extra words must change the probe cache key");

        int runs = 0;
        bool hit = true;
        const auto run = [&] {
            ++runs;
            return std::string("0 288");
        };
        const auto serialize = [](const std::string& value) -> std::optional<std::string> { return value; };
        const auto deserialize = [](const std::string& value) -> std::optional<std::string> { return value.empty() ? std::nullopt : std::optional<std::string>(value); };

        const auto disabled = AgcDriver::CachedStartupProbe({}, "f32-flush", keyA, hit, run, serialize, deserialize);
        Require(!hit && runs == 1 && disabled == "0 288", "empty cache directory must bypass caching");

        const auto first = AgcDriver::CachedStartupProbe(dir.path, "f32-flush", keyA, hit, run, serialize, deserialize);
        Require(!hit && runs == 2 && first == "0 288", "first lookup must miss and populate the cache");

        const auto second = AgcDriver::CachedStartupProbe(dir.path, "f32-flush", keyA, hit, run, serialize, deserialize);
        Require(hit && runs == 2 && second == "0 288", "second lookup must hit the cache");

        const auto uncached = AgcDriver::CachedStartupProbe(
            dir.path, "skip-store", keyA, hit,
            [&] {
                ++runs;
                return std::string("bad");
            },
            [](const std::string&) -> std::optional<std::string> { return std::nullopt; },
            deserialize);
        Require(!hit && runs == 3 && uncached == "bad", "nullopt serializer must not store");
        Require(!AgcDriver::LoadStartupProbeEntry(dir.path, "skip-store", keyA).has_value(), "nullopt serializer must leave no file");

        const auto entryPath = AgcDriver::StartupProbeEntryPath(dir.path, "f32-flush", keyA);
        {
            std::ofstream corrupt(entryPath, std::ios::binary | std::ios::trunc);
            corrupt << "APS5PROBE1\n0000000000000000\n0000000000000000\nbad";
        }
        const auto repaired = AgcDriver::CachedStartupProbe(dir.path, "f32-flush", keyA, hit, run, serialize, deserialize);
        Require(!hit && runs == 4 && repaired == "0 288", "corrupt entry must miss and be replaced");

        const auto repairedHit = AgcDriver::CachedStartupProbe(dir.path, "f32-flush", keyA, hit, run, serialize, deserialize);
        Require(hit && runs == 4 && repairedHit == "0 288", "repaired entry must hit");

        std::atomic<int> concurrentRuns{0};
        std::atomic<int> concurrentHits{0};
        const auto raceKey = AgcDriver::HashStartupProbeKey(device, "race-probe");
        std::vector<std::thread> threads;
        for (int i = 0; i < 6; ++i) {
            threads.emplace_back([&] {
                bool localHit = false;
                const auto value = AgcDriver::CachedStartupProbe(
                    dir.path, "race-probe", raceKey, localHit,
                    [&] {
                        concurrentRuns.fetch_add(1);
                        std::this_thread::sleep_for(std::chrono::milliseconds(20));
                        return std::string("ok");
                    },
                    serialize, deserialize);
                Require(value == "ok", "concurrent lookup returned wrong value");
                if (localHit) concurrentHits.fetch_add(1);
            });
        }
        for (auto& thread : threads) thread.join();
        Require(concurrentRuns.load() == 1 && concurrentHits.load() == 5, "file lock must serialize cold startup probe runs");

        std::puts("startup probe cache tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
