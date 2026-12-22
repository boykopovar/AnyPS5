#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include "prx/libSceAgcDriver/Graphics/src/MappedCacheFile.hpp"
#include "AllocationFailure.hpp"
#include "ShaderCacheDirectory.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <psapi.h>
#endif

using namespace AgcDriver::Graphics;
using namespace std::chrono_literals;

namespace AgcDriver::Graphics {

std::uint64_t& DeviceProcLookups() {
    thread_local std::uint64_t count = 0;
    return count;
}

}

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
std::atomic<unsigned> queries{0};
std::atomic<unsigned> sizeQueries{0};
std::atomic<unsigned> snapshots{0};
std::atomic<unsigned> faults{0};
std::atomic<unsigned> creations{0};
std::atomic<unsigned> fills{0};
std::atomic<bool> truncateData{false};
std::size_t initialBytes = 64;
unsigned incompleteSnapshots = 0;
std::size_t incompleteGrowth = 0;
std::function<void()> beforeFill;
constexpr std::size_t TruncatedHeaderBytes = 20;

std::vector<std::byte> Payload() {
    std::vector<std::byte> bytes(initialBytes);
    const std::array<std::uint32_t, 4> header{32, VK_PIPELINE_CACHE_HEADER_VERSION_ONE, 13, 42};
    std::memcpy(bytes.data(), header.data(), sizeof(header));
    return bytes;
}

