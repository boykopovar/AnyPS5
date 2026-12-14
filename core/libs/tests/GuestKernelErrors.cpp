#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/DirectoryDescriptor.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {

int APS5_Test_GetEventFlagWaiterCount(KernelEventFlag handle);
}

static constexpr int SCE_OK = 0;
static constexpr std::uint32_t EVF_ATTR_SINGLE = 0x10;
static constexpr std::uint32_t EVF_ATTR_MULTI = 0x20;
static constexpr std::uint32_t EVF_ATTR_SHARED = 0x100;
static constexpr std::uint32_t EVF_WAITMODE_AND = 0x01;
static constexpr std::uint32_t EVF_WAITMODE_OR = 0x02;
static constexpr std::uint32_t EVF_WAITMODE_CLEAR_ALL = 0x10;
static constexpr std::uint32_t EVF_WAITMODE_CLEAR_PAT = 0x20;
static constexpr int MUTEX_TYPE_ERRORCHECK = 1;
static constexpr int MUTEX_TYPE_NORMAL = 3;
static constexpr int PRIO_NONE = 0;
static constexpr int PRIO_INHERIT = 1;
static constexpr int PRIO_PROTECT = 2;
static constexpr int MUTEX_TYPE_ADAPTIVE = 4;
static constexpr int POSIX_EDEADLK = 11;

static void Require(bool value) { if (!value) std::abort(); }

static void WaitForEventFlagWaiters(KernelEventFlag handle, int expected) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (APS5_Test_GetEventFlagWaiterCount(handle) != expected) {
        if (std::chrono::steady_clock::now() >= deadline) Require(false);
        std::this_thread::yield();
    }
}

template <typename TLock>
static void RequireTimesOut(TLock lock) {
    const auto start = std::chrono::steady_clock::now();
    Require(lock(20000) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(15));
}

struct ReaderHold {
    PthreadRwlock* lock;
    std::atomic<bool> held{false};
    std::atomic<bool> release{false};
};

static void* APS5_VABI HoldRead(void* argument) {
    auto& hold = *static_cast<ReaderHold*>(argument);
    Require(scePthreadRwlockRdlock(hold.lock) == SCE_OK);
    hold.held.store(true);
    while (!hold.release.load()) std::this_thread::yield();
    Require(scePthreadRwlockUnlock(hold.lock) == SCE_OK);
    return nullptr;
}

static void CheckTimedRwlockWithReader() {
    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, nullptr) == SCE_OK);
    ReaderHold hold{&rwlock};
    Pthread reader = nullptr;
    Require(scePthreadCreate(&reader, nullptr, HoldRead, &hold, "reader-hold") == SCE_OK);
    while (!hold.held.load()) std::this_thread::yield();
    Require(scePthreadRwlockTimedrdlock(&rwlock, 20000) == SCE_OK);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    RequireTimesOut([&](KernelUseconds usec) { return scePthreadRwlockTimedwrlock(&rwlock, usec); });
    Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_KERNEL_ERROR_EBUSY);
    hold.release.store(true);
    Require(scePthreadJoin(reader, nullptr) == SCE_OK);
    Require(scePthreadRwlockTimedwrlock(&rwlock, 20000) == SCE_OK);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockTimedrdlock(&rwlock, 20000) == SCE_OK);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockDestroy(&rwlock) == SCE_OK);
}

class MutexFaultPages {
public:
    MutexFaultPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * size, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY));
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(memory + size, size, PAGE_NOACCESS, &previous) != 0);
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0);
        size = static_cast<std::size_t>(pageSize);
        memory = static_cast<char*>(mmap(nullptr, 2 * size, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
        Require(mprotect(memory + size, size, PROT_NONE) == 0);
#endif
    }

    ~MutexFaultPages() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, 2 * size);
#endif
    }

    MutexFaultPages(const MutexFaultPages&) = delete;
    MutexFaultPages& operator=(const MutexFaultPages&) = delete;

    void* ReadOnly() const { return memory; }
    void* Unreadable() const { return memory + size; }

private:
    char* memory = nullptr;
    std::size_t size = 0;
};

static void CheckMutexInitDestroyFaults() {
    constexpr int posixEfault = 14;
    MutexFaultPages pages;
    void* const badSlots[] = {reinterpret_cast<void*>(0x10), pages.ReadOnly(), pages.Unreadable()};
    for (void* pointer : badSlots) {
        auto* slot = static_cast<PthreadMutex*>(pointer);
        PthreadMutexattr attr = nullptr;
        Require(pthread_mutex_init_nid_postfix(slot, nullptr) == posixEfault);
        if (pointer != pages.ReadOnly()) Require(pthread_mutex_destroy_nid_postfix(slot) == posixEfault);
        Require(scePthreadMutexDestroy(slot) == SCE_KERNEL_ERROR_EFAULT);
        Require(pthread_mutexattr_init_nid_postfix(&attr) == 0);
        Require(pthread_mutex_init_nid_postfix(slot, &attr) == posixEfault);
        Require(pthread_mutexattr_setkind_np_nid_postfix(&attr, 9) == 0);
        Require(pthread_mutex_init_nid_postfix(slot, &attr) == 22);
        Require(pthread_mutexattr_destroy_nid_postfix(&attr) == 0);
    }
    Require(pthread_mutex_destroy_nid_postfix(static_cast<PthreadMutex*>(pages.ReadOnly())) == 0);

    void* const badAttributes[] = {reinterpret_cast<void*>(0x10), pages.Unreadable()};
    for (void* pointer : badAttributes) {
        PthreadMutex mutex = nullptr;
        Require(pthread_mutex_init_nid_postfix(&mutex, static_cast<const PthreadMutexattr*>(pointer)) == posixEfault);
        Require(mutex == nullptr);
    }

    PthreadMutex mutex = nullptr;
    Require(pthread_mutex_init_nid_postfix(&mutex, nullptr) == 0 && mutex != nullptr);
    Require(pthread_mutex_destroy_nid_postfix(&mutex) == 0);
    PthreadMutex second = nullptr;
    Require(scePthreadMutexInit(&second, nullptr, nullptr) == SCE_OK);
    Require(scePthreadMutexDestroy(&second) == SCE_OK);
}

struct PollConsoleCase {
    std::uint64_t pattern;
    std::uint32_t mode;
    int result;
    std::uint64_t stateAfter;
};

static std::uint64_t PollState(KernelEventFlag ef) {
    std::uint64_t state = 0xa5a5a5a5;
    const int result = sceKernelPollEventFlag(ef, 0xffffffff, EVF_WAITMODE_OR, &state);
    Require(result == SCE_OK || result == SCE_KERNEL_ERROR_EBUSY);
    return state;
}

