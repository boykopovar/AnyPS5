#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include "prx/libSceAgcDriver/Graphics/src/MappedCacheFile.hpp"
#include "AllocationFailure.hpp"
#include "ShaderCacheDirectory.hpp"
#include "ShaderDiskCache.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iterator>
#include <latch>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <psapi.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace AgcDriver::Graphics;
using namespace std::chrono_literals;

namespace AgcDriver::Graphics {

std::uint64_t& DeviceProcLookups() {
    thread_local std::uint64_t count = 0;
    return count;
}

}

#ifndef _WIN32
namespace {
struct Flush {
    struct stat file;
    bool named;
};
int flushError = 0;
std::filesystem::path flushWatched;
std::vector<Flush> flushes;
}

extern "C" int fsync(int descriptor) {
    struct stat file {};
    struct stat named {};
    if (::fstat(descriptor, &file) == 0) flushes.push_back({file, ::stat(flushWatched.c_str(), &named) == 0 && named.st_ino == file.st_ino});
    if (flushError == 0) return 0;
    errno = flushError;
    return -1;
}
#endif

namespace {

void Check(bool value, const char* reason) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", reason);
    std::fflush(stderr);
    std::_Exit(1);
}

std::mutex mutex;
std::condition_variable changed;
std::map<VkPipelineCache, std::vector<std::byte>> caches;
std::uintptr_t next = 1;
std::atomic<bool> armed{false};
std::atomic<bool> failStartup{false};
std::atomic<bool> pauseSnapshot{false};
VkResult failSeedCreation = VK_SUCCESS;
std::atomic<unsigned> queries{0};
std::atomic<unsigned> faults{0};
std::atomic<unsigned> creations{0};
std::atomic<bool> failMerge{false};
std::function<void()> duringMerge;
std::atomic<unsigned> merges{0};
std::uint32_t payloadVendor = 13;
std::uint32_t payloadDevice = 42;
std::atomic<unsigned> fills{0};
std::atomic<bool> truncateData{false};
std::uint8_t payloadUuid = 0;
std::size_t initialBytes = 64;
constexpr std::size_t TruncatedHeaderBytes = 20;

std::vector<std::byte> Payload() {
    std::vector<std::byte> bytes(initialBytes);
    const std::array<std::uint32_t, 4> header{32, VK_PIPELINE_CACHE_HEADER_VERSION_ONE, payloadVendor, payloadDevice};
    std::memcpy(bytes.data(), header.data(), sizeof(header));
    bytes[sizeof(header)] = static_cast<std::byte>(payloadUuid);
    return bytes;
}

