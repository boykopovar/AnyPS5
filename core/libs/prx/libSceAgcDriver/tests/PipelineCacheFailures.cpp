#include "prx/libSceAgcDriver/Graphics/include/PipelineCache.hpp"
#include "prx/libSceAgcDriver/Graphics/src/MappedCacheFile.hpp"
#include "AllocationFailure.hpp"
#include "ShaderCacheDirectory.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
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
std::atomic<unsigned> queries{0};
std::atomic<unsigned> faults{0};
std::atomic<unsigned> creations{0};
std::size_t initialBytes = 64;
std::atomic<bool> growArmed{false};
unsigned growQueries = 0;
bool growQueried = false;
bool grown = false;
bool incomplete = false;
std::size_t growTo = 0;
std::size_t incompleteBytes = 0;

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

VKAPI_ATTR VkResult VKAPI_CALL Data(VkDevice, VkPipelineCache cache, std::size_t* size, void* output) {
    std::unique_lock lock(mutex);
    const auto& bytes = caches.at(cache);
    if (output != nullptr && *size < bytes.size()) {
        Check(growArmed, "cache snapshot buffer is too small");
        if (incompleteBytes != 0) *size = incompleteBytes;
        std::memcpy(output, bytes.data(), *size);
        incomplete = true;
        return VK_INCOMPLETE;
    }
    if (output != nullptr) std::memcpy(output, bytes.data(), bytes.size());
    *size = bytes.size();
    if (output == nullptr && armed && ++queries == 2) {
        armed = false;
        ++faults;
        changed.notify_all();
        AgcDriver::Tests::SetAllocationFailureCountdown(0);
    }
    if (output == nullptr && growArmed && ++growQueries == 2) {
        growQueried = true;
        changed.notify_all();
        Check(changed.wait_for(lock, 10s, [] { return grown; }), "the pipeline creation did not grow the cache between the size query and the copy");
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

void Grow(VkPipelineCache cache, std::size_t bytes = 128) {
    std::lock_guard lock(mutex);
    caches.at(cache).resize(bytes, std::byte{9});
}

void Mark(VkPipelineCache cache, std::size_t index, std::byte value) {
    std::lock_guard lock(mutex);
    caches.at(cache).at(index) = value;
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
    std::uint64_t opened = 0;
    std::uint64_t churned = 0;
    for (int round = 0; round < 4; ++round) {
        auto shared = MappedCacheFile::Create(root / "shared", bytes, std::size_t{64} << 10u, {});
        Check(shared != nullptr, "the shared mapped file could not be created");
        std::atomic<bool> done{false};
        std::thread churn([&] {
            while (!done.load()) {
                auto small = MappedCacheFile::Create(root / "churn", 2 * PageBytes, PageBytes, {});
                Check(small != nullptr, "a mapped file could not be created while others were being written");
                std::memset(small->Data(), 0x11, 2 * PageBytes);
                Check(small->WindowsOpened() == 1 && small->Commit(2 * PageBytes), "a mapped file could not be committed while others were being written");
                ++churned;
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
        Check(shared->WindowsOpened() >= 1 && shared->WindowsOpened() <= 127, "the shared file was not opened a window at a time");
        opened += shared->WindowsOpened();
        Check(shared->Commit(bytes), "the shared file was not committed");
        std::vector<std::byte> saved;
        Check(ShaderRecompiler::ReadWholeFile(root / "shared", saved) && saved.size() == bytes, "the shared file has another size than was written");
        bool same = true;
        for (std::size_t page = 0; same && page < pages; ++page) same = saved[page * PageBytes] == static_cast<std::byte>((page * 7u + 1u) & 0xffu) && saved[page * PageBytes + PageBytes - 1] == saved[page * PageBytes];
        Check(same, "the shared file does not hold what its four writers wrote");
    }
    std::printf("mapped-stress: four writers opened %llu windows of one file while %llu other mapped files were created and committed\n", static_cast<unsigned long long>(opened), static_cast<unsigned long long>(churned));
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

void SetEnvironment(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

std::atomic<std::chrono::steady_clock::rep> busyTicks{0};

std::chrono::steady_clock::time_point BusyNow() {
    return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(busyTicks.load()));
}

template <typename TCondition>
bool WaitFor(TCondition condition, std::chrono::milliseconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

class PipelineCreation {
public:
    explicit PipelineCreation(PipelineCache& cache) : thread([this, &cache] { run(cache); }) {
        std::unique_lock lock(mutex);
        changed.wait(lock, [this] { return holding; });
    }
    ~PipelineCreation() { Release(); }
    PipelineCreation(const PipelineCreation&) = delete;
    PipelineCreation& operator=(const PipelineCreation&) = delete;

    void Release() {
        if (!thread.joinable()) return;
        {
            std::lock_guard lock(mutex);
            release = true;
        }
        changed.notify_all();
        thread.join();
    }

private:
    void run(PipelineCache& cache) {
        auto use = cache.Synchronization().LockForPipelineUse();
        std::unique_lock lock(mutex);
        holding = true;
        changed.notify_all();
        while (!release) {
            changed.wait(lock, [this] { return release || (growQueried && !grown); });
            if (growQueried && !grown) {
                caches.at(cache.Handle()).resize(growTo, std::byte{7});
                grown = true;
                changed.notify_all();
            }
        }
    }

    bool holding = false;
    bool release = false;
    std::thread thread;
};

bool SameBytes(std::span<const char> file, std::span<const std::byte> cache) {
    return file.size() == cache.size() && std::memcmp(file.data(), cache.data(), file.size()) == 0;
}

int RunBusyBounded(const std::filesystem::path& root, const Context& context, const VkPhysicalDeviceProperties& properties) {
    Check(PipelineCache::SaveBusySeconds(13, nullptr) == 60 && PipelineCache::SaveBusySeconds(13, "") == 60 && PipelineCache::SaveBusySeconds(13, "soon") == 60 && PipelineCache::SaveBusySeconds(13, "0") == 0 && PipelineCache::SaveBusySeconds(0x8086, nullptr) == 0 && PipelineCache::SaveBusySeconds(0x8086, "5") == 5, "busy-bounded: the bound was not 60 s by default, 0 by default on Intel, or the whole number set");
    SetEnvironment("APS5_PIPELINE_CACHE_SAVE_BUSY_SECONDS", "3");
    std::filesystem::path file;
    {
        PipelineCache cache(context, properties);
        cache.SaveNow();
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) if (entry.path().extension() == ".bin") file = entry.path();
        Check(!file.empty() && Read(file).size() == 24 + 64, "busy-bounded: the first save did not write the new cache");
        {
            PipelineCache writer(context, properties);
            Grow(writer.Handle(), 96);
            Mark(writer.Handle(), 40, std::byte{0xb1});
            writer.SaveNow();
        }
        Check(Read(file).size() == 24 + 96, "busy-bounded: the second writer did not update the cache file");
        PipelineCreation creation(cache);
        Grow(cache.Handle(), 128);
        const auto skipped = PipelineCache::BusySkippedSaves();
        const auto alongside = PipelineCache::AlongsideSaves();
        const auto before = creations.load();
        const auto firstSkip = std::chrono::steady_clock::now();
        cache.SaveUnlessBusy();
        Check(PipelineCache::BusySkippedSaves() > skipped && PipelineCache::AlongsideSaves() == alongside && Read(file).size() == 24 + 96, "busy-bounded: a save did not skip while pipeline use was locked");
        std::this_thread::sleep_until(firstSkip + 2500ms);
        const auto inside = PipelineCache::AlongsideSaves();
        Check(inside == alongside || std::chrono::steady_clock::now() >= firstSkip + 3s, "busy-bounded: a save was taken alongside pipeline creation inside the bound");
        Check(WaitFor([&] { return PipelineCache::AlongsideSaves() == alongside + 1; }, 5s), "busy-bounded: no save completed while pipeline use stayed locked past the bound");
        Check(!cache.Synchronization().TryLockForSnapshot().owns_lock(), "busy-bounded: pipeline use was released early");
        const auto merged = Read(file);
        Check(merged.size() == 24 + 128 && merged[24 + 40] == static_cast<char>(0xb1) && creations == before + 1, "busy-bounded: the save taken alongside pipeline creation did not merge the other writer's file into the cache it wrote");
        Grow(cache.Handle(), 160);
        cache.SaveUnlessBusy();
        Check(Read(file).size() == 24 + 128 && PipelineCache::AlongsideSaves() == alongside + 1, "busy-bounded: a save right after a written one did not skip while pipeline use was locked");
        creation.Release();
        cache.SaveUnlessBusy();
        Check(Read(file).size() == 24 + 160 && PipelineCache::AlongsideSaves() == alongside + 1, "busy-bounded: the save after pipeline use was released did not write the cache");
    }
    {
        PipelineCache cache(context, properties);
        PipelineCreation creation(cache);
        Grow(cache.Handle(), 192);
        {
            std::lock_guard lock(mutex);
            growTo = 256;
            growQueries = 0;
            growArmed = true;
        }
        const auto alongside = PipelineCache::AlongsideSaves();
        cache.SaveUnlessBusy();
        Check(Read(file).size() == 24 + 160 && PipelineCache::AlongsideSaves() == alongside, "busy-bounded: a save of a cache loaded from its file did not skip while pipeline use was locked");
        Check(WaitFor([&] { return PipelineCache::AlongsideSaves() == alongside + 1; }, 5s), "busy-bounded: no save of a cache loaded from its file completed alongside pipeline creation past the bound");
        std::vector<std::byte> live;
        {
            std::lock_guard lock(mutex);
            Check(grown && incomplete, "busy-bounded: the cache did not grow between the size query and the copy of the save");
            growArmed = false;
            live = caches.at(cache.Handle());
        }
        Check(live.size() == 256, "busy-bounded: the pipeline creation did not grow the cache");
        const auto saved = Read(file);
        Check(saved.size() == 24 + 192 && SameBytes(std::span(saved).subspan(24), std::span(live).first(192)), "busy-bounded: a cache that grew between the size query and the copy was not saved as the part the driver returned");
        {
            PipelineCache loaded(context, properties);
            std::lock_guard lock(mutex);
            Check(SameBytes(std::span(saved).subspan(24), caches.at(loaded.Handle())), "busy-bounded: the cache saved from VK_INCOMPLETE did not load");
        }
        creation.Release();
        cache.SaveUnlessBusy();
        Check(Read(file).size() == 24 + 256 && PipelineCache::AlongsideSaves() == alongside + 1, "busy-bounded: the save after pipeline use was released did not write the whole cache");
    }
    PipelineCacheTestAccess::SetBusyClock(&BusyNow);
    {
        PipelineCache cache(context, properties);
        const auto alongside = PipelineCache::AlongsideSaves();
        {
            PipelineCreation creation(cache);
            const auto skipped = PipelineCache::BusySkippedSaves();
            cache.SaveUnlessBusy();
            Check(PipelineCache::BusySkippedSaves() > skipped, "busy-bounded: a save of an unchanged cache did not skip while pipeline use was locked");
        }
        cache.SaveUnlessBusy();
        Check(Read(file).size() == 24 + 256 && PipelineCache::AlongsideSaves() == alongside, "busy-bounded: a save that found nothing new wrote the file");
        busyTicks += std::chrono::duration_cast<std::chrono::steady_clock::duration>(3500ms).count();
        PipelineCreation creation(cache);
        Grow(cache.Handle(), 288);
        const auto skipped = PipelineCache::BusySkippedSaves();
        cache.SaveUnlessBusy();
        Check(WaitFor([&] { return PipelineCache::BusySkippedSaves() > skipped + 5; }, 5s) && PipelineCache::AlongsideSaves() == alongside && Read(file).size() == 24 + 256, "busy-bounded: a save that found nothing new did not start the bound again");
        busyTicks += std::chrono::duration_cast<std::chrono::steady_clock::duration>(3s).count();
        Check(WaitFor([&] { return PipelineCache::AlongsideSaves() == alongside + 1; }, 5s) && Read(file).size() == 24 + 288, "busy-bounded: no save completed alongside pipeline creation once the restarted bound had passed");
        creation.Release();
        cache.SaveUnlessBusy();
        Check(Read(file).size() == 24 + 288 && PipelineCache::AlongsideSaves() == alongside + 1, "busy-bounded: the save after the restarted bound and released pipeline use changed the cache file");
    }
    {
        PipelineCache cache(context, properties);
        PipelineCreation creation(cache);
        Grow(cache.Handle(), 304);
        {
            std::lock_guard lock(mutex);
            growTo = 336;
            growQueries = 0;
            growQueried = false;
            grown = false;
            incomplete = false;
            incompleteBytes = 272;
            growArmed = true;
        }
        const auto alongside = PipelineCache::AlongsideSaves();
        const auto skipped = PipelineCache::BusySkippedSaves();
        cache.SaveUnlessBusy();
        Check(PipelineCache::BusySkippedSaves() > skipped && Read(file).size() == 24 + 288, "busy-bounded: a save of a cache that holds its file did not skip while pipeline use was locked");
        busyTicks += std::chrono::duration_cast<std::chrono::steady_clock::duration>(3s).count();
        Check(WaitFor([&] {
            std::lock_guard lock(mutex);
            return grown && incomplete;
        }, 5s), "busy-bounded: the save past the bound did not copy a cache that grew after the size query");
        creation.Release();
        {
            std::lock_guard lock(mutex);
            growArmed = false;
            incompleteBytes = 0;
        }
        Grow(cache.Handle(), 304);
        cache.SaveNow();
        Check(Read(file).size() == 24 + 304 && PipelineCache::AlongsideSaves() == alongside, "busy-bounded: after a copy returned with VK_INCOMPLETE that was smaller than the file was kept, a save of a cache of the size before that copy did not write it");
    }
    PipelineCacheTestAccess::SetBusyClock(nullptr);
    SetEnvironment("APS5_PIPELINE_CACHE_SAVE_BUSY_SECONDS", "0");
    {
        PipelineCache cache(context, properties);
        PipelineCreation creation(cache);
        Grow(cache.Handle(), 320);
        const auto skipped = PipelineCache::BusySkippedSaves();
        const auto alongside = PipelineCache::AlongsideSaves();
        cache.SaveUnlessBusy();
        std::this_thread::sleep_for(3500ms);
        Check(WaitFor([&] { return PipelineCache::BusySkippedSaves() > skipped + 5; }, 5s) && PipelineCache::AlongsideSaves() == alongside && Read(file).size() == 24 + 304, "busy-bounded: with the bound off a save went ahead while pipeline use was locked");
        creation.Release();
        cache.SaveUnlessBusy();
        Check(Read(file).size() == 24 + 320, "busy-bounded: with the bound off the save after pipeline use was released did not write the cache");
    }
    SetEnvironment("APS5_PIPELINE_CACHE_SAVE_BUSY_SECONDS", "18446744073709551615");
    {
        PipelineCache cache(context, properties);
        PipelineCreation creation(cache);
        Grow(cache.Handle(), 352);
        const auto skipped = PipelineCache::BusySkippedSaves();
        const auto alongside = PipelineCache::AlongsideSaves();
        cache.SaveUnlessBusy();
        std::this_thread::sleep_for(1500ms);
        Check(WaitFor([&] { return PipelineCache::BusySkippedSaves() > skipped + 5; }, 5s) && PipelineCache::AlongsideSaves() == alongside && Read(file).size() == 24 + 320, "busy-bounded: with the largest bound a save went ahead while pipeline use was locked");
        creation.Release();
        cache.SaveUnlessBusy();
        Check(Read(file).size() == 24 + 352, "busy-bounded: with the largest bound the save after pipeline use was released did not write the cache");
    }
    Check(caches.empty(), "busy-bounded: leaked Vulkan objects");
    std::puts("busy-bounded: 60 s by default and 0 on Intel; a cache skipped inside the bound, merged another writer's file alongside locked pipeline use past it and skipped again after; a cache loaded from its file saved alongside past the bound the part returned when it grew between the size query and the copy; a save that found nothing new started the bound again, and a save went alongside once the restarted bound had passed (on a test clock); a copy returned with VK_INCOMPLETE that was smaller than the file kept the file and did not stop a later save of the cache's earlier size; with the bound off or at the largest value saves kept skipping");
    return 0;
}

}

int main(int argc, char** argv) {
    Check(argc == 2, "expected startup, now, busy, busy-bounded, destructor, worker, interval-on, interval-off, read-retry, first-save, external-merge, mapped, mapped-low-memory, mapped-sweep-retry, mapped-default, mapped-no-slot, mapped-no-protection, mapped-no-helper, mapped-working-set, mapped-stress, mapped-starved, put-off or setting");
    const std::string_view mode(argv[1]);
    Check(mode == "startup" || mode == "now" || mode == "busy" || mode == "busy-bounded" || mode == "destructor" || mode == "worker" || mode == "interval-on" || mode == "interval-off" || mode == "read-retry" || mode == "first-save" || mode == "external-merge" || mode == "mapped" || mode == "mapped-low-memory" || mode == "mapped-sweep-retry" || mode == "mapped-default" || mode == "mapped-no-slot" || mode == "mapped-no-protection" || mode == "mapped-no-helper" || mode == "mapped-working-set" || mode == "mapped-stress" || mode == "mapped-starved" || mode == "put-off" || mode == "setting", "unknown mode");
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
    if (mode == "read-retry" || mode.starts_with("mapped")) return 77;
#endif
    const auto root = std::filesystem::temp_directory_path() / ("aps5-cache-allocation-" + std::to_string(std::random_device{}()));
    Check(std::filesystem::create_directory(root), "test cache directory already exists");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code error; std::filesystem::remove_all(path, error); }
    } cleanup{root};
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
    if (mode == "busy-bounded") return RunBusyBounded(root, context, properties);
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
    if (mode == "read-retry") initialBytes = 32768;
    if (mode == "interval-on" || mode == "interval-off") {
        const bool intervalOn = mode == "interval-on";
        Check(PipelineCacheTestAccess::SaveInterval() == (intervalOn ? 1s : 0s), "the saver did not select the configured interval");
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
    auto cache = std::make_unique<PipelineCache>(context, properties);
    cache->SaveNow();
    std::filesystem::path file;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) if (entry.path().extension() == ".bin") file = entry.path();
    Check(!file.empty(), "initial save created no cache file");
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
        Mark(cache->Handle(), 48, std::byte{0xa1});
        auto before = creations.load();
        cache->SaveNow();
        Check(creations == before + 1 && Read(file) == external, "a smaller cache did not merge and keep the other writer's file");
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
