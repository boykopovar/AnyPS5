#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

struct LongString {
    std::uint64_t capacityWithFlag;
    std::uint64_t size;
    char* data;
};

struct ReturnStorage {
    std::uint64_t before;
    std::array<char, 24> bytes;
    std::uint64_t after;
};

static_assert(sizeof(LongString) == 24);

void Require(bool condition, const char* failure) {
    if (condition) return;
    std::fputs(failure, stderr);
    std::fputc('\n', stderr);
    std::abort();
}

void CheckUnwritable(void* target, float input) {
    errno = 71;
    bool threw = false;
    try {
        _ZNSt3__19to_stringEf_nid_postfix(target, input);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "to_string did not throw invalid_argument for unwritable result");
    Require(errno == 71, "unwritable to_string mutated errno");
}

void VerifyShortStorage(const void* storage, std::string_view expected) {
    const auto* bytes = static_cast<const char*>(storage);
    const auto flags = static_cast<unsigned char>(bytes[0]);
    Require(flags == expected.size() * 2, "short string has incorrect size or flag");
    Require(std::string_view(bytes + 1, expected.size()) == expected && bytes[expected.size() + 1] == '\0',
            "incorrect short string content");
}

void VerifyLongStorage(const void* storage, std::string_view expected) {
    LongString large{};
    std::memcpy(&large, storage, sizeof(large));
    Require(large.capacityWithFlag == 49 && large.size == expected.size() && large.data != nullptr,
            "long string has incorrect capacity, size or pointer");
    Require(std::string_view(large.data, large.size) == expected && large.data[large.size] == '\0',
            "incorrect long string content");
    _ZdlPvm_nid_postfix(large.data, large.capacityWithFlag & ~std::uint64_t{1});
}

void CheckZeroHeapAllocations() {
    MallocManagedSize stats{};
    stats.size = sizeof(stats);
    stats.version = 1;
    Require(malloc_stats_fast_nid_postfix(&stats) == 0, "malloc_stats_fast failed");
    Require(stats.maxSystemSize == 0 && stats.currentSystemSize == 0,
            "unwritable to_string allocated guest heap memory");
}

void CheckWriteWatchedAndReadOnly() {
    if (!GuestArena::GuestArenaAvailable_nid_postfix()) {
        CheckZeroHeapAllocations();
        return;
    }
    constexpr std::size_t kArenaBytes = 0x10000;
    auto* const mapped = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(kArenaBytes, kArenaBytes));
    Require(mapped != nullptr, "allocating write-watched arena page failed");
#ifdef _WIN32
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, kArenaBytes, nullptr);
    Require(section != nullptr, "creating write-watched section failed");
    GuestArena::GuestArenaMap_nid_postfix(mapped, kArenaBytes, section, 0, PAGE_READWRITE);
    CloseHandle(section);
    const bool watchedWrites = GuestArena::GuestArenaWriteWatched_nid_postfix();
#else
    GuestArena::GuestArenaCommit_nid_postfix(mapped, kArenaBytes, 0x04, kArenaBytes);
    const bool watchedWrites = GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix();
    if (watchedWrites) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(mapped, kArenaBytes);
    }
#endif
    const auto collectDirty = [&]() -> bool {
        if (!watchedWrites) {
            return true;
        }
#ifdef _WIN32
        std::array<void*, 16> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), kArenaBytes, pages.data(), &count, true),
                "collecting write-watched writes failed");
        return count != 0;
#else
        bool dirty = false;
        Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), kArenaBytes,
            [](void* context, std::uintptr_t, std::uintptr_t) { *static_cast<bool*>(context) = true; }, &dirty),
            "collecting write-watched writes failed");
        return dirty;