VKAPI_ATTR VkResult VKAPI_CALL Create(VkDevice, const VkPipelineCacheCreateInfo* info, const VkAllocationCallbacks*, VkPipelineCache* output) {
    std::lock_guard lock(mutex);
    if (info->initialDataSize > initialBytes && failSeedCreation != VK_SUCCESS) {
        const auto failure = failSeedCreation;
        failSeedCreation = VK_SUCCESS;
        return failure;
    }
    *output = reinterpret_cast<VkPipelineCache>(next++);
    ++creations;
    if (info->initialDataSize != 0) {
        const auto* bytes = static_cast<const std::byte*>(info->pInitialData);
        caches[*output] = std::vector<std::byte>(bytes, bytes + info->initialDataSize);
    } else caches[*output] = Payload();
    if (failStartup.exchange(false)) {
        ++faults;
        AgcDriver::Tests::SetAllocationFailureCountdown(0);
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL Destroy(VkDevice, VkPipelineCache cache, const VkAllocationCallbacks*) {
    std::lock_guard lock(mutex);
    Check(caches.erase(cache) == 1, "destroyed an unknown cache");
    changed.notify_all();
}

VKAPI_ATTR VkResult VKAPI_CALL Merge(VkDevice, VkPipelineCache destination, std::uint32_t count, const VkPipelineCache* sources) {
    std::lock_guard lock(mutex);
    Check(count == 1, "expected one merge source");
    auto& merged = caches.at(destination);
    const auto& source = caches.at(sources[0]);
    if (merged.size() < source.size()) merged.resize(source.size());
    for (std::size_t index = 32; index < source.size(); ++index) {
        if (source[index] != std::byte{0}) merged[index] = source[index];
    }
    ++merges;
    if (failMerge.exchange(false)) {
        ++faults;
        AgcDriver::Tests::SetAllocationFailureCountdown(0);
    }
    if (duringMerge) std::exchange(duringMerge, nullptr)();
    return VK_SUCCESS;
}

void SignalWriter(const char* marker) {
    std::ofstream file(marker);
    Check(static_cast<bool>(file), "could not signal the other pipeline cache writer");
}

void WaitForWriter(const char* marker) {
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (!std::filesystem::exists(marker)) {
        Check(std::chrono::steady_clock::now() < deadline, "timed out waiting for the other pipeline cache writer");
        std::this_thread::sleep_for(5ms);
    }
}

VKAPI_ATTR VkResult VKAPI_CALL Data(VkDevice, VkPipelineCache cache, std::size_t* size, void* output) {
    std::lock_guard lock(mutex);
    const auto& bytes = caches.at(cache);
    const auto returned = output != nullptr && truncateData ? std::min(bytes.size(), TruncatedHeaderBytes) : bytes.size();
    if (output != nullptr) {
        Check(*size >= bytes.size(), "cache snapshot buffer is too small");
        std::memcpy(output, bytes.data(), returned);
        ++fills;
    }
    *size = returned;
    if (output == nullptr && armed && ++queries == 2) {
        armed = false;
        ++faults;
        changed.notify_all();
        AgcDriver::Tests::SetAllocationFailureCountdown(0);
    }
    return VK_SUCCESS;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Resolve(VkDevice, const char* name) {
    if (std::strcmp(name, "vkCreatePipelineCache") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Create);
    if (std::strcmp(name, "vkDestroyPipelineCache") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Destroy);
    if (std::strcmp(name, "vkGetPipelineCacheData") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Data);
    if (std::strcmp(name, "vkMergePipelineCaches") == 0) return reinterpret_cast<PFN_vkVoidFunction>(Merge);
    return nullptr;
}

std::vector<char> Read(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    Check(static_cast<bool>(file), "saved cache file is missing");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void Grow(VkPipelineCache cache, std::size_t bytes = 128, std::byte fill = std::byte{9}) {
    std::lock_guard lock(mutex);
    caches.at(cache).resize(bytes, fill);
}

void Mark(VkPipelineCache cache, std::size_t index, std::byte value) {
    std::lock_guard lock(mutex);
    caches.at(cache).at(index) = value;
}

std::filesystem::path SavedCacheFile(const std::filesystem::path& root) {
    if (!std::filesystem::is_directory(root)) return {};
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
        if (entry.path().extension() == ".bin") return entry.path();
    }
    return {};
}

VKAPI_ATTR VkResult VKAPI_CALL ConcurrentData(VkDevice device, VkPipelineCache cache, std::size_t* size, void* output) {
    if (output != nullptr && pauseSnapshot.exchange(false)) {
        SignalWriter("first-snapshot");
        WaitForWriter("second-attempted");
    }
    return Data(device, cache, size, output);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL ResolveConcurrent(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkGetPipelineCacheData") == 0) return reinterpret_cast<PFN_vkVoidFunction>(ConcurrentData);
    return Resolve(device, name);
}

int RunConcurrentSave(bool first, const std::filesystem::path& root, Context context, const VkPhysicalDeviceProperties& properties) {
    constexpr std::size_t fileHeader = 24, firstEntry = 64, secondEntry = 80;
    constexpr auto firstValue = std::byte{0xa1};
    constexpr auto secondValue = std::byte{0xb1};
    context.deviceProc = ResolveConcurrent;
    PipelineCache cache(context, properties, false);
    Grow(cache.Handle(), first ? 96 : 128, std::byte{0});
    Mark(cache.Handle(), first ? firstEntry : secondEntry, first ? firstValue : secondValue);
    if (first) {
        pauseSnapshot = true;
        cache.SaveNow();
        SignalWriter("first-saved");
        return 0;
    }

    WaitForWriter("first-snapshot");
    cache.SaveUnlessBusy();
    const auto concurrentFile = SavedCacheFile(root);
    if (!concurrentFile.empty()) {
        const auto written = Read(concurrentFile);
        Check(written.size() == fileHeader + 128 && static_cast<std::byte>(written[fileHeader + secondEntry]) == secondValue,
            "the concurrent writer did not save its own entry");
    }
    if (concurrentFile.empty()) {
        cache.SaveNow();
        Check(SavedCacheFile(root).empty(), "an explicit save waited past the busy cache lock deadline");
    }
    SignalWriter("second-attempted");
    WaitForWriter("first-saved");
    if (concurrentFile.empty()) cache.SaveNow();
    const auto saved = Read(SavedCacheFile(root));
    Check(saved.size() == fileHeader + 128 && static_cast<std::byte>(saved[fileHeader + firstEntry]) == firstValue &&
        static_cast<std::byte>(saved[fileHeader + secondEntry]) == secondValue,
        "an overlapping pipeline cache save lost the other process's entry");
    std::puts("concurrent saves: the shared cache kept both pipeline entries");
    return 0;
}

#ifdef _WIN32
std::byte Filler(std::size_t index) {
    return static_cast<std::byte>((index * 7u + (index >> 12u)) & 0xffu);
}

bool HasTemporary(const std::filesystem::path& directory) {
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().filename().string().find(".tmp") != std::string::npos) return true;
    }
    return false;
}

void FillLarge(VkPipelineCache cache, std::size_t large) {
    std::lock_guard lock(mutex);
    auto& bytes = caches.at(cache);
    bytes.resize(large);
    for (std::size_t index = initialBytes; index < large; ++index) bytes[index] = Filler(index);
}

constexpr std::size_t PageBytes = 4096;

std::size_t ResidentPages(std::byte* start, std::size_t bytes) {
    std::vector<PSAPI_WORKING_SET_EX_INFORMATION> pages(bytes / PageBytes);
    for (std::size_t index = 0; index < pages.size(); ++index) pages[index].VirtualAddress = start + index * PageBytes;
    Check(K32QueryWorkingSetEx(GetCurrentProcess(), pages.data(), static_cast<DWORD>(pages.size() * sizeof(pages[0]))) != 0, "could not query the working set");
    std::size_t resident = 0;
    for (const auto& page : pages) resident += page.VirtualAttributes.Valid;
    return resident;
}

bool DropsBelowTenth(std::byte* start, std::size_t bytes) {
    for (int attempt = 0; attempt < 250; ++attempt) {
        if (ResidentPages(start, bytes) * 10 <= bytes / PageBytes) return true;
        Sleep(20);
    }
    return false;
}

int RunWorkingSet(const std::filesystem::path& root) {
    const std::size_t window = std::size_t{1} << 20u;
    const std::size_t bytes = 16 * window;
    auto windowed = MappedCacheFile::Create(root / "windowed", bytes, window, {});
    Check(windowed != nullptr, "a windowed mapped file could not be created");
    for (std::size_t at = 0; at < bytes; at += PageBytes) std::memset(windowed->Data() + at, 0x5a, PageBytes);
    const auto behind = ResidentPages(windowed->Data(), bytes - window);
    const auto last = ResidentPages(windowed->Data() + bytes - window, window);
    Check(windowed->WindowsOpened() == 15, "a sequential writer did not open one window after another");
    Check(windowed->ReleaseFailures() == 0, "a window could not be written out or dropped from the working set");
    Check(last * 2 >= window / PageBytes, "the window being written is not in the working set, so the measurement shows nothing");
    Check(behind * 10 <= (bytes - window) / PageBytes, "the windows behind the writer stayed in the working set");
    Check(windowed->Commit(bytes) && std::filesystem::file_size(root / "windowed") == bytes, "the windowed file was not committed");
    auto whole = MappedCacheFile::Create(root / "whole", MappedCacheFile::TrimmedFromBytes, 0, [](std::function<void()> body) { return std::thread(std::move(body)); });
    Check(whole != nullptr, "a mapped file with a helper thread could not be created");
    std::memset(whole->Data(), 0x3c, MappedCacheFile::TrimmedFromBytes);
    Check(DropsBelowTenth(whole->Data(), MappedCacheFile::TrimmedFromBytes), "the helper thread did not drop the written pages from the working set");
    unsigned sum = 0;
    for (std::size_t at = 0; at < MappedCacheFile::TrimmedFromBytes; at += PageBytes) sum += static_cast<unsigned>(whole->Data()[at]);
    Check(sum == 0x3cu * (MappedCacheFile::TrimmedFromBytes / PageBytes), "the pages read back hold other bytes than were written");
    Check(DropsBelowTenth(whole->Data(), MappedCacheFile::TrimmedFromBytes), "the helper thread did not drop the pages read back from the working set");
    const auto failures = whole->ReleaseFailures();
    Check(whole->Commit(MappedCacheFile::TrimmedFromBytes), "the file with a helper thread was not committed");
    std::printf("mapped-working-set: %zu of %zu pages behind the writer and %zu of %zu in its window were resident; the helper thread dropped written and re-read pages (%llu failed calls)\n", behind, (bytes - window) / PageBytes, last, window / PageBytes, static_cast<unsigned long long>(failures));
    return 0;
}

int RunStress(const std::filesystem::path& root) {
    const std::size_t bytes = std::size_t{8} << 20u;
    const std::size_t pages = bytes / PageBytes;
    const std::size_t window = std::size_t{512} << 10u;
    std::uint64_t opened = 0;
    std::uint64_t churned = 0;
    std::uint64_t committed = 0;
    for (int round = 0; round < 4; ++round) {
        auto shared = MappedCacheFile::Create(root / "shared", bytes, window, {});
        Check(shared != nullptr, "the shared mapped file could not be created");
        std::atomic<bool> done{false};
        std::thread churn([&] {
            bool roundCommitted = false;
            while (!done.load() || !roundCommitted) {
                auto small = MappedCacheFile::Create(root / "churn", 2 * PageBytes, PageBytes, {});
                Check(small != nullptr, "a mapped file could not be created while others were being written");
                ++churned;
                if (roundCommitted || shared->WindowsOpened() == 0) {
                    std::memset(small->Data(), 0x11, PageBytes);
                    Check(small->WindowsOpened() == 0, "a write inside a mapped file's first window opened another window");
                    continue;
                }
                std::memset(small->Data(), 0x11, 2 * PageBytes);
                Check(small->WindowsOpened() == 1 && small->Commit(2 * PageBytes), "a mapped file could not be committed while others were being written");
                roundCommitted = true;
                ++committed;
            }
        });
        std::vector<std::thread> writers;
        for (std::size_t writer = 0; writer < 4; ++writer) {
            writers.emplace_back([&, writer] {
                for (std::size_t page = writer; page < pages; page += 4) std::memset(shared->Data() + page * PageBytes, static_cast<int>((page * 7u + 1u) & 0xffu), PageBytes);
            });
        }
        for (auto& writer : writers) writer.join();
        done = true;
        churn.join();
        Check(shared->WindowsOpened() >= 1 && shared->WindowsOpened() <= bytes / window - 1, "the shared file was not opened a window at a time");
        opened += shared->WindowsOpened();
        Check(shared->Commit(bytes), "the shared file was not committed");
        std::vector<std::byte> saved;
        Check(ShaderRecompiler::ReadWholeFile(root / "shared", saved) && saved.size() == bytes, "the shared file has another size than was written");
        bool same = true;
        for (std::size_t page = 0; same && page < pages; ++page) same = saved[page * PageBytes] == static_cast<std::byte>((page * 7u + 1u) & 0xffu) && saved[page * PageBytes + PageBytes - 1] == saved[page * PageBytes];
        Check(same, "the shared file does not hold what its four writers wrote");
    }
    std::printf("mapped-stress: four writers opened %llu windows of one file while %llu other mapped files were created, %llu of them committed\n", static_cast<unsigned long long>(opened), static_cast<unsigned long long>(churned), static_cast<unsigned long long>(committed));
    return 0;
}

bool HoldsLarge(const std::filesystem::path& file, std::size_t large) {
    std::vector<std::byte> saved;
    if (!ShaderRecompiler::ReadWholeFile(file, saved) || saved.size() != 24 + large) return false;
    const auto start = Payload();
    bool same = std::memcmp(saved.data() + 24, start.data(), start.size()) == 0;
    for (std::size_t index = initialBytes; same && index < large; ++index) same = saved[24 + index] == Filler(index);
    return same;
}

std::uint64_t FreeMebibytes() {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    Check(GlobalMemoryStatusEx(&status) != 0, "could not read the host's free memory");
    return status.ullAvailPhys >> 20u;
}

int RunUnthrottled(bool enrollment, std::unique_ptr<PipelineCache> cache, const std::filesystem::path& file, const std::filesystem::path& root, const Context& context, const VkPhysicalDeviceProperties& properties) {
    std::size_t large = (std::size_t{70} << 20u) + 12345u;
    FillLarge(cache->Handle(), large);
    _putenv_s("APS5_NO_FORCED_CACHE_SAVE", "");
    _putenv_s("APS5_PIPELINE_CACHE_MAPPED_SAVE_MB", "1");
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_WINDOW_KIB", "1024");
    std::vector<std::unique_ptr<MappedCacheFile>> blockers;
    if (enrollment) {
        for (int index = 0; index < 4; ++index) {
            blockers.push_back(MappedCacheFile::Create(root / ("blocker-" + std::to_string(index)), 8192, 4096, {}));
            Check(blockers.back() != nullptr, "a mapped file that takes a window slot could not be created");
        }
    } else MappedCacheFileTestAccess::RefuseWindowProtection(true);
    const auto mappedBefore = PipelineCache::MappedSaves();
    bool putOff = false;
    for (int attempt = 0; attempt < 5 && !putOff; ++attempt) {
        const auto free = FreeMebibytes();
        Check(free > 64, "the host has too little free memory for this test");
        _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", std::to_string(free - 8).c_str());
        const auto before = Read(file);
        const auto postponedBefore = PipelineCache::PostponedSaves();
        cache->SaveNow();
        Check(PipelineCache::MappedSaves() == mappedBefore, "a save whose view could not be opened a window at a time was written through the mapping");
        Check(!HasTemporary(file.parent_path()), "a rejected mapping left a temporary file");
        putOff = PipelineCache::PostponedSaves() == postponedBefore + 1 && Read(file) == before;
        if (!putOff) {
            Check(HoldsLarge(file, large), "a save that fell back to a buffer wrote another file than the cache");
            large += 4096;
            FillLarge(cache->Handle(), large);
        }
    }
    Check(putOff, "a save that fell back to a buffer was not checked against the reserve for the whole cache");
    for (std::uint64_t attempt = 0; attempt < PipelineCache::PutOffsBeforeForcedSave && !HoldsLarge(file, large); ++attempt) {
        const auto free = FreeMebibytes();
        Check(free > 64, "the host has too little free memory for this test");
        _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", std::to_string(free - 8).c_str());
        cache->SaveNow();
        Check(PipelineCache::MappedSaves() == mappedBefore, "a save whose view could not be opened a window at a time was written through the mapping");
    }
    Check(HoldsLarge(file, large), "a save that fell back to a buffer was still put off after enough saves in a row were put off");
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "0");
    cache->SaveNow();
    Check(PipelineCache::MappedSaves() == mappedBefore, "a save whose view could not be opened a window at a time was written through the mapping");
    Check(HoldsLarge(file, large), "the save that fell back to a buffer does not hold the cache's bytes");
    Check(!HasTemporary(file.parent_path()), "the save that fell back to a buffer left a temporary file");
    blockers.clear();
    MappedCacheFileTestAccess::RefuseWindowProtection(false);
    large += 4096;
    FillLarge(cache->Handle(), large);
    cache->SaveNow();
    Check(PipelineCache::MappedSaves() == mappedBefore + 1, "a save was not mapped again once its view could be opened a window at a time");
    Check(HoldsLarge(file, large), "the mapped save after the fallback does not hold the cache's bytes");
    cache.reset();
    {
        PipelineCache reader(context, properties);
        std::lock_guard lock(mutex);
        Check(caches.at(reader.Handle()).size() == large, "a second cache did not load the save");
    }
    Check(caches.empty(), "the unthrottled mapping test leaked Vulkan objects");
    std::printf("%s: the save was put off for the whole cache's size, then written from a buffer, and mapped again afterwards\n", enrollment ? "mapped-no-slot" : "mapped-no-protection");
    return 0;
}

int RunStarved(std::unique_ptr<PipelineCache> cache, const std::filesystem::path& file, const Context& context, const VkPhysicalDeviceProperties& properties) {
    std::size_t large = (std::size_t{70} << 20u) + 12345u;
    const auto small = Read(file);
    FillLarge(cache->Handle(), large);
    Check(FreeMebibytes() > 256, "the host has too little free memory for this test");
    _putenv_s("APS5_NO_FORCED_CACHE_SAVE", "");
    _putenv_s("APS5_PIPELINE_CACHE_MAPPED_SAVE_MB", "off");
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "100000000");
    const auto postponedBefore = PipelineCache::PostponedSaves();
    for (std::uint64_t attempt = 0; attempt < PipelineCache::PutOffsBeforeForcedSave; ++attempt) {
        cache->SaveNow();
        Check(Read(file) == small, "a save under the reserve replaced the file before enough saves in a row were put off");
    }
    Check(PipelineCache::PostponedSaves() == postponedBefore + PipelineCache::PutOffsBeforeForcedSave, "the saves under the reserve were not counted as put off");
    cache->SaveNow();
    Check(HoldsLarge(file, large), "the save after enough put off in a row does not hold the cache's bytes");
    Check(PipelineCache::PostponedSaves() == postponedBefore + PipelineCache::PutOffsBeforeForcedSave, "the save after enough put off in a row was counted as put off");
    Check(!HasTemporary(file.parent_path()), "the save after enough put off in a row left a temporary file");
    const auto saved = Read(file);
    large += 4096;
    FillLarge(cache->Handle(), large);
    cache->SaveNow();
    Check(Read(file) == saved && PipelineCache::PostponedSaves() == postponedBefore + PipelineCache::PutOffsBeforeForcedSave + 1, "the save after a written one was not put off again under the reserve");
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "0");
    {
        PipelineCache other(context, properties);
        large += 4096;
        FillLarge(other.Handle(), large);
    }
    Check(HoldsLarge(file, large), "the other writer's save does not hold its cache's bytes");
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "100000000");
    const auto otherSave = Read(file);
    const unsigned created = creations;
    cache->SaveNow();
    Check(Read(file) == otherSave && PipelineCache::PostponedSaves() == postponedBefore + PipelineCache::PutOffsBeforeForcedSave + 2, "a save over another writer's file was not put off under the reserve");
    Check(creations == created, "a save that was put off read and merged the other writer's file first");
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "0");
    cache.reset();
    Check(HoldsLarge(file, large), "the teardown save does not hold the cache's bytes");
    std::puts("mapped-starved: saves under the reserve were put off, the next one was written, and the count started again");
    return 0;
}