static void CheckPollEventFlagMatchesConsole() {
    constexpr std::uint64_t INITIAL = 0x5;
    constexpr std::uint64_t UNTOUCHED = 0x5a5a5a5a5a5a5a5a;
    constexpr int OK = SCE_OK;
    constexpr int BUSY = SCE_KERNEL_ERROR_EBUSY;
    constexpr int INVALID = SCE_KERNEL_ERROR_EINVAL;
    constexpr std::uint32_t AND_ALL = EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_ALL;
    constexpr std::uint32_t OR_ALL = EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL;
    constexpr std::uint32_t AND_PAT = EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_PAT;
    constexpr std::uint32_t OR_PAT = EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_PAT;
    constexpr std::uint32_t BOTH_CLEARS = EVF_WAITMODE_CLEAR_ALL | EVF_WAITMODE_CLEAR_PAT;
    const PollConsoleCase cases[] = {
        {0x1, EVF_WAITMODE_AND, OK, 0x5},   {0x1, EVF_WAITMODE_OR, OK, 0x5},   {0x1, AND_ALL, OK, 0x0},
        {0x1, OR_ALL, OK, 0x0},             {0x1, AND_PAT, OK, 0x4},           {0x1, OR_PAT, OK, 0x4},
        {0x1, EVF_WAITMODE_AND | BOTH_CLEARS, INVALID, 0x5}, {0x1, EVF_WAITMODE_OR | BOTH_CLEARS, INVALID, 0x5},
        {0x3, EVF_WAITMODE_AND, BUSY, 0x5}, {0x3, EVF_WAITMODE_OR, OK, 0x5},   {0x3, AND_ALL, BUSY, 0x5},
        {0x3, OR_ALL, OK, 0x0},             {0x3, AND_PAT, BUSY, 0x5},         {0x3, OR_PAT, OK, 0x4},
        {0x3, EVF_WAITMODE_AND | BOTH_CLEARS, INVALID, 0x5}, {0x3, EVF_WAITMODE_OR | BOTH_CLEARS, INVALID, 0x5},
        {0x4, EVF_WAITMODE_AND, OK, 0x5},   {0x4, EVF_WAITMODE_OR, OK, 0x5},   {0x4, AND_ALL, OK, 0x0},
        {0x4, OR_ALL, OK, 0x0},             {0x4, AND_PAT, OK, 0x1},           {0x4, OR_PAT, OK, 0x1},
        {0x4, EVF_WAITMODE_AND | BOTH_CLEARS, INVALID, 0x5}, {0x4, EVF_WAITMODE_OR | BOTH_CLEARS, INVALID, 0x5},
        {0xffffffff, EVF_WAITMODE_OR, OK, 0x5}, {0x80000000, EVF_WAITMODE_OR, BUSY, 0x5},
        {0x0, EVF_WAITMODE_AND, INVALID, 0x5},  {0x1, 0x0, INVALID, 0x5}, {0x1, EVF_WAITMODE_AND | EVF_WAITMODE_OR, INVALID, 0x5},
    };
    for (const PollConsoleCase& entry : cases) {
        KernelEventFlag ef = nullptr;
        Require(sceKernelCreateEventFlag(&ef, "poll_console", EVF_ATTR_MULTI, INITIAL, nullptr) == SCE_OK);
        std::uint64_t result = UNTOUCHED;
        Require(sceKernelPollEventFlag(ef, entry.pattern, entry.mode, &result) == entry.result);
        Require(result == (entry.result == INVALID ? UNTOUCHED : INITIAL));
        Require(PollState(ef) == entry.stateAfter);
        Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    }

    KernelEventFlag deleted = nullptr;
    Require(sceKernelCreateEventFlag(&deleted, "poll_deleted", EVF_ATTR_MULTI, INITIAL, nullptr) == SCE_OK);
    Require(sceKernelDeleteEventFlag(deleted) == SCE_OK);
    std::uint64_t result = UNTOUCHED;
    Require(sceKernelPollEventFlag(deleted, 0x1, EVF_WAITMODE_AND, &result) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelPollEventFlag(nullptr, 0x1, EVF_WAITMODE_AND, &result) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelPollEventFlag(reinterpret_cast<KernelEventFlag>(0x1234), 0x1, EVF_WAITMODE_AND, &result) == SCE_KERNEL_ERROR_ESRCH);
}

static std::array<std::uint8_t, 32> Sha256Digest(const std::uint8_t* data, std::size_t size) {
    static constexpr std::uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    const auto rotr = [](std::uint32_t x, std::uint32_t n) { return (x >> n) | (x << (32u - n)); };
    std::array<std::uint32_t, 8> state{
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
    };
    std::vector<std::uint8_t> padded(data, data + size);
    padded.push_back(0x80u);
    while ((padded.size() % 64u) != 56u) padded.push_back(0u);
    const std::uint64_t bitLength = static_cast<std::uint64_t>(size) * 8u;
    for (int shift = 56; shift >= 0; shift -= 8) {
        padded.push_back(static_cast<std::uint8_t>((bitLength >> shift) & 0xffu));
    }
    for (std::size_t block = 0; block < padded.size(); block += 64u) {
        std::uint32_t w[64]{};
        for (std::size_t i = 0; i < 16u; ++i) {
            const std::size_t p = block + i * 4u;
            w[i] = (static_cast<std::uint32_t>(padded[p]) << 24u) |
                   (static_cast<std::uint32_t>(padded[p + 1u]) << 16u) |
                   (static_cast<std::uint32_t>(padded[p + 2u]) << 8u) |
                   static_cast<std::uint32_t>(padded[p + 3u]);
        }
        for (std::size_t i = 16u; i < 64u; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15u], 7u) ^ rotr(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            const std::uint32_t s1 = rotr(w[i - 2u], 17u) ^ rotr(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }
        std::uint32_t a = state[0];
        std::uint32_t b = state[1];
        std::uint32_t c = state[2];
        std::uint32_t d = state[3];
        std::uint32_t e = state[4];
        std::uint32_t f = state[5];
        std::uint32_t g = state[6];
        std::uint32_t h = state[7];
        for (std::size_t i = 0; i < 64u; ++i) {
            const std::uint32_t S1 = rotr(e, 6u) ^ rotr(e, 11u) ^ rotr(e, 25u);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + S1 + ch + k[i] + w[i];
            const std::uint32_t S0 = rotr(a, 2u) ^ rotr(a, 13u) ^ rotr(a, 22u);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }
    std::array<std::uint8_t, 32> digest{};
    for (std::size_t i = 0; i < 8u; ++i) {
        digest[i * 4u] = static_cast<std::uint8_t>((state[i] >> 24u) & 0xffu);
        digest[i * 4u + 1u] = static_cast<std::uint8_t>((state[i] >> 16u) & 0xffu);
        digest[i * 4u + 2u] = static_cast<std::uint8_t>((state[i] >> 8u) & 0xffu);
        digest[i * 4u + 3u] = static_cast<std::uint8_t>(state[i] & 0xffu);
    }
    return digest;
}

static void WriteMinimalAppArchive(const std::filesystem::path& path) {
    std::vector<std::uint8_t> archive;
    const auto appendBe32 = [&](std::uint32_t value) {
        archive.push_back(static_cast<std::uint8_t>((value >> 24u) & 0xffu));
        archive.push_back(static_cast<std::uint8_t>((value >> 16u) & 0xffu));
        archive.push_back(static_cast<std::uint8_t>((value >> 8u) & 0xffu));
        archive.push_back(static_cast<std::uint8_t>(value & 0xffu));
    };
    const auto appendBe64 = [&](std::uint64_t value) {
        for (int shift = 56; shift >= 0; shift -= 8) {
            archive.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffu));
        }
    };
    constexpr std::uint64_t offsetRecordsOffset = 0u;
    constexpr std::uint64_t offsetRecordsSize = 40u;
    archive.insert(archive.end(), static_cast<std::size_t>(offsetRecordsSize), 0u);

    constexpr std::uint64_t namesOffset = 40u;
    const std::uint8_t nameTable[] = {
        4, 'D', 'a', 't', 'a',
        9, 'E', 'm', 'p', 't', 'y', '.', 't', 'x', 't',
    };
    constexpr std::uint64_t namesSize = sizeof(nameTable);
    archive.insert(archive.end(), nameTable, nameTable + sizeof(nameTable));

    constexpr std::uint64_t fileTreeOffset = namesOffset + namesSize;
    appendBe32(0x7fffffffu);
    appendBe32(1u);
    appendBe32(1u);
    appendBe32(0u);
    appendBe32(0x00000000u);
    appendBe32(2u);
    appendBe32(1u);
    appendBe32(0u);
    appendBe32(0x80000005u);
    appendBe32(0u);
    appendBe32(0u);
    appendBe32(0u);
    constexpr std::uint64_t fileTreeSize = 48u;

    const std::uint64_t metaOffset = fileTreeOffset + fileTreeSize;
    const std::size_t footerStart = archive.size();
    constexpr std::uint64_t footerSize = 144u;
    const std::uint64_t totalSize = metaOffset + footerSize;

    appendBe64(0u);
    appendBe64(0u);
    appendBe64(offsetRecordsOffset);
    appendBe64(offsetRecordsSize);
    appendBe64(namesOffset);
    appendBe64(namesSize);
    appendBe64(fileTreeOffset);
    appendBe64(fileTreeSize);
    appendBe64(metaOffset);
    appendBe64(0u);
    appendBe64(metaOffset);
    appendBe64(0u);
    const std::size_t hashOffset = archive.size();
    archive.insert(archive.end(), 32u, 0u);
    appendBe64(totalSize);
    appendBe32(0x61bf3a01u);
    appendBe32(0x169f52d6u);
    Require(archive.size() - footerStart == footerSize);

    const auto digest = Sha256Digest(archive.data(), archive.size());
    std::memcpy(archive.data() + hashOffset, digest.data(), digest.size());

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    Require(static_cast<bool>(output));
    output.write(reinterpret_cast<const char*>(archive.data()), static_cast<std::streamsize>(archive.size()));
    output.close();
    Require(static_cast<bool>(output));
}

