#include "prx/libSceAppInstUtil/include/Api.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "AppInstUtilBounds: %s\n", message);
        std::abort();
    }
}

std::size_t NativePageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    Require(info.dwPageSize > 0, "the page size is unknown");
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0, "the page size is unknown");
    return static_cast<std::size_t>(size);
#endif
}

struct GuardSpan {
    char* base = nullptr;
    std::size_t pageSize = 0;

    GuardSpan() : pageSize(NativePageSize()) {
#ifdef _WIN32
        base = static_cast<char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "VirtualAlloc failed");
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, "VirtualProtect failed");
#else
        void* mapping = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "mmap failed");
        base = static_cast<char*>(mapping);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0, "mprotect failed");
#endif
    }

    ~GuardSpan() {
        if (base != nullptr) {
#ifdef _WIN32
            VirtualFree(base, 0, MEM_RELEASE);
#else
            munmap(base, pageSize * 2);
#endif
        }
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    char* Guard() const { return base + pageSize; }

    template <typename T>
    T* ExactFit(const T& value) const {
        auto* dst = Guard() - sizeof(T);
        std::memcpy(dst, &value, sizeof(T));
        return reinterpret_cast<T*>(dst);
    }

    template <typename T>
    T* Straddle(std::size_t writableBytes, const T& value) const {
        auto* dst = Guard() - writableBytes;
        std::memcpy(dst, &value, writableBytes);
        return reinterpret_cast<T*>(dst);
    }

    char* PlaceBytes(const char* bytes, std::size_t count) const {
        auto* dst = Guard() - count;
        std::memcpy(dst, bytes, count);
        return dst;
    }
};

struct ReadOnlyPage {
    char* base = nullptr;
    std::size_t pageSize = 0;

    ReadOnlyPage() : pageSize(NativePageSize()) {
#ifdef _WIN32
        base = static_cast<char*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "VirtualAlloc ro failed");
        std::memset(base, 0x5A, pageSize);
        DWORD previous = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &previous) != 0, "VirtualProtect ro failed");
#else
        void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "mmap ro failed");
        base = static_cast<char*>(mapping);
        std::memset(base, 0x5A, pageSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0, "mprotect ro failed");
#endif
    }

    ~ReadOnlyPage() {
        if (base != nullptr) {
#ifdef _WIN32
            VirtualFree(base, 0, MEM_RELEASE);
#else
            munmap(base, pageSize);
#endif
        }
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;

    template <typename T>
    T* Ptr() const {
        return reinterpret_cast<T*>(base + 64);
    }
};

struct MetaInfo {
    const char* strings[6];
    std::uint32_t value30;
    std::uint8_t value34;
    std::uint8_t padding[3];
};
static_assert(sizeof(MetaInfo) == 0x38);

constexpr int ErrorNullArgument = static_cast<int>(0x80A30003u);

template <typename Error, typename Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const Error&) {
        return true;
    } catch (const std::exception&) {
        return false;
    }
    return false;
}

void TestAppExistsAndUpdatingBounds() {
    GuardSpan titleSpan;
    GuardSpan outSpan;
    ReadOnlyPage roPage;

    const char* running = "PPSA00000";
    const char* exactTitle = titleSpan.PlaceBytes(running, std::strlen(running) + 1);
    std::int32_t* exactExists = outSpan.ExactFit<std::int32_t>(77);

    errno = 71;
    Require(sceAppInstUtilAppExists(exactTitle, exactExists) == 0 && *exactExists == 1 && errno == 71,
        "sceAppInstUtilAppExists exact-fit failed");

    for (std::size_t writable = 1; writable <= 3; ++writable) {
        auto* straddlingExists = outSpan.Straddle<std::int32_t>(writable, static_cast<std::int32_t>(0x12345678));
        errno = 71;
        Require(sceAppInstUtilAppExists(exactTitle, straddlingExists) == ErrorNullArgument && errno == 71,
            "sceAppInstUtilAppExists accepted straddling exists");
    }

    errno = 71;
    Require(sceAppInstUtilAppExists(exactTitle, reinterpret_cast<std::int32_t*>(outSpan.Guard())) == ErrorNullArgument && errno == 71,
        "sceAppInstUtilAppExists accepted guard exists");
    errno = 71;
    Require(sceAppInstUtilAppExists(exactTitle, roPage.Ptr<std::int32_t>()) == ErrorNullArgument && errno == 71,
        "sceAppInstUtilAppExists accepted read-only exists");

    const char* unterminatedTitle = titleSpan.PlaceBytes("PPSA00000", 9);
    std::int32_t* preservedExists = outSpan.ExactFit<std::int32_t>(99);
    errno = 71;
    Require(sceAppInstUtilAppExists(unterminatedTitle, preservedExists) == ErrorNullArgument && *preservedExists == 99 && errno == 71,
        "sceAppInstUtilAppExists accepted unterminated guard titleId");

    bool* exactUpdating = outSpan.ExactFit<bool>(true);
    exactTitle = titleSpan.PlaceBytes(running, std::strlen(running) + 1);
    errno = 71;
    Require(sceAppInstUtilAppIsInUpdating(exactTitle, exactUpdating) == 0 && !*exactUpdating && errno == 71,
        "sceAppInstUtilAppIsInUpdating exact-fit failed");

    errno = 71;
    Require(sceAppInstUtilAppIsInUpdating(exactTitle, reinterpret_cast<bool*>(outSpan.Guard())) == ErrorNullArgument && errno == 71,
        "sceAppInstUtilAppIsInUpdating accepted guard updating");
    errno = 71;
    Require(sceAppInstUtilAppIsInUpdating(exactTitle, roPage.Ptr<bool>()) == ErrorNullArgument && errno == 71,
        "sceAppInstUtilAppIsInUpdating accepted read-only updating");

    unterminatedTitle = titleSpan.PlaceBytes("PPSA00000", 9);
    bool* preservedUpdating = outSpan.ExactFit<bool>(true);
    errno = 71;
    Require(sceAppInstUtilAppIsInUpdating(unterminatedTitle, preservedUpdating) == ErrorNullArgument && *preservedUpdating && errno == 71,
        "sceAppInstUtilAppIsInUpdating accepted unterminated guard titleId");
}