#endif
    };
    const auto armWatch = [&](void* target) {
        if (!watchedWrites) {
            return;
        }
        static_cast<void>(collectDirty());
        Require(!collectDirty(), "write-watched page was still dirty");
#ifdef _WIN32
        MEMORY_BASIC_INFORMATION mbi{};
        Require(VirtualQuery(target, &mbi, sizeof(mbi)) == sizeof(mbi) && mbi.Protect == PAGE_READONLY,
                "arming write-watched page failed");
#else
        static_cast<void>(target);
#endif
    };

    std::fill_n(mapped, 64, std::uint8_t{'x'});
    GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), kArenaBytes, 0x02);
    CheckUnwritable(mapped, 0.0f);
    CheckUnwritable(mapped, 0x1p50f);
    CheckZeroHeapAllocations();
    GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(mapped), kArenaBytes, 0x04);
    Require(std::all_of(mapped, mapped + 64, [](std::uint8_t byte) { return byte == 'x'; }),
            "read-only to_string modified destination bytes");

    armWatch(mapped);
    errno = 71;
    Require(_ZNSt3__19to_stringEf_nid_postfix(mapped, 0.0f) == mapped,
            "write-watched short to_string did not return destination");
    Require(errno == 71, "write-watched short to_string mutated errno");
    Require(collectDirty(), "write-watched short to_string did not mark page dirty");
    VerifyShortStorage(mapped, "0.000000");

    std::fill_n(mapped, 64, std::uint8_t{'x'});
    armWatch(mapped);
    errno = 71;
    Require(_ZNSt3__19to_stringEf_nid_postfix(mapped, 0x1p50f) == mapped,
            "write-watched long to_string did not return destination");
    Require(errno == 71, "write-watched long to_string mutated errno");
    Require(collectDirty(), "write-watched long to_string did not mark page dirty");
    VerifyLongStorage(mapped, "1125899906842624.000000");

#ifndef _WIN32
    if (watchedWrites) {
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(mapped, kArenaBytes);
    }
#endif
    GuestArena::GuestArenaReset_nid_postfix(mapped, kArenaBytes);
    GuestArena::GuestArenaRelease_nid_postfix(mapped, kArenaBytes);
}

void Check(float input, std::string_view expected) {
    ReturnStorage result{0x1122334455667788, {}, 0x8877665544332211};
    result.bytes.fill('x');
    Require(_ZNSt3__19to_stringEf_nid_postfix(result.bytes.data(), input) == result.bytes.data(),
            "to_string did not return the guest result address");
    Require(result.before == 0x1122334455667788 && result.after == 0x8877665544332211,
            "to_string wrote outside the guest result object");

    if (expected.size() <= 22) {
        VerifyShortStorage(result.bytes.data(), expected);
        return;
    }

    VerifyLongStorage(result.bytes.data(), expected);
}

}

int main() {
    const std::array<void*, 10> heapApi{};
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    CheckUnwritable(nullptr, 0.0f);
    CheckUnwritable(nullptr, 0x1p50f);
    CheckUnwritable(reinterpret_cast<void*>(std::uintptr_t{1}), 0.0f);
    CheckUnwritable(reinterpret_cast<void*>(std::uintptr_t{1}), 0x1p50f);
    CheckZeroHeapAllocations();
    CheckWriteWatchedAndReadOnly();
    Check(0.0f, "0.000000");
    Check(-0.0f, "-0.000000");
    Check(1.25f, "1.250000");
    Check(1.2345678f, "1.234568");
    Check(0x1p-7f, "0.007813");
    Check(0x1.8p-6f, "0.023438");
    Check(std::numeric_limits<float>::denorm_min(), "0.000000");
    Check(0x1p49f, "562949953421312.000000");
    Check(-0x1p49f, "-562949953421312.000000");
    Check(0x1p50f, "1125899906842624.000000");
    const float largest = std::numeric_limits<float>::max();
    for (float value : {largest, -largest}) {
        std::array<char, 48> formatted{};
        const int length = snprintf_nid_postfix(formatted.data(), formatted.size(), "%f", static_cast<double>(value));
        Require(length == (value < 0 ? 47 : 46), "incorrect length of largest finite float");
        Check(value, std::string_view(formatted.data(), static_cast<std::size_t>(length)));
    }
    Check(std::numeric_limits<float>::infinity(), "inf");
    Check(-std::numeric_limits<float>::infinity(), "-inf");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Check(nan, "nan");
    Check(std::copysign(nan, -1.0f), "-nan");
    std::puts("libc++ floating to_string ABI checks passed");
    return 0;
}