static void CheckArchivedLinkStat() {
    const auto previousCwd = std::filesystem::current_path();
    std::filesystem::path root;
    do {
        root = std::filesystem::temp_directory_path() /
            ("anyps5-kernel-fstatat-zar-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    } while (!std::filesystem::create_directory(root));
    struct Cleanup {
        std::filesystem::path previous;
        std::filesystem::path root;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::current_path(previous, error);
            std::filesystem::remove_all(root, error);
        }
    } cleanup{previousCwd, root};

    Require(std::filesystem::create_directory(root / "app0"));
    WriteMinimalAppArchive(root / "app0.zar");
    std::filesystem::current_path(root);
    std::fprintf(stderr, "[diag] temp=%s cwd=%s archiveBytes=%llu\n", root.string().c_str(),
        std::filesystem::current_path().string().c_str(),
        static_cast<unsigned long long>(std::filesystem::file_size(root / "app0.zar")));
    std::fflush(stderr);

    const int app0Fd = sceKernelOpen("/app0", SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_DIRECTORY, 0);
    std::fprintf(stderr, "[diag] root=%s open=%d errno=%d\n", root.string().c_str(), app0Fd, errno);
    std::fflush(stderr);
    Require(app0Fd >= 0);

    FileStat linkStat{};
    FileStat fullStat{};
    const int linkResult = StatInDirectory_nid_no_patch(app0Fd, "Data/Empty.txt", &linkStat, false);
    const int fullResult = sceKernelStat("/app0/Data/Empty.txt", &fullStat);
    std::fprintf(stderr, "[diag] link=%d full=%d linkMode=%o fullMode=%o linkIno=%llu fullIno=%llu linkDev=%llu fullDev=%llu linkSize=%lld fullSize=%lld\n",
        linkResult, fullResult, static_cast<unsigned>(linkStat.st_mode), static_cast<unsigned>(fullStat.st_mode),
        static_cast<unsigned long long>(linkStat.st_ino), static_cast<unsigned long long>(fullStat.st_ino),
        static_cast<unsigned long long>(linkStat.st_dev), static_cast<unsigned long long>(fullStat.st_dev),
        static_cast<long long>(linkStat.st_size), static_cast<long long>(fullStat.st_size));
    std::fflush(stderr);
    Require(linkResult == 0);
    Require(fullResult == 0);
    Require(linkStat.st_mode == 0100444);
    Require(linkStat.st_mode == fullStat.st_mode);
    Require(linkStat.st_ino == fullStat.st_ino);
    Require(linkStat.st_dev == fullStat.st_dev);
    Require(linkStat.st_size == 0 && fullStat.st_size == 0);

    FileStat dirStat{};
    FileStat dirSlashStat{};
    Require(StatInDirectory_nid_no_patch(app0Fd, "Data", &dirStat, false) == 0);
    Require(dirStat.st_mode == 0040555);
    Require(dirStat.st_blksize == 0x10000u);
    Require(StatInDirectory_nid_no_patch(app0Fd, "Data/", &dirSlashStat, false) == 0);
    Require(dirSlashStat.st_mode == 0040555);

    FileStat dirDotStat{};
    FileStat dotFileStat{};
    Require(StatInDirectory_nid_no_patch(app0Fd, "Data/.", &dirDotStat, false) == 0);
    Require(dirDotStat.st_mode == 0040555);
    Require(StatInDirectory_nid_no_patch(app0Fd, "Data/./Empty.txt", &dotFileStat, false) == 0);
    Require(dotFileStat.st_mode == 0100444);

    FileStat badStat{};
    Require(StatInDirectory_nid_no_patch(app0Fd, "Data/Empty.txt/", &badStat, false) == SCE_KERNEL_ERROR_ENOTDIR);
    Require(StatInDirectory_nid_no_patch(app0Fd, "Data/Empty.txt/.", &badStat, false) == SCE_KERNEL_ERROR_ENOTDIR);
    Require(StatInDirectory_nid_no_patch(app0Fd, "Data/Empty.txt/../Empty.txt", &badStat, false) == SCE_KERNEL_ERROR_ENOTDIR);
    Require(StatInDirectory_nid_no_patch(app0Fd, "Data/Missing.txt", &badStat, false) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelClose(app0Fd) == 0);
}

int main() {
    CheckPollEventFlagMatchesConsole();
    CheckMutexInitDestroyFaults();
    CheckTimedRwlockWithReader();
    constexpr int maximum = std::numeric_limits<int>::max();
    KernelSema semaphore = nullptr;
    Require(sceKernelCreateSema(&semaphore, "overflow", 1, maximum - 1, maximum, nullptr) == SCE_OK);
    Require(sceKernelSignalSema(semaphore, 2) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelSignalSema(semaphore, maximum) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollSema(semaphore, maximum - 1) == SCE_OK);
    Require(sceKernelSignalSema(semaphore, maximum) == SCE_OK);
    Require(sceKernelSignalSema(semaphore, 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollSema(semaphore, maximum) == SCE_OK);
    Require(sceKernelDeleteSema(semaphore) == SCE_OK);
    Require(sceKernelCreateSema(&semaphore, "limit", 1, 1, 3, nullptr) == SCE_OK);
    Require(sceKernelSignalSema(semaphore, 3) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelSignalSema(semaphore, 2) == SCE_OK);
    Require(sceKernelSignalSema(semaphore, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollSema(semaphore, 3) == SCE_OK);
    Require(sceKernelSignalSema(semaphore, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollSema(semaphore, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelDeleteSema(semaphore) == SCE_OK);

    KernelEqueue eq = 0;
    Require(sceKernelCreateEqueue(&eq, "errors") == SCE_OK);
    KernelEvent event{};
    int count = -1;
    const KernelUseconds timeout = 1000;
    Require(sceKernelWaitEqueue(eq, &event, 1, &count, &timeout) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(count == 0);
    Require(sceKernelWaitEqueue(eq, nullptr, 1, &count, &timeout) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelWaitEqueue(eq, &event, 0, &count, &timeout) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelWaitEqueue(eq, &event, -1, &count, &timeout) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelDeleteUserEvent(eq, 7) == SCE_KERNEL_ERROR_ENOENT);
    Require(sceKernelDeleteEqueue(eq) == SCE_OK);
    Require(sceKernelDeleteEqueue(eq) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelWaitEqueue(eq, &event, 1, &count, &timeout) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelWaitEqueue(0, &event, 1, &count, &timeout) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelWaitEqueue(1, &event, 1, &count, &timeout) == SCE_KERNEL_ERROR_EBADF);
    Require(sceKernelCreateEqueue(nullptr, "errors") == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCreateEqueue(&eq, nullptr) == SCE_KERNEL_ERROR_EINVAL);

    PthreadMutexattr attr = nullptr;
    Require(scePthreadMutexattrInit(&attr) == SCE_OK);
    Require(scePthreadMutexattrSettype(&attr, MUTEX_TYPE_ERRORCHECK) == SCE_OK);
    Require(scePthreadMutexattrSettype(&attr, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexattrSettype(&attr, 5) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexattrSetprotocol(&attr, PRIO_NONE) == SCE_OK);
    Require(scePthreadMutexattrSetprotocol(&attr, PRIO_INHERIT) == SCE_OK);
    Require(scePthreadMutexattrSetprotocol(&attr, PRIO_PROTECT) == SCE_OK);
    PthreadMutex mutex = nullptr;
    Require(scePthreadMutexInit(&mutex, &attr, nullptr) == SCE_OK);
    Require(scePthreadMutexattrDestroy(&attr) == SCE_OK);
    Require(scePthreadMutexLock(&mutex) == SCE_OK);
    Require(scePthreadMutexLock(&mutex) == SCE_KERNEL_ERROR_EDEADLK);
    RequireTimesOut([&](KernelUseconds usec) { return scePthreadMutexTimedlock(&mutex, usec); });
    Require(scePthreadMutexDestroy(&mutex) == SCE_KERNEL_ERROR_EBUSY);
    Require(scePthreadMutexUnlock(&mutex) == SCE_OK);
    Require(scePthreadMutexDestroy(&mutex) == SCE_OK);

    Require(scePthreadMutexattrInit(&attr) == SCE_OK);
    Require(scePthreadMutexattrSettype(&attr, MUTEX_TYPE_ADAPTIVE) == SCE_OK);
    PthreadMutex adaptive = nullptr;
    Require(scePthreadMutexInit(&adaptive, &attr, nullptr) == SCE_OK);
    Require(scePthreadMutexattrDestroy(&attr) == SCE_OK);
    Require(scePthreadMutexLock(&adaptive) == SCE_OK);
    Require(scePthreadMutexLock(&adaptive) == SCE_KERNEL_ERROR_EDEADLK);
    RequireTimesOut([&](KernelUseconds usec) { return scePthreadMutexTimedlock(&adaptive, usec); });
    Require(scePthreadMutexUnlock(&adaptive) == SCE_OK);
    Require(scePthreadMutexDestroy(&adaptive) == SCE_OK);

    PthreadMutex timedDefault = nullptr;
    Require(scePthreadMutexInit(&timedDefault, nullptr, nullptr) == SCE_OK);
    Require(scePthreadMutexLock(&timedDefault) == SCE_OK);
    RequireTimesOut([&](KernelUseconds usec) { return scePthreadMutexTimedlock(&timedDefault, usec); });
    Require(scePthreadMutexUnlock(&timedDefault) == SCE_OK);
    Require(scePthreadMutexTimedlock(&timedDefault, 20000) == SCE_OK);
    Require(scePthreadMutexUnlock(&timedDefault) == SCE_OK);
    Require(scePthreadMutexDestroy(&timedDefault) == SCE_OK);

    struct HeldTrylock {
        int type;
        int second;
    };
    for (const HeldTrylock held : {HeldTrylock{MUTEX_TYPE_ERRORCHECK, SCE_KERNEL_ERROR_EBUSY}, HeldTrylock{2, SCE_OK}, HeldTrylock{MUTEX_TYPE_NORMAL, SCE_KERNEL_ERROR_EBUSY}, HeldTrylock{MUTEX_TYPE_ADAPTIVE, SCE_KERNEL_ERROR_EINVAL}}) {
        Require(scePthreadMutexattrInit(&attr) == SCE_OK);
        Require(scePthreadMutexattrSettype(&attr, held.type) == SCE_OK);
        PthreadMutex typed = nullptr;
        Require(scePthreadMutexInit(&typed, &attr, nullptr) == SCE_OK);
        Require(scePthreadMutexattrDestroy(&attr) == SCE_OK);
        Require(scePthreadMutexTrylock(&typed) == SCE_OK);
        Require(scePthreadMutexTrylock(&typed) == held.second);
        if (held.second == SCE_OK) Require(scePthreadMutexUnlock(&typed) == SCE_OK);
        Require(scePthreadMutexUnlock(&typed) == SCE_OK);
        Require(scePthreadMutexDestroy(&typed) == SCE_OK);
    }

    Require(scePthreadMutexattrInit(&attr) == SCE_OK);
    Require(scePthreadMutexattrSettype(&attr, MUTEX_TYPE_NORMAL) == SCE_OK);
    PthreadMutex normal = nullptr;
    Require(scePthreadMutexInit(&normal, &attr, nullptr) == SCE_OK);
    Require(scePthreadMutexattrDestroy(&attr) == SCE_OK);
    Require(scePthreadMutexLock(&normal) == SCE_OK);
    RequireTimesOut([&](KernelUseconds usec) { return scePthreadMutexTimedlock(&normal, usec); });
    Require(scePthreadMutexUnlock(&normal) == SCE_OK);
    Require(scePthreadMutexDestroy(&normal) == SCE_OK);

    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, nullptr) == SCE_OK);
    Require(scePthreadRwlockWrlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockTrywrlock(&rwlock) == SCE_KERNEL_ERROR_EBUSY);
    Require(scePthreadRwlockWrlock(&rwlock) == SCE_KERNEL_ERROR_EDEADLK);
    RequireTimesOut([&](KernelUseconds usec) { return scePthreadRwlockTimedrdlock(&rwlock, usec); });
    RequireTimesOut([&](KernelUseconds usec) { return scePthreadRwlockTimedwrlock(&rwlock, usec); });
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockTimedwrlock(&rwlock, 20000) == SCE_OK);
    Require(scePthreadRwlockUnlock(&rwlock) == SCE_OK);
    Require(scePthreadRwlockDestroy(&rwlock) == SCE_OK);

    PthreadMutex adaptiveStatic = reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
    Require(scePthreadMutexLock(&adaptiveStatic) == SCE_OK);
    Require(adaptiveStatic != reinterpret_cast<PthreadMutex>(std::uintptr_t{1}));
    Require(scePthreadMutexLock(&adaptiveStatic) == SCE_KERNEL_ERROR_EDEADLK);
    Require(scePthreadMutexTrylock(&adaptiveStatic) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexUnlock(&adaptiveStatic) == SCE_OK);
    Require(scePthreadMutexDestroy(&adaptiveStatic) == SCE_OK);
    adaptiveStatic = reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
    Require(scePthreadMutexTrylock(&adaptiveStatic) == SCE_OK);
    Require(scePthreadMutexTrylock(&adaptiveStatic) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexUnlock(&adaptiveStatic) == SCE_OK);
    Require(scePthreadMutexDestroy(&adaptiveStatic) == SCE_OK);
    adaptiveStatic = reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
    Require(scePthreadMutexDestroy(&adaptiveStatic) == SCE_OK);

    Require(scePthreadMutexattrInit(&attr) == SCE_OK);
    PthreadMutex defaulted = nullptr;
    Require(scePthreadMutexInit(&defaulted, &attr, nullptr) == SCE_OK);
    Require(scePthreadMutexattrDestroy(&attr) == SCE_OK);
    Require(scePthreadMutexLock(&defaulted) == SCE_OK);
    Require(scePthreadMutexLock(&defaulted) == SCE_KERNEL_ERROR_EDEADLK);
    Require(scePthreadMutexUnlock(&defaulted) == SCE_OK);
    Require(scePthreadMutexDestroy(&defaulted) == SCE_OK);

    PthreadMutex unattributed = nullptr;
    Require(scePthreadMutexInit(&unattributed, nullptr, nullptr) == SCE_OK);
    Require(scePthreadMutexLock(&unattributed) == SCE_OK);
    Require(scePthreadMutexLock(&unattributed) == SCE_KERNEL_ERROR_EDEADLK);
    Require(scePthreadMutexUnlock(&unattributed) == SCE_OK);
    Require(scePthreadMutexDestroy(&unattributed) == SCE_OK);

    Require(pthread_mutexattr_init_nid_postfix(&attr) == 0);
    Require(pthread_mutexattr_settype_nid_postfix(&attr, MUTEX_TYPE_ADAPTIVE) == 0);
    PthreadMutex posixAdaptive = nullptr;
    Require(pthread_mutex_init_nid_postfix(&posixAdaptive, &attr) == 0);
    Require(pthread_mutexattr_destroy_nid_postfix(&attr) == 0);
    Require(pthread_mutex_lock_nid_postfix(&posixAdaptive) == 0);
    Require(pthread_mutex_lock_nid_postfix(&posixAdaptive) == POSIX_EDEADLK);
    Require(pthread_mutex_unlock_nid_postfix(&posixAdaptive) == 0);
    Require(pthread_mutex_destroy_nid_postfix(&posixAdaptive) == 0);

    auto staticAdaptive = reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
    Require(pthread_mutex_lock_nid_postfix(&staticAdaptive) == 0);
    Require(pthread_mutex_lock_nid_postfix(&staticAdaptive) == POSIX_EDEADLK);
    Require(pthread_mutex_unlock_nid_postfix(&staticAdaptive) == 0);
    Require(pthread_mutex_destroy_nid_postfix(&staticAdaptive) == 0);

    KernelEventFlag ef = nullptr;
    Require(sceKernelCreateEventFlag(nullptr, "test", EVF_ATTR_MULTI, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCreateEventFlag(&ef, nullptr, EVF_ATTR_MULTI, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    MutexFaultPages eventNamePages;
    const auto* unreadableEventName = static_cast<const char*>(eventNamePages.Unreadable());
    KernelEventFlag invalidNameHandle = nullptr;
    Require(sceKernelCreateEventFlag(&invalidNameHandle, unreadableEventName, EVF_ATTR_SINGLE | EVF_ATTR_MULTI, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL && invalidNameHandle == nullptr);
    Require(sceKernelCreateEventFlag(&invalidNameHandle, unreadableEventName, EVF_ATTR_MULTI, 0, nullptr) == SCE_KERNEL_ERROR_EFAULT && invalidNameHandle == nullptr);
    Require(sceKernelCreateEventFlag(&ef, "test_zero_attr", 0, 0, nullptr) == SCE_OK);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    Require(sceKernelCreateEventFlag(&ef, "test_fifo", 0x01, 0, nullptr) == SCE_OK);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    Require(sceKernelCreateEventFlag(&ef, "test_single_fifo", EVF_ATTR_SINGLE | 0x01u, 0, nullptr) == SCE_OK);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    Require(sceKernelCreateEventFlag(&ef, "test", EVF_ATTR_SINGLE | EVF_ATTR_MULTI, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelCreateEventFlag(&ef, "test", EVF_ATTR_MULTI | 0x1000u, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    for (const std::uint32_t attr : {0x03u, 0x13u, 0x23u, 0x103u, 0x130u, 0x04u, 0x08u, 0x40u, 0x80u, 0x200u, 0x80000000u, 0xffffffffu}) {
        Require(sceKernelCreateEventFlag(&ef, "test_bad_attr", attr, 0, nullptr) == SCE_KERNEL_ERROR_EINVAL);
    }
    for (const std::uint32_t attr : {0x02u, 0x11u, 0x12u, 0x21u, 0x22u}) {
        Require(sceKernelCreateEventFlag(&ef, "test_attr", attr, 0, nullptr) == SCE_OK);
        Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    }
    Require(sceKernelDeleteEventFlag(nullptr) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelSetEventFlag(nullptr, 1) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelClearEventFlag(nullptr, 1) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelPollEventFlag(nullptr, 1, EVF_WAITMODE_OR, nullptr) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelWaitEventFlag(nullptr, 1, EVF_WAITMODE_OR, nullptr, nullptr) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelCancelEventFlag(nullptr, 0, nullptr) == SCE_KERNEL_ERROR_ESRCH);

    Require(sceKernelCreateEventFlag(&ef, "", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    Require(sceKernelCreateEventFlag(&ef, "nnnnnnnnnnnnnnnnnnnnnnnnnnnnnnn", EVF_ATTR_SHARED | EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    for (const std::uint32_t attr : {EVF_ATTR_MULTI, EVF_ATTR_SHARED | EVF_ATTR_MULTI}) {
        Require(sceKernelCreateEventFlag(&ef, "nnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnn", attr, 0, nullptr) == SCE_KERNEL_ERROR_ENAMETOOLONG);
    }

    KernelEventFlag opened = nullptr;
    Require(sceKernelOpenEventFlag(nullptr, "test") == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelOpenEventFlag(&opened, nullptr) == SCE_KERNEL_ERROR_EFAULT && opened == nullptr);
    Require(sceKernelOpenEventFlag(&opened, unreadableEventName) == SCE_KERNEL_ERROR_EFAULT && opened == nullptr);
    Require(sceKernelOpenEventFlag(&opened, "") == SCE_KERNEL_ERROR_ESRCH && opened == nullptr);
    Require(sceKernelOpenEventFlag(&opened, "nnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnn") == SCE_KERNEL_ERROR_ENAMETOOLONG && opened == nullptr);
    Require(sceKernelOpenEventFlag(&opened, "SceShellCoreUtilAppFocus") == SCE_KERNEL_ERROR_ESRCH && opened == nullptr);
    Require(sceKernelCloseEventFlag(nullptr) == SCE_KERNEL_ERROR_ESRCH);

    KernelEventFlag plain = nullptr;
    Require(sceKernelCreateEventFlag(&plain, "test_open", EVF_ATTR_MULTI, 0x01, nullptr) == SCE_OK);
    Require(sceKernelOpenEventFlag(&opened, "test_open") == SCE_KERNEL_ERROR_ESRCH && opened == nullptr);
    Require(sceKernelCloseEventFlag(plain) == SCE_KERNEL_ERROR_EPERM);
    Require(sceKernelSetEventFlag(plain, 0x02) == SCE_OK);
    KernelEventFlag plainTwin = nullptr;
    Require(sceKernelCreateEventFlag(&plainTwin, "test_open", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    Require(sceKernelDeleteEventFlag(plainTwin) == SCE_OK);

    auto* const badFlagOutput = reinterpret_cast<KernelEventFlag*>(1);
    Require(sceKernelCreateEventFlag(badFlagOutput, "test_open", EVF_ATTR_SHARED | EVF_ATTR_MULTI, 0x05, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelCreateEventFlag(&ef, "test_open", EVF_ATTR_SHARED | EVF_ATTR_MULTI, 0x05, nullptr) == SCE_OK);
    KernelEventFlag sharedTwin = nullptr;
    Require(sceKernelCreateEventFlag(&sharedTwin, "test_open", EVF_ATTR_SHARED | EVF_ATTR_MULTI, 0, nullptr) == SCE_KERNEL_ERROR_EPERM && sharedTwin == nullptr);
    Require(sceKernelOpenEventFlag(&opened, "test_open") == SCE_OK && opened != nullptr && opened != ef && opened != plain);
    Require(sceKernelOpenEventFlag(nullptr, "test_open") == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelOpenEventFlag(badFlagOutput, "test_open") == SCE_KERNEL_ERROR_EFAULT);
    KernelEventFlag openedTwice = nullptr;
    Require(sceKernelOpenEventFlag(&openedTwice, "test_open") == SCE_OK && openedTwice != opened && openedTwice != ef);
    Require(sceKernelSetEventFlag(opened, 0x08) == SCE_OK);
    Require(sceKernelClearEventFlag(openedTwice, ~std::uint64_t{0x04}) == SCE_OK);
    std::uint64_t openedPattern = 0;
    Require(sceKernelPollEventFlag(ef, 0x08, EVF_WAITMODE_OR, &openedPattern) == SCE_OK && openedPattern == 0x09);
    Require(sceKernelDeleteEventFlag(opened) == SCE_KERNEL_ERROR_EPERM);
    Require(sceKernelCloseEventFlag(ef) == SCE_KERNEL_ERROR_EPERM);
    Require(sceKernelCloseEventFlag(openedTwice) == SCE_OK);
    Require(sceKernelCloseEventFlag(openedTwice) == SCE_KERNEL_ERROR_ESRCH);
    Require(sceKernelSetEventFlag(openedTwice, 0x01) == SCE_KERNEL_ERROR_ESRCH);

    std::atomic<int> orphanWaitRes{-1};
    std::uint64_t orphanWaitPat = 0xdeadbeef;
    std::thread orphanWaiter([&] {
        orphanWaitRes = sceKernelWaitEventFlag(opened, 0x80, EVF_WAITMODE_OR, &orphanWaitPat, nullptr);
    });
    WaitForEventFlagWaiters(opened, 1);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    orphanWaiter.join();
    Require(orphanWaitRes == SCE_KERNEL_ERROR_EACCES && orphanWaitPat == 0);
    KernelEventFlag reopened = nullptr;
    Require(sceKernelOpenEventFlag(&reopened, "test_open") == SCE_KERNEL_ERROR_ESRCH && reopened == nullptr);
    std::uint64_t orphanPattern = 0xdeadbeef;
    Require(sceKernelPollEventFlag(opened, 0, EVF_WAITMODE_OR, &orphanPattern) == SCE_KERNEL_ERROR_EINVAL && orphanPattern == 0xdeadbeef);
    Require(sceKernelPollEventFlag(opened, 0x01, EVF_WAITMODE_OR, &orphanPattern) == SCE_KERNEL_ERROR_EACCES && orphanPattern == 0);
    orphanPattern = 0xdeadbeef;
    KernelUseconds orphanTimeout = 1000;
    Require(sceKernelWaitEventFlag(opened, 0x01, EVF_WAITMODE_OR, &orphanPattern, &orphanTimeout) == SCE_KERNEL_ERROR_EACCES && orphanPattern == 0 && orphanTimeout == 1000);
    Require(sceKernelSetEventFlag(opened, 0x02) == SCE_OK);
    Require(sceKernelClearEventFlag(opened, 0) == SCE_OK);
    int orphanCount = -1;
    Require(sceKernelCancelEventFlag(opened, 0x04, &orphanCount) == SCE_OK && orphanCount == 0);
    Require(sceKernelDeleteEventFlag(opened) == SCE_KERNEL_ERROR_EPERM);

    Require(sceKernelCreateEventFlag(&ef, "test_open", EVF_ATTR_SHARED | EVF_ATTR_SINGLE, 0x01, nullptr) == SCE_OK);
    Require(sceKernelOpenEventFlag(&reopened, "test_open") == SCE_OK && reopened != opened);
    Require(sceKernelCloseEventFlag(opened) == SCE_OK);
    Require(sceKernelCloseEventFlag(opened) == SCE_KERNEL_ERROR_ESRCH);
    std::atomic<int> sharedSingleRes{-1};
    std::uint64_t sharedSinglePat = 0;
    std::thread sharedSingleWaiter([&] {
        sharedSingleRes = sceKernelWaitEventFlag(ef, 0x80, EVF_WAITMODE_OR, &sharedSinglePat, nullptr);
    });
    WaitForEventFlagWaiters(ef, 1);
    openedPattern = 0xdeadbeef;
    Require(sceKernelPollEventFlag(reopened, 0x01, EVF_WAITMODE_OR, &openedPattern) == SCE_KERNEL_ERROR_EPERM && openedPattern == 0);
    Require(sceKernelSetEventFlag(reopened, 0x80) == SCE_OK);
    sharedSingleWaiter.join();
    Require(sharedSingleRes == SCE_OK && sharedSinglePat == 0x81);
    Require(sceKernelCloseEventFlag(reopened) == SCE_OK);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    Require(sceKernelDeleteEventFlag(plain) == SCE_OK);

    Require(sceKernelCreateEventFlag(&ef, "flag", EVF_ATTR_MULTI, 0x15, nullptr) == SCE_OK);
    std::uint64_t pattern = 0;
    Require(sceKernelPollEventFlag(ef, 0, EVF_WAITMODE_OR, &pattern) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollEventFlag(ef, 1, 0, &pattern) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollEventFlag(ef, 1, EVF_WAITMODE_AND | EVF_WAITMODE_OR, &pattern) == SCE_KERNEL_ERROR_EINVAL);
    Require(sceKernelPollEventFlag(ef, 1, EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_ALL | EVF_WAITMODE_CLEAR_PAT, &pattern) == SCE_KERNEL_ERROR_EINVAL);
    for (const std::uint32_t mode : {0x04u, 0x40u, 0x100u, 0x80000000u, 0x103u}) {
        pattern = 0xdeadbeef;
        Require(sceKernelPollEventFlag(ef, 1, mode, &pattern) == SCE_KERNEL_ERROR_EINVAL && pattern == 0xdeadbeef);
    }
    for (const std::uint32_t mode : {EVF_WAITMODE_OR | 0x04u, EVF_WAITMODE_OR | 0x08u, EVF_WAITMODE_AND | 0x40u, EVF_WAITMODE_AND | 0x100u, EVF_WAITMODE_OR | 0x80000000u,
                                     EVF_WAITMODE_OR | 0xffffff00u}) {
        Require(sceKernelPollEventFlag(ef, 0x10, mode, &pattern) == SCE_OK && pattern == 0x15);
    }
    Require(sceKernelPollEventFlag(ef, 0x10, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_PAT | 0x100u, &pattern) == SCE_OK && pattern == 0x15);
    Require(sceKernelSetEventFlag(ef, 0x10) == SCE_OK);

    Require(sceKernelPollEventFlag(ef, 0x20, EVF_WAITMODE_OR, &pattern) == SCE_KERNEL_ERROR_EBUSY);
    Require(pattern == 0x15);
    Require(sceKernelPollEventFlag(ef, 0x11, EVF_WAITMODE_AND, &pattern) == SCE_OK);
    Require(pattern == 0x15);

    Require(sceKernelClearEventFlag(ef, ~std::uint64_t{0x01}) == SCE_OK);
    Require(sceKernelPollEventFlag(ef, 0x01, EVF_WAITMODE_OR, &pattern) == SCE_KERNEL_ERROR_EBUSY);
    Require(pattern == 0x14);

    Require(sceKernelSetEventFlag(ef, 0x02) == SCE_OK);
    Require(sceKernelPollEventFlag(ef, 0x06, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_PAT, &pattern) == SCE_OK);
    Require(pattern == 0x16);
    Require(sceKernelPollEventFlag(ef, 0x02, EVF_WAITMODE_OR, &pattern) == SCE_KERNEL_ERROR_EBUSY);
    Require(pattern == 0x10);

    Require(sceKernelPollEventFlag(ef, 0x10, EVF_WAITMODE_OR | EVF_WAITMODE_CLEAR_ALL, &pattern) == SCE_OK);
    Require(pattern == 0x10);
    Require(sceKernelPollEventFlag(ef, 0x10, EVF_WAITMODE_OR, &pattern) == SCE_KERNEL_ERROR_EBUSY);
    Require(pattern == 0);

    KernelUseconds efTimeout = 1000;
    Require(sceKernelWaitEventFlag(ef, 0x01, EVF_WAITMODE_OR, &pattern, &efTimeout) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(pattern == 0);
    for (const std::uint32_t mode : {0x00u, 0x03u, 0x04u, 0x31u}) {
        pattern = 0xdeadbeef;
        efTimeout = 1000;
        Require(sceKernelWaitEventFlag(ef, 1, mode, &pattern, &efTimeout) == SCE_KERNEL_ERROR_EINVAL && pattern == 0xdeadbeef && efTimeout == 1000);
    }
    pattern = 0xdeadbeef;
    efTimeout = 1000;
    Require(sceKernelWaitEventFlag(ef, 0, EVF_WAITMODE_AND, &pattern, &efTimeout) == SCE_KERNEL_ERROR_EINVAL && pattern == 0xdeadbeef && efTimeout == 1000);
    pattern = 0;

    int waitThreads = -1;
    Require(sceKernelCancelEventFlag(ef, 0x42, &waitThreads) == SCE_OK);
    Require(waitThreads == 0);
    errno = 71;
    Require(sceKernelCancelEventFlag(ef, 0x99, reinterpret_cast<int*>(0x10)) == SCE_KERNEL_ERROR_EFAULT && errno == 71);
    Require(sceKernelPollEventFlag(ef, 0x42, EVF_WAITMODE_AND, &pattern) == SCE_OK);
    Require(pattern == 0x42);

    Require(sceKernelClearEventFlag(ef, 0) == SCE_OK);
    Require(sceKernelPollEventFlag(ef, 0x42, EVF_WAITMODE_AND, &pattern) == SCE_KERNEL_ERROR_EBUSY);
    Require(pattern == 0);

    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);

    Require(sceKernelCreateEventFlag(&ef, "single", EVF_ATTR_SINGLE | 0x02u, 0x04, nullptr) == SCE_OK);
    std::atomic<int> singleRes{-1};
    std::uint64_t singlePat = 0xdeadbeef;
    std::thread singleWaiter([&] {
        singleRes = sceKernelWaitEventFlag(ef, 0x01, EVF_WAITMODE_AND, &singlePat, nullptr);
    });
    WaitForEventFlagWaiters(ef, 1);
    pattern = 0xdeadbeef;
    Require(sceKernelPollEventFlag(ef, 0x04, EVF_WAITMODE_AND, &pattern) == SCE_KERNEL_ERROR_EPERM && pattern == 0);
    pattern = 0xdeadbeef;
    Require(sceKernelWaitEventFlag(ef, 0x04, EVF_WAITMODE_AND, &pattern, nullptr) == SCE_KERNEL_ERROR_EPERM && pattern == 0);
    waitThreads = -1;
    Require(sceKernelCancelEventFlag(ef, 0x08, &waitThreads) == SCE_OK && waitThreads == 1);
    singleWaiter.join();
    Require(singleRes == SCE_KERNEL_ERROR_ECANCELED && singlePat == 0);
    Require(sceKernelPollEventFlag(ef, 0x08, EVF_WAITMODE_AND, &pattern) == SCE_OK && pattern == 0x08);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);

    Require(sceKernelCreateEventFlag(&ef, "multi_cancel", EVF_ATTR_MULTI, 0x01, nullptr) == SCE_OK);
    std::atomic<int> cancelRes1{-1};
    std::atomic<int> cancelRes2{-1};
    std::uint64_t cancelPat1 = 0xdeadbeef;
    std::uint64_t cancelPat2 = 0xdeadbeef;
    std::thread cancelT1([&] {
        cancelRes1 = sceKernelWaitEventFlag(ef, 0x02, EVF_WAITMODE_AND, &cancelPat1, nullptr);
    });
    std::thread cancelT2([&] {
        cancelRes2 = sceKernelWaitEventFlag(ef, 0x04, EVF_WAITMODE_OR, &cancelPat2, nullptr);
    });
    WaitForEventFlagWaiters(ef, 2);
    waitThreads = -1;
    Require(sceKernelCancelEventFlag(ef, 0x05, &waitThreads) == SCE_OK && waitThreads == 2);
    cancelT1.join();
    cancelT2.join();
    Require(cancelRes1 == SCE_KERNEL_ERROR_ECANCELED && cancelPat1 == 0);
    Require(cancelRes2 == SCE_KERNEL_ERROR_ECANCELED && cancelPat2 == 0);
    Require(sceKernelPollEventFlag(ef, 0x05, EVF_WAITMODE_AND, &pattern) == SCE_OK && pattern == 0x05);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);

    Require(sceKernelCreateEventFlag(&ef, "zero_timeout", EVF_ATTR_MULTI, 0x05, nullptr) == SCE_OK);
    efTimeout = 0;
    pattern = 0xdeadbeef;
    Require(sceKernelWaitEventFlag(ef, 0x04, EVF_WAITMODE_AND, &pattern, &efTimeout) == SCE_OK && pattern == 0x05 && efTimeout == 0);
    efTimeout = 0;
    pattern = 0xdeadbeef;
    Require(sceKernelWaitEventFlag(ef, 0x08, EVF_WAITMODE_OR, &pattern, &efTimeout) == SCE_KERNEL_ERROR_ETIMEDOUT && pattern == 0x05 && efTimeout == 0);
    Require(APS5_Test_GetEventFlagWaiterCount(ef) == 0);
    std::atomic<int> zeroRes{-1};
    std::uint64_t zeroPat = 0xdeadbeef;
    std::thread zeroWaiter([&] {
        zeroRes = sceKernelWaitEventFlag(ef, 0x08, EVF_WAITMODE_OR, &zeroPat, nullptr);
    });
    WaitForEventFlagWaiters(ef, 1);
    efTimeout = 0;
    Require(sceKernelWaitEventFlag(ef, 0x10, EVF_WAITMODE_OR, &pattern, &efTimeout) == SCE_KERNEL_ERROR_ETIMEDOUT && efTimeout == 0);
    Require(APS5_Test_GetEventFlagWaiterCount(ef) == 1);
    Require(sceKernelSetEventFlag(ef, 0x08) == SCE_OK);
    zeroWaiter.join();
    Require(zeroRes == SCE_OK && (zeroPat & 0x08) != 0);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);

    Require(sceKernelCreateEventFlag(&ef, "imm_sat", EVF_ATTR_MULTI, 0x05, nullptr) == SCE_OK);
    pattern = 0;
    Require(sceKernelWaitEventFlag(ef, 0x01, EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_PAT, &pattern, nullptr) == SCE_OK);
    Require(pattern == 0x05);
    Require(sceKernelPollEventFlag(ef, 0x01, EVF_WAITMODE_AND, &pattern) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelPollEventFlag(ef, 0x04, EVF_WAITMODE_AND, &pattern) == SCE_OK);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);

    Require(sceKernelCreateEventFlag(&ef, "multi_order_nonclear_first", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    std::atomic<int> a1Res{-1};
    std::atomic<int> a2Res{-1};
    std::uint64_t a1Pat = 0;
    std::uint64_t a2Pat = 0;
    std::thread a1([&] {
        a1Res = sceKernelWaitEventFlag(ef, 0x01, EVF_WAITMODE_AND, &a1Pat, nullptr);
    });
    WaitForEventFlagWaiters(ef, 1);
    std::thread a2([&] {
        a2Res = sceKernelWaitEventFlag(ef, 0x01, EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_PAT, &a2Pat, nullptr);
    });
    WaitForEventFlagWaiters(ef, 2);
    Require(sceKernelSetEventFlag(ef, 0x01) == SCE_OK);
    a1.join();
    a2.join();
    Require(a1Res == SCE_OK);
    Require(a2Res == SCE_OK);
    Require(a1Pat == 0x01);
    Require(a2Pat == 0x01);
    Require(sceKernelPollEventFlag(ef, 0x01, EVF_WAITMODE_AND, &pattern) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);

    Require(sceKernelCreateEventFlag(&ef, "multi_order_clear_first", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    std::atomic<int> b1Res{-1};
    std::atomic<int> b2Res{-1};
    std::uint64_t b1Pat = 0;
    std::uint64_t b2Pat = 0;
    std::thread b1([&] {
        b1Res = sceKernelWaitEventFlag(ef, 0x01, EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_PAT, &b1Pat, nullptr);
    });
    WaitForEventFlagWaiters(ef, 1);
    std::thread b2([&] {
        b2Res = sceKernelWaitEventFlag(ef, 0x01, EVF_WAITMODE_AND, &b2Pat, nullptr);
    });
    WaitForEventFlagWaiters(ef, 2);
    Require(sceKernelSetEventFlag(ef, 0x01) == SCE_OK);
    b1.join();
    Require(b1Res == SCE_OK);
    Require(b1Pat == 0x01);
    Require(APS5_Test_GetEventFlagWaiterCount(ef) == 1);
    Require(b2Res == -1);
    Require(sceKernelSetEventFlag(ef, 0x01) == SCE_OK);
    b2.join();
    Require(b2Res == SCE_OK);
    Require(b2Pat == 0x01);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);

    Require(sceKernelCreateEventFlag(&ef, "del_waiters", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
    std::atomic<int> delRes1{-1};
    std::atomic<int> delRes2{-1};
    std::uint64_t delPat = 0xdeadbeef;
    std::thread delT1([&] {
        delRes1 = sceKernelWaitEventFlag(ef, 0x01, EVF_WAITMODE_AND, &delPat, nullptr);
    });
    std::thread delT2([&] {
        delRes2 = sceKernelWaitEventFlag(ef, 0x02, EVF_WAITMODE_AND, nullptr, nullptr);
    });
    WaitForEventFlagWaiters(ef, 2);
    Require(sceKernelDeleteEventFlag(ef) == SCE_OK);
    delT1.join();
    delT2.join();
    Require(delRes1 == SCE_KERNEL_ERROR_EACCES && delPat == 0);
    Require(delRes2 == SCE_KERNEL_ERROR_EACCES);

    for (int iter = 0; iter < 50; ++iter) {
        KernelEventFlag raceEf = nullptr;
        Require(sceKernelCreateEventFlag(&raceEf, "set_del_race", EVF_ATTR_MULTI, 0, nullptr) == SCE_OK);
        std::atomic<int> setResult{-1};
        std::thread concurrentSet([&] {
            setResult = sceKernelSetEventFlag(raceEf, 0x01);
        });
        Require(sceKernelDeleteEventFlag(raceEf) == SCE_OK);
        concurrentSet.join();
        Require(setResult == SCE_OK || setResult == SCE_KERNEL_ERROR_ESRCH);
    }

    for (int iter = 0; iter < 50; ++iter) {
        KernelEventFlag pollEf = nullptr;
        Require(sceKernelCreateEventFlag(&pollEf, "poll_del_race", EVF_ATTR_MULTI, 0x01, nullptr) == SCE_OK);
        std::atomic<int> pollResult{-1};
        std::thread concurrentPoll([&] {
            std::uint64_t observed = 0;
            pollResult = sceKernelPollEventFlag(pollEf, 0x01, EVF_WAITMODE_AND, &observed);
        });
        Require(sceKernelDeleteEventFlag(pollEf) == SCE_OK);
        concurrentPoll.join();
        Require(pollResult == SCE_OK || pollResult == SCE_KERNEL_ERROR_ESRCH);
    }

    for (int iter = 0; iter < 100; ++iter) {
        KernelEventFlag releaseEf = nullptr;
        std::atomic<int> releasedRes{-1};
        std::uint64_t releasedPat = 0xdeadbeef;
        const auto startWaiter = [&](const char* name, std::uint32_t attr, std::uint32_t mode) {
            releasedRes = -1;
            releasedPat = 0xdeadbeef;
            Require(sceKernelCreateEventFlag(&releaseEf, name, attr, 0, nullptr) == SCE_OK);
            std::thread waiter([&, mode] {
                releasedRes = sceKernelWaitEventFlag(releaseEf, 0x01, mode, &releasedPat, nullptr);
            });
            WaitForEventFlagWaiters(releaseEf, 1);
            return waiter;
        };
        std::uint64_t releasePattern = 0xdeadbeef;
        int releaseWaiting = -1;

        std::thread setSingle = startWaiter("set_single", EVF_ATTR_SINGLE, EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_PAT);
        Require(sceKernelSetEventFlag(releaseEf, 0x03) == SCE_OK);
        Require(sceKernelWaitEventFlag(releaseEf, 0x02, EVF_WAITMODE_AND, &releasePattern, nullptr) == SCE_OK && releasePattern == 0x02);
        Require(sceKernelCancelEventFlag(releaseEf, 0x04, &releaseWaiting) == SCE_OK && releaseWaiting == 0);
        setSingle.join();
        Require(releasedRes == SCE_OK && releasedPat == 0x03);
        Require(sceKernelDeleteEventFlag(releaseEf) == SCE_OK);

        std::thread setDelete = startWaiter("set_delete", EVF_ATTR_MULTI, EVF_WAITMODE_OR);
        Require(sceKernelSetEventFlag(releaseEf, 0x01) == SCE_OK);
        Require(sceKernelDeleteEventFlag(releaseEf) == SCE_OK);
        setDelete.join();
        Require(releasedRes == SCE_OK && releasedPat == 0x01);

        std::thread cancelSet = startWaiter("cancel_set", EVF_ATTR_SINGLE, EVF_WAITMODE_AND | EVF_WAITMODE_CLEAR_PAT);
        Require(sceKernelCancelEventFlag(releaseEf, 0, &releaseWaiting) == SCE_OK && releaseWaiting == 1);
        Require(sceKernelSetEventFlag(releaseEf, 0x01) == SCE_OK);
        Require(sceKernelPollEventFlag(releaseEf, 0x01, EVF_WAITMODE_AND, &releasePattern) == SCE_OK && releasePattern == 0x01);
        cancelSet.join();
        Require(releasedRes == SCE_KERNEL_ERROR_ECANCELED && releasedPat == 0);
        Require(sceKernelDeleteEventFlag(releaseEf) == SCE_OK);
    }

    CheckArchivedLinkStat();
}