int RunNoForced(std::unique_ptr<PipelineCache> cache, const std::filesystem::path& file) {
    const std::size_t large = (std::size_t{70} << 20u) + 12345u;
    const auto small = Read(file);
    FillLarge(cache->Handle(), large);
    Check(FreeMebibytes() > 256, "the host has too little free memory for this test");
    _putenv_s("APS5_NO_FORCED_CACHE_SAVE", "1");
    _putenv_s("APS5_PIPELINE_CACHE_MAPPED_SAVE_MB", "off");
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "100000000");
    const auto postponedBefore = PipelineCache::PostponedSaves();
    const auto attempts = PipelineCache::PutOffsBeforeForcedSave + 2;
    for (std::uint64_t attempt = 0; attempt < attempts; ++attempt) {
        cache->SaveNow();
        Check(Read(file) == small, "a save under the reserve replaced the file with APS5_NO_FORCED_CACHE_SAVE=1");
    }
    Check(PipelineCache::PostponedSaves() == postponedBefore + attempts, "saves after the forced-save threshold were not counted as put off");
    cache.reset();
    Check(HoldsLarge(file, large), "the teardown save did not write the cache's bytes with APS5_NO_FORCED_CACHE_SAVE=1");
    std::puts("mapped-no-forced: saves under the reserve stayed deferred past the threshold, and teardown still saved");
    return 0;
}

int RunFull(std::unique_ptr<PipelineCache> cache, const std::filesystem::path& file, const Context& context, const VkPhysicalDeviceProperties& properties) {
    cache.reset();
    {
        std::fstream header(file, std::ios::binary | std::ios::in | std::ios::out);
        const std::uint64_t bytes = std::uint64_t{1} << 32u;
        header.seekp(8);
        Check(static_cast<bool>(header.write(reinterpret_cast<const char*>(&bytes), sizeof(bytes))), "could not mark the cache file as full");
    }
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "100000000");
    const auto postponedBefore = PipelineCache::PostponedSaves();
    cache = std::make_unique<PipelineCache>(context, properties);
    Grow(cache->Handle(), 32768);
    cache->SaveNow();
    Check(PipelineCache::PostponedSaves() == postponedBefore, "the save that replaces a full file was put off for the memory of that file");
    Check(std::filesystem::file_size(file) == 24 + 32768, "the full file was not replaced before teardown");
    cache.reset();
    Check(caches.empty(), "the full file test leaked Vulkan objects");
    std::puts("mapped-full: a full AMD cache file is replaced without the memory to read it");
    return 0;
}

int RunMapped(bool lowMemory, std::unique_ptr<PipelineCache> cache, const std::filesystem::path& file, const Context& context, const VkPhysicalDeviceProperties& properties) {
    const std::size_t large = (std::size_t{70} << 20u) + 12345u;
    const auto small = Read(file);
    FillLarge(cache->Handle(), large);
    _putenv_s("APS5_NO_FORCED_CACHE_SAVE", "");
    _putenv_s("APS5_PIPELINE_CACHE_MAPPED_SAVE_MB", "1");
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_WINDOW_KIB", "16384");
    _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", lowMemory ? "100000000" : "0");
    const auto mappedBefore = PipelineCache::MappedSaves();
    const auto windowsBefore = PipelineCache::MappedSaveWindows();
    const auto postponedBefore = PipelineCache::PostponedSaves();
    const auto leftover = file.parent_path() / (file.filename().wstring() + L".tmp.map.guarded.4294967001.1.1");
    if (!lowMemory) {
        std::ofstream leftoverFile(leftover, std::ios::binary);
        Check(static_cast<bool>(leftoverFile << "abandoned"), "could not create the abandoned mapped file");
    }
    cache->SaveNow();
    Check(!std::filesystem::exists(leftover), "the first mapped save kept an abandoned file");
    if (lowMemory) {
        Check(Read(file) == small, "a save the host has no memory for replaced the file");
        Check(PipelineCache::PostponedSaves() == postponedBefore + 1, "a save the host has no memory for was not counted as put off");
        Check(!HasTemporary(file.parent_path()), "a save that was put off left a temporary file");
        cache.reset();
    }
    Check(PipelineCache::MappedSaves() == mappedBefore + 1, lowMemory ? "the teardown save was put off or was not written through a mapped file" : "the large save was not written through a mapped file");
    const auto windows = PipelineCache::MappedSaveWindows() - windowsBefore;
    Check(windows >= 1 && windows <= 4, "the mapped file was not opened to the driver a window at a time");
    Check(HoldsLarge(file, large), "the large save does not hold the cache's bytes under its header");
    Check(!HasTemporary(file.parent_path()), "the large save left a temporary file");
    if (cache) {
        const auto saved = Read(file);
        cache->SaveNow();
        Check(Read(file) == saved, "an idle save after the large one changed the file");
        cache.reset();
    }
    {
        PipelineCache reader(context, properties);
        std::lock_guard lock(mutex);
        Check(caches.at(reader.Handle()).size() == large, "a second cache did not load the large save");
    }
    Check(caches.empty(), "the mapped save test leaked Vulkan objects");
    std::printf("%s: the 70 MiB cache was saved through a mapped file in 16 MiB windows, loaded back, and no temporary file stayed\n", lowMemory ? "mapped-low-memory" : "mapped");
    return 0;
}
#endif

std::string VersionFolder() {
    char version[17];
    std::snprintf(version, sizeof(version), "%016llx", static_cast<unsigned long long>(ShaderRecompiler::ShaderDiskCache::SourceVersion()));
    return version;
}

std::string FileName() {
    return "vk-pipelines-000d-002a-00000000-" + std::string(2 * VK_UUID_SIZE, '0') + ".bin";
}

std::string Text(const std::filesystem::path& path) {
    const auto bytes = Read(path);
    return std::string(bytes.begin(), bytes.end());
}

std::size_t CacheSize(VkPipelineCache cache) {
    std::lock_guard lock(mutex);
    return caches.at(cache).size();
}

void SetEnvironment(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value == nullptr ? "" : value);
#else
    if (value != nullptr) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

void SetAge(const std::filesystem::path& file, std::chrono::hours age) {
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() - age);
}

std::filesystem::path MakeSibling(const std::filesystem::path& root, const Context& context, VkPhysicalDeviceProperties properties, const std::string& folder, std::size_t bytes, std::uint32_t device = 42, std::uint8_t uuid = 0) {
    SetEnvironment("APS5_NO_PIPELINE_CACHE_SEED", "1");
    properties.deviceID = device;
    payloadDevice = device;
    properties.pipelineCacheUUID[0] = uuid;
    payloadUuid = uuid;
    {
        PipelineCache writer(context, properties);
        Grow(writer.Handle(), bytes);
        writer.SaveNow();
    }
    payloadDevice = 42;
    payloadUuid = 0;
    SetEnvironment("APS5_NO_PIPELINE_CACHE_SEED", nullptr);
    const auto sibling = root / folder;
    std::filesystem::rename(root / VersionFolder(), sibling);
    for (const auto& entry : std::filesystem::directory_iterator(sibling)) {
        if (entry.path().extension() == ".bin" && entry.path().filename() != FileName()) std::filesystem::rename(entry.path(), sibling / FileName());
    }
    Check(std::filesystem::exists(sibling / FileName()), "the sibling folder has no cache file");
    return sibling / FileName();
}

constexpr std::array<std::string_view, 25> SeedingModes{"seed-housekeeping", "own-file", "seed-missing-root", "seed-merge", "seed-once", "seed-newest", "seed-invalid", "seed-foreign", "seed-driver-uuid", "seed-truncated", "seed-header-size", "seed-optout", "seed-alloc", "seed-driver-alloc", "seed-unloaded", "seed-read-only", "seed-publish", "seed-concurrent-writer", "seed-fifo", "seed-lost", "seed-save-alloc", "seed-damaged", "seed-link", "seed-no-load", "seed-no-save"};

std::byte CacheByte(VkPipelineCache cache, std::size_t index) {
    std::lock_guard lock(mutex);
    return caches.at(cache).at(index);
}