VKAPI_ATTR VkResult VKAPI_CALL Create(VkDevice, const VkPipelineCacheCreateInfo* info, const VkAllocationCallbacks*, VkPipelineCache* output) {
    std::lock_guard lock(mutex);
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
    auto& bytes = caches.at(cache);
    const auto returned = output != nullptr && truncateData ? std::min(bytes.size(), TruncatedHeaderBytes) : bytes.size();
    if (output != nullptr) {
        ++snapshots;
        Check(*size >= bytes.size(), "cache snapshot buffer is too small");
        std::memcpy(output, bytes.data(), returned);
        ++fills;
        if (incompleteSnapshots != 0) {
            --incompleteSnapshots;
            *size = returned;
            bytes.resize(bytes.size() + incompleteGrowth);
            return VK_INCOMPLETE;
        }
    } else {
        ++sizeQueries;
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
    if (output != nullptr && beforeFill) beforeFill();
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

int RunStarved(std::unique_ptr<PipelineCache> cache, const std::filesystem::path& file) {
    std::size_t large = (std::size_t{70} << 20u) + 12345u;
    const auto small = Read(file);
    FillLarge(cache->Handle(), large);
    Check(FreeMebibytes() > 256, "the host has too little free memory for this test");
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
    cache.reset();
    Check(HoldsLarge(file, large), "the teardown save does not hold the cache's bytes");
    std::puts("mapped-starved: saves under the reserve were put off, the next one was written, and the count started again");
    return 0;
}

int RunMapped(bool lowMemory, std::unique_ptr<PipelineCache> cache, const std::filesystem::path& file, const Context& context, const VkPhysicalDeviceProperties& properties) {
    const std::size_t large = (std::size_t{70} << 20u) + 12345u;
    const auto small = Read(file);
    FillLarge(cache->Handle(), large);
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

}

int main(int argc, char** argv) {
    const bool concurrentSave = argc == 3 && std::string_view(argv[1]) == "first-save";
    Check(argc == 2 || concurrentSave, "expected a cache test mode, with an optional writer role for first-save");
    const std::string_view writer = concurrentSave ? argv[2] : "";
    if (concurrentSave) Check(writer == "first" || writer == "second", "expected first or second cache writer");
    const std::string_view mode(argv[1]);
    Check(mode == "startup" || mode == "now" || mode == "busy" || mode == "destructor" || mode == "worker" || mode == "interval-on" || mode == "interval-off" || mode == "interval-size" || mode == "interval-bytes" || mode == "read-retry" || mode == "same-size" || mode == "incomplete" || mode == "incomplete-bytes" || mode == "overlapping-bytes" || mode == "incomplete-put-off" || mode == "periodic" || mode == "first-save" || mode == "external-merge" || mode == "unloadable-data" || mode == "mapped" || mode == "mapped-low-memory" || mode == "mapped-sweep-retry" || mode == "mapped-default" || mode == "mapped-no-slot" || mode == "mapped-no-protection" || mode == "mapped-no-helper" || mode == "mapped-working-set" || mode == "mapped-stress" || mode == "mapped-starved" || mode == "put-off" || mode == "setting", "unknown mode");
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
    if (mode == "read-retry" || mode == "incomplete-put-off" || mode.starts_with("mapped")) return 77;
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
    properties.vendorID = 13;
    properties.deviceID = 42;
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
            cache.SaveUnlessBusy();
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
    if (mode == "incomplete-bytes") {
        {
            PipelineCache cache(context, properties);
            incompleteGrowth = 32;
            for (const unsigned incomplete : {1u, 2u, 3u}) {
                Grow(cache.Handle(), 64);
                incompleteSnapshots = incomplete;
                cache.SaveNow();
                Check(PipelineCacheTestAccess::LastSaveBytes(cache) == (incomplete == 1 ? 160u : 288u), "growing incomplete retries did not charge every copy");
            }
            incompleteGrowth = 0;
            incompleteSnapshots = 0;
        }
        Check(caches.empty(), "the incomplete save size test leaked Vulkan objects");
        std::puts("incomplete-bytes: completed and exhausted retries charge all the bytes copied");
        return 0;
    }
    if (mode == "overlapping-bytes") {
        context.deviceProc = ResolveConcurrent;
        {
            PipelineCache cache(context, properties);
            std::thread second;
            std::uint64_t firstBytes = 0;
            beforeFill = [&] {
                if (fills == 2) firstBytes = PipelineCacheTestAccess::LastSaveBytes(cache);
                if (fills != 1) return;
                Check(PipelineCacheTestAccess::LastSaveBytes(cache) == 64, "an incomplete copy was not charged before the retry");
                second = std::thread([&] { cache.SaveNow(); });
                const auto deadline = std::chrono::steady_clock::now() + 10s;
                while (PipelineCacheTestAccess::LastSaveBytes(cache) != 0) {
                    Check(std::chrono::steady_clock::now() < deadline, "timed out waiting for the overlapping save to start");
                    std::this_thread::yield();
                }
            };
            incompleteSnapshots = 1;
            cache.SaveNow();
            second.join();
            beforeFill = nullptr;
            Check(fills == 3, "the overlapping saves did not make three copies");
            Check(PipelineCacheTestAccess::LastSaveBytes(cache) == 64, "a save added its copy to the bytes of the save it overlapped");
            Check(firstBytes == 128, "an overlapping save dropped a copy of the save in progress");
        }
        Check(caches.empty(), "the overlapping save size test leaked Vulkan objects");
        std::puts("overlapping-bytes: each of two overlapping saves records only its own copies");
        return 0;
    }
    if (mode == "unloadable-data") {
        const auto saved = [&] {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) if (entry.path().extension() == ".bin") return true;
            return false;
        };
        truncateData = true;
        unsigned beforeTeardown = 0;
        {
            PipelineCache cache(context, properties);
            cache.SaveNow();
            Check(!saved(), "a save wrote pipeline cache data shorter than its Vulkan header");
            const auto filled = fills.load();
            cache.SaveNow();
            Check(fills == filled, "a save filled the cache data again although neither the cache nor the file changed since the driver returned too little");
            beforeTeardown = fills.load();
        }
        Check(!saved(), "the teardown save wrote pipeline cache data shorter than its Vulkan header");
        Check(fills == beforeTeardown, "the teardown save filled the cache data again although neither the cache nor the file changed since the driver returned too little");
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
    cache->SaveNow();
    const auto file = SavedCacheFile(root);
    Check(!file.empty(), "initial save created no cache file");
    if (mode == "periodic") {
        const auto before = Read(file);
        cache.reset();
        cache = std::make_unique<PipelineCache>(context, properties);
        sizeQueries = 0;
        snapshots = 0;
        cache->SaveUnlessBusy();
        Check(sizeQueries == 1 && snapshots == 0, "an unchanged reopened periodic save copied the driver cache");
        {
            std::lock_guard lock(mutex);
            caches.at(cache->Handle()).back() = std::byte{17};
        }
        cache->SaveUnlessBusy();
        Check(sizeQueries == 2 && snapshots == 0, "an equal-size periodic save copied the driver cache");
        Check(Read(file) == before, "the periodic save wrote an equal-size content change");
        cache->SaveNow();
        Check(snapshots != 0 && Read(file) != before, "SaveNow did not persist the equal-size change after a periodic save");
        const auto saved = Read(file);
        {
            std::lock_guard lock(mutex);
            caches.at(cache->Handle()).back() = std::byte{18};
        }
        snapshots = 0;
        cache.reset();
        Check(snapshots != 0 && Read(file) != saved, "the final save did not persist an equal-size content change");
        const auto migratedBytes = Read(file);
        const auto legacy = root / "0123456789abcdef" / file.filename();
        std::filesystem::create_directories(legacy.parent_path());
        std::filesystem::rename(file, legacy);
        {
            PipelineCache migrated(context, properties);
            snapshots = 0;
            migrated.SaveUnlessBusy();
            Check(snapshots != 0 && std::filesystem::exists(file), "the first periodic save did not write the imported legacy cache");
            Check(Read(file) == migratedBytes, "the periodic legacy import changed the cache data");
        }
        Check(caches.empty(), "the periodic save test leaked Vulkan objects");
        std::puts("reopened periodic saves query only the size; legacy imports, SaveNow and teardown persist changes");
        return 0;
    }
    if (mode == "same-size" || mode == "incomplete") {
        auto before = Read(file);
        {
            std::lock_guard lock(mutex);
            caches.at(cache->Handle()).back() = std::byte{17};
        }
        if (mode == "incomplete") {
            incompleteSnapshots = 10;
            cache->SaveNow();
            Check(Read(file) == before, "an incomplete snapshot replaced the cache");
            incompleteSnapshots = 0;
        }
        cache->SaveNow();
        Check(Read(file).size() == before.size() && Read(file) != before, "equal-size cache content change was not saved");
        {
            PipelineCache writer(context, properties);
            {
                std::lock_guard lock(mutex);
                caches.at(writer.Handle()).back() = std::byte{18};
            }
            writer.SaveNow();
        }
        before = Read(file);
        cache->SaveNow();
        Check(Read(file).size() == before.size() && Read(file) != before, "equal-size merged cache content change was not saved");
        Check(file.parent_path().filename() == "driver", "driver cache remains tied to the recompiler source version");
        const auto saved = Read(file);
        cache.reset();
        const auto legacy = root / "0123456789abcdef" / file.filename();
        std::filesystem::create_directories(legacy.parent_path());
        std::filesystem::rename(file, legacy);
        {
            PipelineCache migrated(context, properties);
            migrated.SaveNow();
            Check(Read(file) == saved, "a compatible cache from a previous source version was not imported");
        }
        ++properties.driverVersion;
        {
            PipelineCache differentDriver(context, properties);
            std::lock_guard lock(mutex);
            Check(caches.at(differentDriver.Handle()) == Payload(), "a different driver imported incompatible legacy data");
        }
        std::puts("equal-size snapshots and merges persist content changes, incomplete snapshots preserve the file");
        return 0;
    }
    if (mode == "first-save") {
        Grow(cache->Handle());
        const auto before = creations.load();
        cache->SaveNow();
        Check(Read(file).size() == 24 + 128, "the save after the first one did not write the grown cache");
        Check(creations == before, "a cache read back and merged the file its own first save wrote");
        cache.reset();
        Check(caches.empty(), "the first-save test leaked Vulkan objects");
        std::puts("first-save: the save after a cache's first one in a new folder wrote the file without reading it back");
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
        auto before = creations.load();
        cache->SaveNow();
        Check(creations == before + 1 && Read(file) == external, "a smaller cache did not merge and keep the other writer's file");
        Mark(cache->Handle(), 48, std::byte{0xa1});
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
        cache.reset();
        Check(caches.empty(), "the external-merge test leaked Vulkan objects");
        std::puts("external-merge: a cache kept merging the file after another writer changed it, also after settling without a write");
        return 0;
    }
#ifdef _WIN32
    if (mode == "incomplete-put-off") {
        constexpr std::size_t large = std::size_t{64} << 20u;
        const auto small = Read(file);
        Check(FreeMebibytes() > 256, "the host has too little free memory for this test");
        _putenv_s("APS5_PIPELINE_CACHE_MAPPED_SAVE_MB", "off");
        _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "100000000");
        const auto postponedBefore = PipelineCache::PostponedSaves();
        for (std::uint64_t attempt = 0; attempt < PipelineCache::PutOffsBeforeForcedSave; ++attempt) {
            Grow(cache->Handle(), 64);
            incompleteSnapshots = 1;
            incompleteGrowth = large - 64;
            const auto filled = fills.load();
            cache->SaveNow();
            Check(fills == filled + 1 && PipelineCacheTestAccess::LastSaveBytes(*cache) == 64, "a later-attempt refusal lost the earlier copy charge");
            Check(Read(file) == small, "a later-attempt refusal replaced the cache file");
            Check(PipelineCache::PostponedSaves() == postponedBefore + attempt + 1, "a later-attempt refusal did not count exactly one put-off save");
        }
        incompleteSnapshots = 1;
        incompleteGrowth = 32;
        const auto filled = fills.load();
        cache->SaveNow();
        Check(fills == filled + 2, "a save forced after later-attempt refusals lost its retry permission");
        Check(PipelineCacheTestAccess::LastSaveBytes(*cache) == 2 * large + 32, "a forced save did not charge both copies");
        Check(PipelineCache::PostponedSaves() == postponedBefore + PipelineCache::PutOffsBeforeForcedSave, "a forced retry was counted as a put-off save");
        Check(std::filesystem::file_size(file) == 24 + large + 32, "a forced retry did not save the complete cache");
        Grow(cache->Handle(), large + 64);
        cache->SaveNow();
        Check(PipelineCache::PostponedSaves() == postponedBefore + PipelineCache::PutOffsBeforeForcedSave + 1 && PipelineCacheTestAccess::LastSaveBytes(*cache) == 0, "a complete retry did not reset the put-off streak");
        Check(std::filesystem::file_size(file) == 24 + large + 32, "the save after a complete retry was not put off");
        incompleteGrowth = 0;
        _putenv_s("APS5_PIPELINE_CACHE_SAVE_FREE_MB", "0");
        cache.reset();
        Check(caches.empty(), "the incomplete put-off test leaked Vulkan objects");
        std::puts("incomplete-put-off: later refusals keep the streak and forced retries keep their permission");
        return 0;
    }
    if (mode == "mapped-no-slot" || mode == "mapped-no-protection") return RunUnthrottled(mode == "mapped-no-slot", std::move(cache), file, root, context, properties);
    if (mode == "mapped-sweep-retry") {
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
    if (mode == "mapped-starved") return RunStarved(std::move(cache), file);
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