void TestInstallByPackageMetaBounds() {
    GuardSpan metaSpan;
    GuardSpan uriSpan;
    GuardSpan optSpan;
    std::uint8_t pkgInfo[0x38]{};
    std::uint8_t playGo[0x2708]{};

    const char* validUri = uriSpan.PlaceBytes("/data/test.pkg", 15);
    MetaInfo baseMeta{};
    baseMeta.strings[0] = validUri;

    const MetaInfo* exactMeta = metaSpan.ExactFit(baseMeta);
    errno = 71;
    Require(Throws<std::runtime_error>([&] { sceAppInstUtilInstallByPackage(exactMeta, pkgInfo, playGo); }) && errno == 71,
        "sceAppInstUtilInstallByPackage exact-fit MetaInfo failed");

    const MetaInfo* minReadableMeta = metaSpan.Straddle(0x35, baseMeta);
    errno = 71;
    Require(Throws<std::runtime_error>([&] { sceAppInstUtilInstallByPackage(minReadableMeta, pkgInfo, playGo); }) && errno == 71,
        "sceAppInstUtilInstallByPackage 0x35-byte exact-fit MetaInfo failed");

    const std::size_t straddleSizes[] = {0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 50, 52};
    for (std::size_t writable : straddleSizes) {
        const MetaInfo* badMeta = writable == 0
            ? reinterpret_cast<const MetaInfo*>(metaSpan.Guard())
            : metaSpan.Straddle(writable, baseMeta);
        errno = 71;
        Require(Throws<std::logic_error>([&] { sceAppInstUtilInstallByPackage(badMeta, pkgInfo, playGo); }) && errno == 71,
            "sceAppInstUtilInstallByPackage did not fault on straddling MetaInfo");
    }

    for (std::size_t field = 1; field < 6; ++field) {
        MetaInfo meta{};
        meta.strings[0] = validUri;
        meta.strings[field] = optSpan.PlaceBytes("ab", 3);
        errno = 71;
        Require(Throws<std::runtime_error>([&] { sceAppInstUtilInstallByPackage(&meta, pkgInfo, playGo); }) && errno == 71,
            "sceAppInstUtilInstallByPackage exact-fit optional string failed");

        meta.strings[field] = optSpan.PlaceBytes("ab", 2);
        errno = 71;
        Require(Throws<std::logic_error>([&] { sceAppInstUtilInstallByPackage(&meta, pkgInfo, playGo); }) && errno == 71,
            "sceAppInstUtilInstallByPackage did not fault on unterminated optional string");

        meta.strings[field] = reinterpret_cast<const char*>(optSpan.Guard());
        errno = 71;
        Require(Throws<std::logic_error>([&] { sceAppInstUtilInstallByPackage(&meta, pkgInfo, playGo); }) && errno == 71,
            "sceAppInstUtilInstallByPackage did not fault on guard optional string");
    }
}

}

int main() {
    Require(sceAppInstUtilInitialize() == 0, "sceAppInstUtilInitialize failed");
    TestAppExistsAndUpdatingBounds();
    TestInstallByPackageMetaBounds();
    Require(sceAppInstUtilTerminate() == 0, "sceAppInstUtilTerminate failed");
    return 0;
}