int RunSeeding(std::string_view mode, const std::filesystem::path& root, const Context& context, const VkPhysicalDeviceProperties& properties) {
    const auto own = root / VersionFolder() / FileName();
    auto marker = own;
    marker += ".seeded";
    const std::string older = "0000000000000001";
    const std::string newer = "0000000000000002";
    if (mode == "seed-concurrent-writer") {
        const auto sibling = MakeSibling(root, context, properties, older, 4096);
        const auto before = Read(sibling);
        {
            PipelineCache seeded(context, properties);
            PipelineCache concurrent(context, properties, false);
            Check(CacheSize(seeded.Handle()) == 4096 && CacheSize(concurrent.Handle()) == 64, "the newer key was not seeded");
            Check(!std::filesystem::exists(marker), "the seed was marked before it was saved");
            Grow(concurrent.Handle(), 4096);
            Mark(concurrent.Handle(), 100, std::byte{0});
            Mark(concurrent.Handle(), 63, std::byte{0x42});
            std::latch ready(2);
            std::jthread writer([&] {
                ready.arrive_and_wait();
                concurrent.SaveNow();
            });
            ready.arrive_and_wait();
            seeded.SaveNow();
            writer.join();
            const auto saved = Read(own);
            Check(saved.size() == before.size() && before[24 + 100] != 0 && saved[24 + 100] == before[24 + 100] && saved[24 + 63] == 0x42,
                  "the explicit saves lost either the seeded data or the concurrent writer's entry");
            Check(Text(marker) == older + "\n", "the explicit saves did not publish the seed marker");
        }
        const auto reopened = PipelineCache(context, properties);
        Check(CacheSize(reopened.Handle()) == 4096 && Text(marker) == older + "\n", "the merged cache or its marker did not survive reopening");
        Check(CacheByte(reopened.Handle(), 100) == static_cast<std::byte>(before[24 + 100]) && CacheByte(reopened.Handle(), 63) == std::byte{0x42},
              "the reopened cache lost either the seeded data or the concurrent writer's entry");
        Check(Read(sibling) == before, "the concurrent writers modified the sibling");
        std::puts("seed-concurrent-writer: both same-sized writes survived and the sibling was untouched");
        return 0;
    }
    if (mode == "seed-fifo") {
#ifdef _WIN32
        Check(false, "seed-fifo needs named pipes in the file system");
        return 1;
#else
        const auto regular = MakeSibling(root, context, properties, older, 4096);
        SetAge(regular, 2h);
        std::filesystem::create_directories(root / newer);
        const auto pipe = root / newer / FileName();
        Check(::mkfifo(pipe.c_str(), 0600) == 0, "could not create the named pipe sibling");
        std::atomic<bool> constructed{false};
        std::atomic<bool> unblocked{false};
        std::jthread watchdog([&](std::stop_token stop) {
            const auto deadline = std::chrono::steady_clock::now() + 5s;
            while (!stop.stop_requested() && !constructed && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(10ms);
            if (constructed || stop.stop_requested()) return;
            const int writer = ::open(pipe.c_str(), O_WRONLY | O_NONBLOCK);
            if (writer >= 0) {
                unblocked = true;
                ::close(writer);
            }
        });
        merges = 0;
        {
            PipelineCache cache(context, properties);
            constructed = true;
            watchdog.request_stop();
            watchdog.join();
            Check(!unblocked, "seeding opened a named pipe sibling and blocked until a writer appeared");
            Check(merges == 1 && CacheSize(cache.Handle()) == 4096, "the regular sibling was not merged when a newer sibling was a named pipe");
            cache.SaveNow();
        }
        Check(Text(marker) == older + "\n", "the marker does not name the regular sibling");
        std::puts("seed-fifo: a named pipe sibling was skipped and the regular sibling was merged");
        return 0;
#endif
    }
    if (mode == "seed-housekeeping") {
        const auto sibling = MakeSibling(root, context, properties, older, 4096);
        const auto before = Read(sibling);
        const std::vector<char> filler(std::size_t{2} << 20u, 'x');
        std::ofstream(root / older / "shader.bin", std::ios::binary).write(filler.data(), static_cast<std::streamsize>(filler.size()));
        std::ofstream(root / older / "last-used", std::ios::binary).close();
        SetEnvironment("APS5_SHADER_CACHE_NO_PRUNE", nullptr);
        SetEnvironment("APS5_SHADER_CACHE_MAX_MB", "1");
        Check(ShaderRecompiler::ShaderDiskCache::EntryDirectory() == root / VersionFolder(), "the shader disk cache did not open the test cache root");
        ShaderRecompiler::ShaderDiskCache::Shutdown();
        Check(ShaderRecompiler::ShaderDiskCache::Writers() == 0, "the shader disk cache writer did not finish its housekeeping");
        Check(!std::filesystem::exists(root / older / "shader.bin") && !std::filesystem::exists(root / older / "last-used"), "housekeeping kept the rest of a version over the size cap");
        Check(std::filesystem::exists(sibling) && Read(sibling) == before, "housekeeping removed the pipeline cache file a new version seeds from");
        merges = 0;
        {
            PipelineCache cache(context, properties);
            Check(merges == 1 && CacheSize(cache.Handle()) == 4096, "the version housekeeping trimmed was not seeded");
            cache.SaveNow();
        }
        Check(Read(own).size() == 24 + 4096 && Text(marker) == older + "\n", "the seed after housekeeping was not saved and marked");
        std::puts("seed-housekeeping: housekeeping kept the newest pipeline cache file of a version over the size cap and the new version seeded from it");
        return 0;
    }
    if (mode == "own-file") {
        {
            PipelineCache cache(context, properties);
            Check(merges == 0 && CacheSize(cache.Handle()) == 64, "a folder with no sibling was seeded");
            Check(Text(marker) == "none\n", "a folder with no sibling left no marker");
            Grow(cache.Handle());
            cache.SaveNow();
            Check(Read(own).size() == 24 + 128, "the folder's own cache was not saved");
        }
        merges = 0;
        PipelineCache again(context, properties);
        Check(merges == 0 && CacheSize(again.Handle()) == 128, "the folder's own cache did not load again as saved");
        Check(Text(marker) == "none\n", "the marker changed on a second start");
        std::puts("own-file: a folder with no sibling still loads and saves its own cache");
        return 0;
    }
    if (mode == "seed-missing-root") {
        std::filesystem::remove_all(root);
        {
            PipelineCache cache(context, properties);
            Check(merges == 0 && CacheSize(cache.Handle()) == 64, "a missing cache root was seeded");
        }
        Check(std::filesystem::exists(marker) && Text(marker) == "none\n", "a missing cache root left no marker");
        const auto kept = root / "kept";
        std::filesystem::rename(root / VersionFolder(), kept);
        MakeSibling(root, context, properties, older, 4096);
        std::filesystem::rename(kept, root / VersionFolder());
        merges = 0;
        PipelineCache again(context, properties);
        Check(merges == 0 && CacheSize(again.Handle()) == 64, "a sibling that appeared after the first start was merged");
        Check(Text(marker) == "none\n", "the marker changed on a second start");
        std::puts("seed-missing-root: a first start without a cache root marked the folder and a later sibling was not merged");
        return 0;
    }
    if (mode == "seed-merge") {
        const auto sibling = MakeSibling(root, context, properties, older, 4096);
        const auto before = Read(sibling);
        merges = 0;
        {
            PipelineCache cache(context, properties);
            Check(merges == 1, "the sibling was not merged exactly once");
            Check(CacheSize(cache.Handle()) == 4096, "the sibling's entries are not in the live cache");
            Check(!std::filesystem::exists(marker), "the seed was marked before it was saved");
            Check(!std::filesystem::exists(own), "seeding wrote the folder's own cache file itself");
            cache.SaveNow();
            Check(Read(own).size() == 24 + 4096, "the merged cache was not saved to the folder's own file");
            Check(Text(marker) == older + "\n", "the marker does not name the sibling");
        }
        Check(Read(sibling) == before, "seeding changed the sibling's file");
        Check(caches.empty(), "seeding leaked Vulkan objects");
        std::puts("seed-merge: merged the sibling's cache, saved it to the folder's own file and left the sibling alone");
        return 0;
    }
    if (mode == "seed-newest" || mode == "seed-once") {
        const auto olderFile = MakeSibling(root, context, properties, older, 2048);
        const auto newerFile = MakeSibling(root, context, properties, newer, 8192);
        const bool once = mode == "seed-once";
        SetAge(once ? newerFile : olderFile, 2h);
        SetAge(once ? olderFile : newerFile, 0h);
        const std::size_t expected = once ? 2048 : 8192;
        merges = 0;
        {
            PipelineCache cache(context, properties);
            Check(merges == 1 && CacheSize(cache.Handle()) == expected, "the newest sibling was not the one merged");
        }
        Check(Text(marker) == (once ? older : newer) + "\n", "the marker names another sibling");
        if (once) {
            SetAge(newerFile, -1h);
            merges = 0;
            PipelineCache again(context, properties);
            Check(merges == 0, "a folder already seeded merged a sibling again");
            Check(CacheSize(again.Handle()) == expected, "the folder's own cache did not load after seeding");
            Check(Text(marker) == older + "\n", "a second start rewrote the marker");
            std::puts("seed-once: the marker stopped a second merge and the folder's own file loaded");
        } else std::puts("seed-newest: merged the sibling with the newest cache file");
        return 0;
    }
    if (mode == "seed-invalid" || mode == "seed-foreign" || mode == "seed-driver-uuid" || mode == "seed-truncated" || mode == "seed-header-size") {
        const auto good = MakeSibling(root, context, properties, newer, 4096);
        const auto bad = MakeSibling(root, context, properties, older, 4096, mode == "seed-foreign" ? 99 : 42, mode == "seed-driver-uuid" ? 1 : 0);
        if (mode == "seed-invalid") {
            std::fstream file(bad, std::ios::binary | std::ios::in | std::ios::out);
            const std::array<char, 4> zero{};
            Check(static_cast<bool>(file.write(zero.data(), zero.size())), "could not corrupt the sibling");
        }
        if (mode == "seed-truncated") std::filesystem::resize_file(bad, 100);
        if (mode == "seed-header-size") {
            auto bytes = Read(bad);
            const std::uint32_t headerSize = 40;
            std::memcpy(bytes.data() + 24, &headerSize, sizeof(headerSize));
            const auto hash = ShaderRecompiler::HashBytes(std::as_bytes(std::span<const char>(bytes)).subspan(24));
            std::memcpy(bytes.data() + 16, &hash, sizeof(hash));
            std::ofstream file(bad, std::ios::binary | std::ios::trunc);
            Check(static_cast<bool>(file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))), "could not rewrite the sibling's header size");
        }
        SetAge(good, 2h);
        const auto before = Read(bad);
        const auto compatible = Read(good);
        const auto createdBefore = creations.load();
        merges = 0;
        for (int start = 0; start < 2; ++start) {
            PipelineCache cache(context, properties);
            Check(merges == 0, "a sibling that is not valid for this device was merged");
            Check(CacheSize(cache.Handle()) == 64, "the live cache changed although the sibling was not valid");
            Check(Text(marker) == "refused " + older + "\n", "an ignored sibling left no marker");
        }
        Check(Read(bad) == before && Read(good) == compatible, "a refused seed changed a prior key");
        Check(creations == createdBefore + 2, "a refused seed reached the Vulkan driver");
        std::printf("%.*s: ignored the sibling, left a marker and did not look again\n", static_cast<int>(mode.size()), mode.data());
        return 0;
    }
    if (mode == "seed-lost") {
        MakeSibling(root, context, properties, older, 4096);
        {
            PipelineCache seeded(context, properties);
            seeded.SaveNow();
        }
        Check(Text(marker) == older + "\n", "the first seed was not marked");
        std::filesystem::remove(own);
        merges = 0;
        {
            PipelineCache again(context, properties);
            Check(merges == 1 && CacheSize(again.Handle()) == 4096, "a marked seed whose cache file was removed was not seeded again");
            again.SaveNow();
        }
        Check(Read(own).size() == 24 + 4096 && Text(marker) == older + "\n", "the repeated seed was not saved and marked");
        {
            std::fstream file(own, std::ios::binary | std::ios::in | std::ios::out);
            const std::array<char, 4> zero{};
            file.seekp(24 + 200);
            Check(static_cast<bool>(file.write(zero.data(), zero.size())), "could not damage the seeded cache file");
        }
        merges = 0;
        {
            PipelineCache damaged(context, properties);
            Check(merges == 1 && CacheSize(damaged.Handle()) == 4096, "a marked seed whose cache file was damaged was not seeded again");
        }
        Check(Text(marker) == older + "\n", "the repeated seed after damage was not marked");
        merges = 0;
        PipelineCache settled(context, properties);
        Check(merges == 0 && CacheSize(settled.Handle()) == 4096, "a seed whose cache file loads was merged again");
        std::puts("seed-lost: a removed or damaged seeded cache was seeded again and a loaded one was not");
        return 0;
    }
    if (mode == "seed-save-alloc") {
        const auto sibling = MakeSibling(root, context, properties, older, 4096);
        const auto before = Read(sibling);
        {
            PipelineCache seeded(context, properties);
            seeded.SaveNow();
        }
        const auto saved = Read(own);
        Check(saved.size() == 24 + 4096 && Text(marker) == older + "\n", "the seed was not saved and marked");
        {
            PipelineCache writer(context, properties, false);
            Grow(writer.Handle(), 4096, std::byte{0});
            Mark(writer.Handle(), 63, std::byte{0x42});
            for (const auto failed : {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY}) {
                {
                    std::lock_guard lock(mutex);
                    failSeedCreation = failed;
                }
                writer.SaveNow();
                Check(failSeedCreation == VK_SUCCESS, "the save did not read the seeded cache file");
                Check(Read(own) == saved, "a save that ran out of driver memory replaced the seeded cache file");
            }
            writer.SaveNow();
            const auto merged = Read(own);
            Check(merged.size() == 24 + 4096 && merged[24 + 100] == before[24 + 100] && merged[24 + 63] == 0x42, "the save after the driver memory failures did not merge with the seeded cache file");
        }
        std::puts("seed-save-alloc: a save that ran out of driver memory kept the seeded cache file and the next save merged with it");
        return 0;
    }
    if (mode == "seed-damaged") {
        const auto sibling = MakeSibling(root, context, properties, older, 4096);
        std::filesystem::create_directories(own.parent_path());
        std::filesystem::copy_file(sibling, own);
        const auto expected = Read(own);
        merges = 0;
        {
            PipelineCache cache(context, properties);
            Check(merges == 1 && CacheSize(cache.Handle()) == 4096, "the sibling was not merged into a folder holding the same entries");
            {
                std::fstream file(own, std::ios::binary | std::ios::in | std::ios::out);
                const std::array<char, 4> zero{};
                file.seekp(24 + 200);
                Check(static_cast<bool>(file.write(zero.data(), zero.size())), "could not damage the folder's cache file");
            }
            cache.SaveNow();
            Check(Read(own) == expected, "a save with a pending seed acknowledged a cache file whose entries were damaged");
            Check(Text(marker) == older + "\n", "the repaired seed was not marked");
        }
        std::puts("seed-damaged: a pending seed was acknowledged only after the damaged cache file was rewritten");
        return 0;
    }
    if (mode == "seed-link") {
#ifdef _WIN32
        Check(false, "seed-link needs symbolic links that a test user can create");
        return 1;
#else
        const auto outsideRoot = root.parent_path() / (root.filename().string() + "-outside");
        std::filesystem::remove_all(outsideRoot);
        std::filesystem::create_directories(outsideRoot);
        const auto outsideFolder = outsideRoot / "folder";
        std::filesystem::rename(MakeSibling(root, context, properties, older, 4096).parent_path(), outsideFolder);
        std::filesystem::create_directory_symlink(outsideFolder, root / older);
        std::filesystem::create_directories(root / newer);
        std::filesystem::create_symlink(outsideFolder / FileName(), root / newer / FileName());
        const auto before = Read(outsideFolder / FileName());
        merges = 0;
        {
            PipelineCache cache(context, properties);
            Check(merges == 0 && CacheSize(cache.Handle()) == 64, "a sibling reached through a link out of the cache root was merged");
        }
        Check(Text(marker) == "none\n", "the linked siblings were not skipped");
        Check(Read(outsideFolder / FileName()) == before, "seeding changed a file outside the cache root");
        std::filesystem::remove_all(outsideRoot);
        std::puts("seed-link: a linked sibling folder and a linked sibling file were not read");
        return 0;
#endif
    }
    if (mode == "seed-no-load" || mode == "seed-no-save") {
        MakeSibling(root, context, properties, older, 4096);
        const char* name = mode == "seed-no-load" ? "APS5_PIPELINE_CACHE_NO_LOAD" : "APS5_PIPELINE_CACHE_NO_SAVE";
        SetEnvironment(name, "1");
        merges = 0;
        {
            PipelineCache cache(context, properties);
            Check(merges == 0 && CacheSize(cache.Handle()) == 64, "a cache that does not load or save its file was seeded");
        }
        Check(!std::filesystem::exists(marker) && !std::filesystem::exists(own), "a cache that does not load or save its file wrote to the folder");
        SetEnvironment(name, nullptr);
        merges = 0;
        PipelineCache again(context, properties);
        Check(merges == 1 && CacheSize(again.Handle()) == 4096, "seeding did not run once the switch was removed");
        std::printf("%.*s: the switch stopped seeding without writing a marker\n", static_cast<int>(mode.size()), mode.data());
        return 0;
    }
    if (mode == "seed-optout") {
        MakeSibling(root, context, properties, older, 4096);
        SetEnvironment("APS5_NO_PIPELINE_CACHE_SEED", "1");
        merges = 0;
        {
            PipelineCache cache(context, properties);
            Check(merges == 0 && CacheSize(cache.Handle()) == 64, "the opt-out switch did not stop seeding");
            Check(!std::filesystem::exists(marker), "the opt-out switch left a marker");
        }
        SetEnvironment("APS5_NO_PIPELINE_CACHE_SEED", nullptr);
        merges = 0;
        PipelineCache again(context, properties);
        Check(merges == 1 && CacheSize(again.Handle()) == 4096, "seeding did not run once the switch was removed");
        std::puts("seed-optout: the switch disabled seeding and left the folder open to it");
        return 0;
    }
    if (mode == "seed-read-only") {
        merges = 0;
        {
            PipelineCache cache(context, properties, true, true);
            Check(merges == 0 && CacheSize(cache.Handle()) == 64, "a read-only cache with no sibling was seeded");
        }
        Check(!std::filesystem::exists(marker), "a read-only cache with no sibling left a marker");
        MakeSibling(root, context, properties, older, 4096);
        merges = 0;
        {
            PipelineCache cache(context, properties, true, true);
            Check(merges == 0 && CacheSize(cache.Handle()) == 64, "a read-only cache was seeded");
            cache.SaveNow();
        }
        Check(!std::filesystem::exists(marker) && !std::filesystem::exists(own), "a read-only cache wrote a marker or its cache file");
        PipelineCache again(context, properties);
        Check(merges == 1 && CacheSize(again.Handle()) == 4096, "a read-only cache stopped the next cache from seeding");
        std::puts("seed-read-only: a read-only cache neither seeded nor wrote and the next cache seeded");
        return 0;
    }
    if (mode == "seed-publish") {
        using SaveOutcome = AgcDriver::Graphics::PipelineCacheSaveOutcome;
        const auto sibling = MakeSibling(root, context, properties, older, 4096);
        const auto before = Read(sibling);
        {
            PipelineCache cache(context, properties);
            Check(CacheSize(cache.Handle()) == 4096, "the published cache was not seeded");
            Check(cache.Publish() == SaveOutcome::Saved, "a seeded cache was not published");
            Check(Read(own).size() == 24 + 4096 && Text(marker) == older + "\n", "publication did not save and mark the seed");
            Check(cache.Publish() == SaveOutcome::Unchanged, "an unchanged seeded cache was published again");
            std::fstream file(own, std::ios::binary | std::ios::in | std::ios::out);
            file.seekp(24 + 200);
            file.put(static_cast<char>(Read(own)[24 + 200] ^ 0x55));
            file.close();
            Check(cache.Publish() == SaveOutcome::Saved, "publication did not replace a damaged cache file");
        }
        Check(Read(own) == before, "the republished cache lost seeded data");
        Check(caches.empty(), "publishing a seeded cache leaked Vulkan objects");
        std::puts("seed-publish: publication saved and marked the seed, then repaired a damaged file");
        return 0;
    }
    if (mode == "seed-unloaded") {
        MakeSibling(root, context, properties, older, 4096);
        merges = 0;
        PipelineCache cache(context, properties, false);
        Check(merges == 0 && CacheSize(cache.Handle()) == 64, "a cache that does not load its file was seeded");
        Check(!std::filesystem::exists(marker), "a cache that does not load its file left a marker");
        std::puts("seed-unloaded: a cache that does not load its file is not seeded");
        return 0;
    }
    MakeSibling(root, context, properties, older, 4096);
    merges = 0;
    if (mode == "seed-driver-alloc") {
        for (const auto failed : {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY}) {
            failSeedCreation = failed;
            {
                PipelineCache attempt(context, properties);
                Check(failSeedCreation == VK_SUCCESS && CacheSize(attempt.Handle()) == 64, "the transient driver allocation failure did not leave the empty cache usable");
                Check(!std::filesystem::exists(marker), "the transient driver allocation failure left a permanent seed marker");
            }
            Check(!std::filesystem::exists(marker), "teardown marked a failed driver allocation");
        }
        PipelineCache retry(context, properties);
        Check(CacheSize(retry.Handle()) == 4096 && merges == 1, "the sibling seed did not retry after transient driver allocation failures");
        retry.SaveNow();
        Check(Text(marker) == older + "\n", "the successful retry left no marker");
        return 0;
    }
    failMerge = true;
    bool failed = false;
    try {
        PipelineCache attempt(context, properties);
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    Check(failed && faults == 1, "the allocation failure during seeding was not propagated");
    Check(caches.empty(), "the failed seeding leaked a Vulkan pipeline cache");
    Check(!std::filesystem::exists(marker), "the failed seeding left a marker");
    {
        PipelineCache retry(context, properties);
        Check(CacheSize(retry.Handle()) == 4096, "seeding could not retry after the allocation failure");
        retry.SaveNow();
        Check(Text(marker) == older + "\n", "the retry left no marker");
    }
    Check(caches.empty(), "the retry leaked a Vulkan pipeline cache");
    std::puts("seed-alloc: propagated the allocation failure, released the cache and seeded on the retry");
    return 0;
}

}

int main(int argc, char** argv) {
    const bool concurrentSave = argc == 3 && std::string_view(argv[1]) == "first-save";
    Check(argc == 2 || concurrentSave, "expected a cache test mode, with an optional writer role for first-save");
    const std::string_view writer = concurrentSave ? argv[2] : "";
    if (concurrentSave) Check(writer == "first" || writer == "second", "expected first or second cache writer");
    const std::string_view mode(argv[1]);
    const bool seedingMode = std::find(SeedingModes.begin(), SeedingModes.end(), mode) != SeedingModes.end();
    Check(mode == "startup" || mode == "shared-file" || mode == "now" || mode == "busy" || mode == "destructor" || mode == "worker" || mode == "interval-on" || mode == "interval-off" || mode == "interval-size" || mode == "interval-bytes" || mode == "read-retry" || mode == "first-save" || mode == "flush-before-replace" || mode == "external-merge" || mode == "stale-merge" || mode == "unloadable-data" || mode == "mapped" || mode == "mapped-low-memory" || mode == "mapped-sweep-retry" || mode == "mapped-default" || mode == "mapped-no-slot" || mode == "mapped-no-protection" || mode == "mapped-no-helper" || mode == "mapped-working-set" || mode == "mapped-stress" || mode == "mapped-starved" || mode == "mapped-no-forced" || mode == "mapped-full" || mode == "full" || mode == "put-off" || mode == "setting" || mode == "read-shared-delete" || seedingMode, "unknown mode");
    if (mode == "put-off") {
        const std::uint64_t mib = std::uint64_t{1} << 20u;
        const auto limit = PipelineCache::PutOffsBeforeForcedSave;
        Check(PipelineCache::AffordsSave(4096 * mib, 256 * mib, 2048 * mib, 0) && PipelineCache::AffordsSave(2304 * mib, 256 * mib, 2048 * mib, 0), "a save that leaves the reserve free was put off");
        Check(PipelineCache::AffordsSave(100 * mib, 256 * mib, 0, 0) && PipelineCache::AffordsSave(0, 256 * mib, 2048 * mib, 0), "a save was put off with no reserve or no memory report");
        for (std::uint64_t putOff = 0; putOff < limit; ++putOff) Check(!PipelineCache::AffordsSave(1500 * mib, 256 * mib, 2048 * mib, putOff), "a save under the reserve was written before enough saves in a row were put off");
        Check(PipelineCache::AffordsSave(1500 * mib, 256 * mib, 2048 * mib, limit) && PipelineCache::AffordsSave(256 * mib, 256 * mib, 2048 * mib, limit + 3), "a save the free memory covers was still put off after enough saves in a row were");
        Check(!PipelineCache::AffordsSave(255 * mib, 256 * mib, 2048 * mib, limit) && !PipelineCache::AffordsSave(100 * mib, 256 * mib, 2048 * mib, 1000), "a save the free memory does not cover was written");
        std::puts("put-off: a save under the reserve is written after enough saves in a row were put off, and only when the free memory covers it");
        return 0;
    }
    if (mode == "full") {
        const std::uint64_t limit = std::uint64_t{1} << 32u;
#ifdef _WIN32
        const bool stops = true;
#else
        const bool stops = false;
#endif
        Check(!PipelineCache::StopsGrowing(0x1002u, limit - 1u) && PipelineCache::StopsGrowing(0x1002u, limit) == stops, "an AMD cache file is not dropped exactly from 4 GiB on Windows");
        Check(!PipelineCache::StopsGrowing(0x10deu, limit) && !PipelineCache::StopsGrowing(0x8086u, limit), "another vendor's cache file was dropped for its size");
        std::puts("full: only an AMD cache file of 4 GiB or more on Windows is dropped");
        return 0;
    }
    if (mode == "setting") {
        using Value = std::optional<std::uint64_t>;
        Check(PipelineCache::ParseSetting("256", 20) == Value(std::uint64_t{256} << 20u) && PipelineCache::ParseSetting("0", 10) == Value(0), "a whole number was not read as a setting");
        for (const std::string_view text : {"", " 12", "12 ", "12x", "x12", "-1", "+1", "0x10", "1.5", "off", "18446744073709551616"}) Check(!PipelineCache::ParseSetting(text, 0).has_value(), "a setting that is not a whole number in range was accepted");
        Check(PipelineCache::ParseSetting("18446744073709551615", 0) == Value(std::numeric_limits<std::uint64_t>::max()), "the largest value was not read");
        Check(PipelineCache::ParseSetting("17592186044415", 20) == Value(std::uint64_t{17592186044415u} << 20u), "the largest size in MiB was not read");
        Check(!PipelineCache::ParseSetting("17592186044416", 20).has_value() && !PipelineCache::ParseSetting("18014398509481984", 10).has_value(), "a size that overflows when scaled was accepted");
        std::puts("setting: whole numbers in range are read; text, signs, spaces and sizes that overflow when scaled are refused");
        return 0;
    }
#ifndef _WIN32
    if (mode == "read-retry" || mode == "read-shared-delete" || mode.starts_with("mapped")) return 77;
#endif
    const auto root = concurrentSave ? std::filesystem::current_path() / "cache" :
        std::filesystem::temp_directory_path() / ("aps5-cache-allocation-" + std::to_string(std::random_device{}()));
    if (!concurrentSave) Check(std::filesystem::create_directory(root), "test cache directory already exists");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            if (path.empty()) return;
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } cleanup{concurrentSave ? std::filesystem::path{} : root};
#ifdef _WIN32
    if (mode == "mapped-working-set") return RunWorkingSet(root);
    if (mode == "mapped-stress") return RunStress(root);
    if (mode == "mapped-no-helper") {
        const auto refused = MappedCacheFile::Create(root / "refused", MappedCacheFile::TrimmedFromBytes, std::size_t{16} << 20u, [](std::function<void()>) -> std::thread {
            throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
        });
        Check(refused == nullptr, "a mapped file whose helper thread could not start was handed out");
        Check(std::filesystem::is_empty(root), "a mapped file whose helper thread could not start left its temporary file");
        std::vector<std::unique_ptr<MappedCacheFile>> windowed;
        for (int index = 0; index < 4; ++index) {
            windowed.push_back(MappedCacheFile::Create(root / ("windowed-" + std::to_string(index)), 8192, 4096, {}));
            Check(windowed.back() != nullptr, "a mapped file whose helper thread could not start kept its window slot");
        }
        std::puts("mapped-no-helper: a helper thread that cannot start rejects the mapping, removes its file and frees its slot");
        return 0;
    }
    _putenv_s("ANYPS5_NO_SHADER_CACHE", "0");
    _wputenv_s(L"ANYPS5_SHADER_CACHE_DIR", root.wstring().c_str());
#else
    setenv("ANYPS5_NO_SHADER_CACHE", "0", 1);
    setenv("ANYPS5_SHADER_CACHE_DIR", root.string().c_str(), 1);
#endif
    Context context{};
    context.device = reinterpret_cast<VkDevice>(std::uintptr_t{1});
    context.deviceProc = Resolve;
    VkPhysicalDeviceProperties properties{};
    if (mode == "mapped-full") payloadVendor = 0x1002;
    properties.vendorID = payloadVendor;
    properties.deviceID = 42;
    if (seedingMode) return RunSeeding(mode, root, context, properties);
    SetEnvironment("APS5_NO_PIPELINE_CACHE_SEED", "1");
    if (mode == "startup") {
        failStartup = true;
        bool failed = false;
        try {
            PipelineCache attempt(context, properties);
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        Check(failed && faults == 1, "saver startup allocation failure was not propagated");
        Check(caches.empty(), "failed saver startup leaked the Vulkan pipeline cache");
        {
            PipelineCache retry(context, properties);
            Check(retry.Handle() != VK_NULL_HANDLE, "cache creation could not retry after failed saver startup");
        }
        Check(caches.empty(), "successful retry leaked a Vulkan pipeline cache");
        std::puts("startup: propagated the allocation failure, released the cache and allowed recreation");
        return 0;
    }
    if (concurrentSave) return RunConcurrentSave(writer == "first", root, context, properties);
    if (mode == "read-retry") initialBytes = 32768;
    if (mode == "interval-on" || mode == "interval-off") {
        const bool intervalOn = mode == "interval-on";
        for (const std::uint64_t lastSaveBytes : {std::uint64_t{0}, std::uint64_t{1} << 30u})
            Check(PipelineCacheTestAccess::SaveInterval(lastSaveBytes) == (intervalOn ? 1s : 0s), "the saver did not select the configured interval");
        {
            PipelineCache cache(context, properties);
            if (intervalOn) {
                const auto deadline = std::chrono::steady_clock::now() + 5s;
                while (!PipelineCacheTestAccess::HasHeader(cache) && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(20ms);
                Check(PipelineCacheTestAccess::HasHeader(cache), "the cache did not save at the shorter interval");
            } else {
                Check(!PipelineCacheTestAccess::HasHeader(cache), "the cache saved with the periodic timer disabled");
            }
        }
        Check(caches.empty(), "the interval test leaked Vulkan objects");
        PipelineCache reloaded(context, properties);
        Check(PipelineCacheTestAccess::HasHeader(reloaded), "device teardown did not save the cache");
        return 0;
    }
    if (mode == "interval-size") {
        constexpr std::uint64_t mebibyte = std::uint64_t{1} << 20u;
        Check(PipelineCacheTestAccess::SaveInterval(0) == 10s && PipelineCacheTestAccess::SaveInterval(160 * mebibyte) == 10s, "a small save lengthened the default interval");
        Check(PipelineCacheTestAccess::SaveInterval(320 * mebibyte) == 20s && PipelineCacheTestAccess::SaveInterval(1600 * mebibyte) == 100s, "the default interval did not grow with the last save");
        Check(PipelineCacheTestAccess::SaveInterval(std::uint64_t{1} << 40u) == 300s, "the default interval after a large save is not bounded");
        std::puts("interval-size: the default interval follows the size of the last save within its bounds");
        return 0;
    }
    if (mode == "interval-bytes") {
        constexpr std::size_t large = std::size_t{192} << 20u;
        {
            PipelineCache cache(context, properties);
            Check(PipelineCacheTestAccess::LastSaveBytes(cache) == 0, "a cache that was not saved yet recorded a save");
            Grow(cache.Handle(), large);
            cache.SaveNow();
            Check(PipelineCacheTestAccess::LastSaveBytes(cache) == large, "a save did not record the bytes it copied");
            cache.SaveNow();
            Check(PipelineCacheTestAccess::LastSaveBytes(cache) == 0, "a save with nothing to write kept the size of the one before");
            Grow(cache.Handle(), large + 32);
            const auto filled = fills.load();
            cache.SaveNow();
            Check(fills == filled + 1, "an explicit save did not write the grown cache at once");
        }
        Check(caches.empty(), "the save size test leaked Vulkan objects");
        std::puts("interval-bytes: each save records the bytes it copied");
        return 0;
    }
    if (mode == "unloadable-data") {
        const auto saved = [&] {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) if (entry.path().extension() == ".bin") return true;
            return false;
        };
        truncateData = true;
        {
            PipelineCache cache(context, properties);
            cache.SaveNow();
            Check(!saved(), "a save wrote pipeline cache data shorter than its Vulkan header");
            const auto filled = fills.load();
            cache.SaveNow();
            Check(fills == filled, "a save filled the cache data again although neither the cache nor the file changed since the driver returned too little");
        }
        Check(!saved(), "the teardown save wrote pipeline cache data shorter than its Vulkan header");
        truncateData = false;
        {
            PipelineCache cache(context, properties);
            Mark(cache.Handle(), 8, std::byte{14});
            cache.SaveNow();
            Check(!saved(), "a save wrote pipeline cache data whose Vulkan header names another device");
            Mark(cache.Handle(), 8, std::byte{13});
            Grow(cache.Handle(), 96);
            cache.SaveNow();
            Check(saved(), "a save of pipeline cache data with this device's Vulkan header wrote no file");
        }
        Check(caches.empty(), "the unloadable data test leaked Vulkan objects");
        std::puts("unloadable-data: pipeline cache data a later run would ignore was not saved or filled again until the cache changed, and valid data was saved");
        return 0;
    }
    auto cache = std::make_unique<PipelineCache>(context, properties);
    using SaveOutcome = AgcDriver::Graphics::PipelineCacheSaveOutcome;
    cache->SaveNow();
    const auto file = SavedCacheFile(root);
    Check(!file.empty(), "initial save created no cache file");
#ifdef _WIN32
    if (mode == "read-shared-delete") {
        constexpr auto marker = std::byte{0x5a};
        Mark(cache->Handle(), 48, marker);
        Check(cache->Publish() == SaveOutcome::Saved, "could not write the marked cache");
        const auto writer = CreateFileW(file.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Check(writer != INVALID_HANDLE_VALUE, "could not acquire a replacement handle");
        struct Close { HANDLE handle; ~Close() { CloseHandle(handle); } } close{writer};
        PipelineCache reader(context, properties, true, true);
        std::lock_guard lock(mutex);
        Check(caches.at(reader.Handle()).at(48) == marker, "the cache reader excluded a handle with delete access");
        return 0;
    }
#endif
    if (mode == "first-save") {
        Grow(cache->Handle());
        const auto before = creations.load();
        cache->SaveNow();
        Check(Read(file).size() == 24 + 128, "the save after the first one did not write the grown cache");
        Check(creations == before, "a cache read back and merged the file its own first save wrote");
        Check(cache->Publish() == SaveOutcome::Unchanged, "a valid existing cache was not reported unchanged");
        cache.reset();
        Check(caches.empty(), "the first-save test leaked Vulkan objects");
        const auto kept = Read(file);
        {
            PipelineCache shrunk(context, properties);
            Grow(shrunk.Handle(), 64);
            Check(shrunk.Publish() == SaveOutcome::Failed, "publishing a cache smaller than the file it loaded was not reported failed");
            Check(Read(file) == kept, "publishing a smaller cache replaced the file it loaded");
        }
        Check(Read(file) == kept, "a published cache saved again at teardown");
        Check(caches.empty(), "the minimum-size publication test leaked Vulkan objects");
        std::puts("first-save: the save after a cache's first one in a new folder wrote the file without reading it back");
        return 0;
    }
    if (mode == "flush-before-replace") {
#ifdef _WIN32
        return 77;
#else
        flushWatched = file;
        Grow(cache->Handle());
        flushes.clear();
        cache->SaveNow();
        struct stat saved {};
        Check(Read(file).size() == 24 + 128 && ::stat(file.c_str(), &saved) == 0, "the save did not write the grown cache");
        Check(std::any_of(flushes.begin(), flushes.end(), [&](const Flush& flush) { return flush.file.st_ino == saved.st_ino && flush.file.st_size == saved.st_size && !flush.named; }), "the saved cache file was not flushed to disk before it replaced the old one");
        const auto kept = Read(file);
        Grow(cache->Handle(), 192);
        flushError = EIO;
        cache->SaveNow();
        flushError = 0;
        const auto temporaries = std::count_if(std::filesystem::directory_iterator(file.parent_path()), std::filesystem::directory_iterator{}, [](const auto& entry) { return entry.path().filename().string().find(".tmp") != std::string::npos; });
        Check(Read(file) == kept && temporaries == 0, "a save whose flush failed replaced the cache file or left its temporary file behind");
        cache.reset();
        Check(caches.empty(), "the flush test leaked Vulkan objects");
        std::puts("flush-before-replace: a save flushes the new cache file to disk before it replaces the old one, and keeps the old one when the flush fails");
        return 0;
#endif
    }
    if (mode == "stale-merge") {
        {
            PipelineCache writer(context, properties);
            Grow(writer.Handle(), 96);
            Mark(writer.Handle(), 40, std::byte{0xb1});
            writer.SaveNow();
        }
        const auto older = Read(file);
        {
            PipelineCache writer(context, properties, false);
            Grow(writer.Handle(), 96);
            Mark(writer.Handle(), 40, std::byte{0});
            Mark(writer.Handle(), 44, std::byte{0xc1});
            writer.SaveNow();
        }
        const auto newer = Read(file);
        Check(newer.size() == older.size() && newer[24 + 44] == static_cast<char>(0xc1) && newer != older, "the second writer did not save a same-sized newer cache");
        const auto put = [&](const std::vector<char>& bytes) {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            Check(static_cast<bool>(out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))), "could not write the cache file");
        };
        put(older);
        Mark(cache->Handle(), 48, std::byte{0xa1});
        duringMerge = [&] { put(newer); };
        cache->SaveNow();
        Check(!duringMerge, "the save did not merge the file it read");
        Check(Read(file) == newer, "a save merged with an older file replaced the newer file another writer saved meanwhile");
        cache->SaveNow();
        const auto saved = Read(file);
        Check(saved.size() == newer.size() && saved[24 + 40] == static_cast<char>(0xb1) && saved[24 + 44] == static_cast<char>(0xc1) && saved[24 + 48] == static_cast<char>(0xa1),
              "the next save did not merge the newer file with the cache's own entry");
        cache.reset();
        Check(caches.empty(), "the stale-merge test leaked Vulkan objects");
        std::puts("stale-merge: a save left alone a file replaced during its merge and merged it on the next save");
        return 0;
    }
    if (mode == "shared-file") {
        Grow(cache->Handle(), 96);
        cache->SaveNow();
        PipelineCache loaded(context, properties, true, false, true);
        Grow(cache->Handle(), 128);
        Mark(cache->Handle(), 100, std::byte{0xb1});
        cache->SaveNow();
        auto before = creations.load();
        const auto external = Read(file);
        loaded.SaveUnlessBusy();
        Check(creations == before && Read(file) == external, "a periodic save with nothing new merged and rewrote a file another cache had saved");
        Grow(loaded.Handle(), 160);
        Mark(loaded.Handle(), 100, std::byte{0});
        Mark(loaded.Handle(), 140, std::byte{0xa1});
        loaded.SaveUnlessBusy();
        auto saved = Read(file);
        Check(creations == before + 1 && saved.size() == 24 + 160 && saved[24 + 100] == static_cast<char>(0xb1) && saved[24 + 140] == static_cast<char>(0xa1),
              "a cache loaded from the file did not merge another cache's newer save");
        before = creations.load();
        Grow(loaded.Handle(), 192);
        loaded.SaveUnlessBusy();
        saved = Read(file);
        Check(creations == before && saved.size() == 24 + 192 && saved[24 + 100] == static_cast<char>(0xb1) && saved[24 + 140] == static_cast<char>(0xa1),
              "a cache loaded from the file read it back again after merging it, or lost the other cache's entry");
        const auto newest = Read(file);
        before = creations.load();
        cache->SaveUnlessBusy();
        Check(creations == before && Read(file) == newest, "an idle cache rewrote the file after the loaded cache saved it");
        PipelineCache unsynchronized(context, properties);
        Grow(cache->Handle(), 224);
        Mark(cache->Handle(), 200, std::byte{0xc1});
        cache->SaveNow();
        Grow(unsynchronized.Handle(), 256);
        Mark(unsynchronized.Handle(), 200, std::byte{0});
        unsynchronized.SaveUnlessBusy();
        saved = Read(file);
        Check(saved.size() == 24 + 256 && saved[24 + 200] == static_cast<char>(0xc1), "a cache without synchronized merges lost another cache's entry");
        {
            std::lock_guard lock(mutex);
            Check(caches.at(unsynchronized.Handle())[200] == std::byte{0}, "a live cache without synchronized merges was used as a merge destination");
        }
        std::puts("shared-file: two caches of one file did not rewrite each other's saves, and the loaded one merged the file only once");
        return 0;
    }
    if (mode == "external-merge") {
        {
            PipelineCache writer(context, properties);
            Grow(writer.Handle(), 96);
            Mark(writer.Handle(), 40, std::byte{0xb1});
            writer.SaveNow();
        }
        const auto external = Read(file);
        Check(external.size() == 24 + 96 && external[24 + 40] == static_cast<char>(0xb1), "the second writer did not update the cache file");
        Mark(cache->Handle(), 48, std::byte{0xa1});
        auto before = creations.load();
        cache->SaveNow();
        const auto firstMerge = Read(file);
        Check(creations == before + 1 && firstMerge.size() == external.size() &&
              firstMerge[24 + 40] == static_cast<char>(0xb1) && firstMerge[24 + 48] == static_cast<char>(0xa1),
              "a same-sized merge did not preserve both writers' entries");
        before = creations.load();
        cache->SaveNow();
        Check(creations == before && Read(file) == firstMerge, "an idle save changed the merged file");
        for (const std::size_t bytes : {std::size_t{128}, std::size_t{160}}) {
            Grow(cache->Handle(), bytes);
            before = creations.load();
            cache->SaveNow();
            const auto saved = Read(file);
            Check(saved.size() == 24 + bytes, "the save after an external merge did not write the grown cache");
            Check(saved[24 + 40] == static_cast<char>(0xb1), "a save after an external merge lost the other writer's entry");
            Check(saved[24 + 48] == static_cast<char>(0xa1), "a save after an external merge lost the cache's own entry");
            Check(creations == before + 1, "a cache that lacks another writer's entries saved over the file without merging it");
        }
        Mark(cache->Handle(), 56, std::byte{0xc1});
        before = creations.load();
        Check(cache->Publish() == PipelineCacheSaveOutcome::Saved, "equal-sized changed cache content was not published");
        const auto combined = Read(file);
        Check(combined.size() == 24 + 160 &&
              combined[24 + 40] == static_cast<char>(0xb1) && combined[24 + 48] == static_cast<char>(0xa1) && combined[24 + 56] == static_cast<char>(0xc1),
              "equal-sized cache publication dropped one writer's entry");
        Check(cache->Publish() == PipelineCacheSaveOutcome::Unchanged, "identical cache content was published again");
#ifdef _WIN32
        {
            _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "0");
            PipelineCache writer(context, properties);
            const auto payloadBytes = std::size_t{64} << 20u;
            Grow(writer.Handle(), payloadBytes);
            writer.SaveNow();
            Check(std::filesystem::file_size(file) == 24 + payloadBytes, "the large external cache was not written");
        }
        _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "17592186044415");
        before = creations.load();
        Check(cache->Publish() == PipelineCacheSaveOutcome::Failed, "publication exceeded the external cache read reserve");
        Check(creations == before, "publication built a merge cache before checking the external file's memory reserve");
        _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "0");
#endif
        cache.reset();
        Check(caches.empty(), "the external-merge test leaked Vulkan objects");
        std::puts("external-merge: merging preserved both writers' entries even when the file size stayed the same");
        return 0;
    }
#ifdef _WIN32
    if (mode == "mapped-no-slot" || mode == "mapped-no-protection") return RunUnthrottled(mode == "mapped-no-slot", std::move(cache), file, root, context, properties);
    if (mode == "mapped-sweep-retry") {
        _putenv_s("APS5_NO_FORCED_CACHE_SAVE", "");
    _putenv_s("APS5_PIPELINE_CACHE_MAPPED_SAVE_MB", "1");
        _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "0");
        std::error_code error;
        const auto native = ShaderRecompiler::NativeCachePath_nid_no_patch(file, error);
        Check(!error, "could not resolve the test cache path");
        std::filesystem::create_directories(native.parent_path());
        auto orphan = native;
        orphan += L".tmp.map.guarded.1.1.0";
        std::ofstream(orphan, std::ios::binary) << 'x';
        Check(std::filesystem::exists(orphan), "could not create the abandoned save");

        Grow(cache->Handle(), 32768);
        cache->SaveNow();
        Check(std::filesystem::file_size(native) == 24 + 32768 && std::filesystem::exists(orphan), "a buffered save swept mapped temporary files");

        auto writer = MappedCacheFile::Create(native, 8192, 4096, {});
        Check(writer != nullptr, "could not hold the mapped save guard");
        const auto mappedBefore = PipelineCache::MappedSaves();
        Grow(cache->Handle(), std::size_t{2} << 20u);
        cache->SaveNow();
        Check(PipelineCache::MappedSaves() == mappedBefore && std::filesystem::exists(orphan), "a busy writer did not defer the sweep");
        writer.reset();

        Grow(cache->Handle(), std::size_t{3} << 20u);
        cache->SaveNow();
        Check(PipelineCache::MappedSaves() == mappedBefore + 1 && !std::filesystem::exists(orphan), "the next mapped save did not retry the sweep");
        std::ofstream(orphan, std::ios::binary) << 'y';
        Check(std::filesystem::exists(orphan), "could not create an orphan after the first sweep");
        Grow(cache->Handle(), std::size_t{4} << 20u);
        cache->SaveNow();
        Check(PipelineCache::MappedSaves() == mappedBefore + 2 && !std::filesystem::exists(orphan), "a later mapped save did not sweep the new orphan");
        return 0;
    }
    if (mode == "mapped-default") {
        const std::size_t large = (std::size_t{257} << 20u) + 12345u;
        Grow(cache->Handle(), large);
        _putenv_s("APS5_PIPELINE_CACHE_MAPPED_SAVE_MB", "");
        _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "0");
        const auto mappedBefore = PipelineCache::MappedSaves();
        cache->SaveNow();
        Check(std::filesystem::file_size(file) == 24 + large, "the default save did not write the large cache");
        Check(PipelineCache::MappedSaves() == mappedBefore, "a save was written through a mapped file without APS5_PIPELINE_CACHE_MAPPED_SAVE_MB");
        Check(!HasTemporary(file.parent_path()), "the default save left a temporary file");
        cache.reset();
        Check(caches.empty(), "the default save test leaked Vulkan objects");
        std::puts("mapped-default: without the switch a 257 MiB cache was saved from a buffer");
        return 0;
    }
    if (mode == "mapped-starved") return RunStarved(std::move(cache), file, context, properties);
    if (mode == "mapped-full") return RunFull(std::move(cache), file, context, properties);
    if (mode == "mapped-no-forced") return RunNoForced(std::move(cache), file);
    if (mode == "mapped" || mode == "mapped-low-memory") return RunMapped(mode == "mapped-low-memory", std::move(cache), file, context, properties);
    if (mode == "read-retry") {
        {
            PipelineCache writer(context, properties);
            Grow(writer.Handle(), 40960);
            writer.SaveNow();
        }
        const auto before = Read(file);
        Check(before.size() == 24 + 40960, "the second writer did not update the cache file");
        Grow(cache->Handle(), 65536);
        std::error_code error;
        const auto native = ShaderRecompiler::NativeCachePath_nid_no_patch(file, error);
        Check(!error, "could not resolve the test cache path");
        struct TailLock {
            HANDLE handle = INVALID_HANDLE_VALUE;
            OVERLAPPED region{};
            void Release() {
                if (handle == INVALID_HANDLE_VALUE) return;
                Check(UnlockFileEx(handle, 0, 1, 0, &region) != 0, "could not unlock the cache body");
                CloseHandle(handle);
                handle = INVALID_HANDLE_VALUE;
            }
            ~TailLock() { Release(); }
        } locked;
        locked.handle = CreateFileW(native.c_str(), GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        Check(locked.handle != INVALID_HANDLE_VALUE, "could not open the cache body lock handle");
        locked.region.Offset = 16384;
        Check(LockFileEx(locked.handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &locked.region) != 0,
            "could not lock the cache body");
        {
            std::ifstream header(file, std::ios::binary);
            std::array<char, 24> bytes{};
            Check(static_cast<bool>(header.read(bytes.data(), bytes.size())), "the body lock unexpectedly blocked the header");
        }
        std::vector<std::byte> unreadable;
        Check(!ShaderRecompiler::ReadWholeFile(file, unreadable), "the body lock did not block a complete cache read");
        cache->SaveNow();
        locked.Release();
        Check(Read(file) == before, "a failed cache read overwrote the other writer's file");
        cache->SaveNow();
        Check(Read(file).size() == 24 + 65536, "a transient cache read failure prevented the later save");
        cache.reset();
        Check(caches.empty(), "cache read retry leaked Vulkan objects");
        std::puts("read-retry: kept the unreadable cache file and saved new pipelines after it became readable");
        return 0;
    }
#endif
    {
        PipelineCache writer(context, properties);
        Grow(writer.Handle(), 96);
        writer.SaveNow();
    }
    const auto original = Read(file);
    Check(original.size() == 24 + 96, "the second writer did not update the cache file");
    Grow(cache->Handle());
    const auto created = creations.load();
    queries = 0;
    armed = true;
    if (mode == "destructor") cache.reset();
    else if (mode == "worker") {
        {
            auto use = cache->Synchronization().LockForPipelineUse();
            std::thread busy([&] { cache->SaveUnlessBusy(); });
            busy.join();
            Check(faults == 0, "a busy save reached the allocation failure before retrying");
        }
        std::unique_lock lock(mutex);
        Check(changed.wait_for(lock, 5s, [] { return faults == 1 && caches.size() == 1; }), "background retry did not encounter the allocation failure and release its temporary cache");
    } else if (mode == "busy") cache->SaveUnlessBusy();
    else cache->SaveNow();
    Check(faults == 1 && !armed, "the snapshot allocation was not exercised");
    Check(creations == created + 1, "the failed snapshot did not merge the other writer's file");
    Check(Read(file) == original, "a failed snapshot replaced the previous cache file");
    {
        std::unique_lock lock(mutex);
        Check(caches.size() == (cache ? 1u : 0u), "failed snapshot leaked its temporary merged cache");
    }
    if (!cache) {
        cache = std::make_unique<PipelineCache>(context, properties);
        Grow(cache->Handle());
    }
    cache->SaveNow();
    Check(Read(file).size() == 24 + 128 && Read(file) != original, "a failed snapshot prevented a later successful save");
    cache.reset();
    Check(caches.empty(), "pipeline cache allocation test leaked Vulkan objects");
    std::printf("%.*s: allocation failure kept the old file, released temporary caches and allowed a retry\n", static_cast<int>(mode.size()), mode.data());
}
