#include "prx/libSceFaceTracker/include/Api.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

constexpr int kErrInvalid = static_cast<int>(0x812a0001);
constexpr int kErrNullContext = static_cast<int>(0x812a0002);
constexpr int kErrNotInitialized = static_cast<int>(0x812a0003);
constexpr int kErrFull = static_cast<int>(0x812a0005);
constexpr int kErrNotFound = static_cast<int>(0x812a0006);

constexpr std::size_t kContextSize = 0x2000;
constexpr std::size_t kUserDb = 0x1598;
constexpr std::size_t kInitFlag = 0x180c;
constexpr std::size_t kUserDbEntries = 0x28;
constexpr std::size_t kUserDbFeatures = 0x30;
constexpr std::size_t kUserDbCount = 0x48;
constexpr std::size_t kUserEntryStride = 0xc;
constexpr std::size_t kTrackCount = 0x1778;
constexpr std::size_t kTrackBase = 0x1780;
constexpr std::size_t kRecordStride = 0x1340;
constexpr std::size_t kRecordUserId = 0x24;
constexpr std::size_t kFeatureStride = 0x4100;
constexpr std::size_t kFeatureElementStride = 0x410;
constexpr int kFeatureElementCount = 0x10;

std::int32_t ReadI32(const std::uint8_t* p) {
    std::int32_t v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

void WriteI32(std::uint8_t* p, std::int32_t v) {
    std::memcpy(p, &v, sizeof(v));
}

void WritePtr(std::uint8_t* p, void* v) {
    std::memcpy(p, &v, sizeof(v));
}

std::uint64_t ReadU64(const std::uint8_t* p) {
    std::uint64_t v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

class SplitPage {
public:
    SplitPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0);
        size = static_cast<std::size_t>(page);
        void* mapped = mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<std::uint8_t*>(mapped);
#endif
    }

    ~SplitPage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size * 2);
#endif
    }

    void SetSecondWritable(bool writable) {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base + size, size, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(base + size, size, writable ? (PROT_READ | PROT_WRITE) : PROT_READ) == 0);
#endif
    }

    std::uint8_t* FirstEnd() const { return base + size; }

private:
    std::uint8_t* base = nullptr;
    std::size_t size = 0;
};

}

int main() {
    std::vector<std::uint8_t> feature(16, 0x5A);
    Require(sceFaceTrackerRegisterUser(1, feature.data(), 16, nullptr) == kErrNullContext);
    Require(sceFaceTrackerUnregisterUser(1, nullptr) == kErrNullContext);

    std::vector<std::uint8_t> context(kContextSize, 0);
    Require(sceFaceTrackerRegisterUser(1, feature.data(), 16, context.data()) == kErrNotInitialized);
    Require(sceFaceTrackerUnregisterUser(1, context.data()) == kErrNotInitialized);

    context[kInitFlag] = 1;
    Require(sceFaceTrackerRegisterUser(0, feature.data(), 16, context.data()) == kErrInvalid);
    Require(sceFaceTrackerRegisterUser(-3, feature.data(), 16, context.data()) == kErrInvalid);
    Require(sceFaceTrackerRegisterUser(1, nullptr, 16, context.data()) == kErrInvalid);
    Require(sceFaceTrackerRegisterUser(1, feature.data(), 0, context.data()) == kErrInvalid);
    Require(sceFaceTrackerRegisterUser(1, feature.data(), -1, context.data()) == kErrInvalid);
    Require(sceFaceTrackerRegisterUser(1, feature.data(), 0x4101, context.data()) == kErrInvalid);
    Require(sceFaceTrackerUnregisterUser(0, context.data()) == kErrInvalid);
    Require(sceFaceTrackerRegisterUser(1, feature.data(), 16, context.data()) == kErrFull);
    Require(sceFaceTrackerUnregisterUser(1, context.data()) == kErrNotFound);

    std::vector<std::uint8_t> entries(2 * kUserEntryStride, 0);
    std::vector<std::uint8_t> features(2 * kFeatureStride, 0x3C);
    WritePtr(context.data() + kUserDb + kUserDbEntries, entries.data());
    WritePtr(context.data() + kUserDb + kUserDbFeatures, features.data());
    WriteI32(context.data() + kUserDb + kUserDbCount, 2);

    Require(sceFaceTrackerRegisterUser(7, feature.data(), 16, context.data()) == 0);
    Require(entries[0] == 1 && ReadI32(entries.data() + 8) == 7);
    Require(std::memcmp(features.data(), feature.data(), 16) == 0);

    Require(sceFaceTrackerRegisterUser(7, feature.data(), 16, context.data()) == kErrInvalid);

    std::vector<std::uint8_t> second(4, 0x11);
    Require(sceFaceTrackerRegisterUser(9, second.data(), 4, context.data()) == 0);
    Require(entries[kUserEntryStride] == 1 && ReadI32(entries.data() + kUserEntryStride + 8) == 9);
    Require(std::memcmp(features.data() + kFeatureStride, second.data(), 4) == 0);

    Require(sceFaceTrackerRegisterUser(11, feature.data(), 16, context.data()) == kErrFull);

    Require(sceFaceTrackerUnregisterUser(7, context.data()) == 0);
    Require(entries[0] == 0 && ReadI32(entries.data() + 4) == -1 && ReadI32(entries.data() + 8) == -1);

    bool wiped = true;
    for (int i = 0; i < kFeatureElementCount; ++i) {
        const std::uint8_t* element = features.data() + static_cast<std::size_t>(i) * kFeatureElementStride;
        for (std::size_t b = 0; b < 0x400 && wiped; ++b) {
            wiped = element[b] == 0;
        }
        wiped = wiped && ReadU64(element + 0x400) == 0x1ffffffffULL && ReadU64(element + 0x408) == 0;
    }
    Require(wiped);

    std::vector<std::uint8_t> duplicateFeature(16, 0xD6);
    const auto entriesBeforeDuplicate = entries;
    const auto featuresBeforeDuplicate = features;
    Require(sceFaceTrackerRegisterUser(9, duplicateFeature.data(), static_cast<int>(duplicateFeature.size()), context.data()) == kErrInvalid);
    Require(entries == entriesBeforeDuplicate);
    Require(features == featuresBeforeDuplicate);

    Require(sceFaceTrackerRegisterUser(11, feature.data(), 16, context.data()) == 0);
    Require(entries[0] == 1 && ReadI32(entries.data() + 8) == 11);
    Require(entries[kUserEntryStride] == 1 && ReadI32(entries.data() + kUserEntryStride + 8) == 9);
    Require(std::memcmp(features.data() + kFeatureStride, second.data(), second.size()) == 0);

    Require(sceFaceTrackerUnregisterUser(7, context.data()) == kErrNotFound);
    Require(sceFaceTrackerUnregisterUser(11, context.data()) == 0);
    Require(sceFaceTrackerRegisterUser(7, feature.data(), 16, context.data()) == 0);

    void* featureOut = nullptr;
    int featureSize = -1;
    Require(sceFaceTrackerGetUserFeature(99, &featureOut, &featureSize, context.data()) == kErrNotFound);
    Require(featureOut == nullptr && featureSize == -1);
    Require(sceFaceTrackerGetUserFeature(7, &featureOut, &featureSize, context.data()) == 0);
    Require(featureOut == static_cast<void*>(features.data()));
    Require(featureSize == 0x4100);
    Require(std::memcmp(features.data(), feature.data(), 16) == 0);

    WritePtr(context.data() + kUserDb + kUserDbEntries, reinterpret_cast<void*>(std::uintptr_t{0x10}));
    errno = 71;
    Require(sceFaceTrackerRegisterUser(12, feature.data(), 16, context.data()) == kErrInvalid && errno == 71);
    Require(sceFaceTrackerUnregisterUser(7, context.data()) == kErrInvalid && errno == 71);
    Require(sceFaceTrackerGetUserFeature(7, &featureOut, &featureSize, context.data()) == kErrInvalid && errno == 71);

    WritePtr(context.data() + kUserDb + kUserDbEntries, entries.data());
    Require(sceFaceTrackerUnregisterUser(7, context.data()) == 0);
    WritePtr(context.data() + kUserDb + kUserDbFeatures, reinterpret_cast<void*>(std::uintptr_t{0x10}));
    errno = 71;
    Require(sceFaceTrackerRegisterUser(12, feature.data(), 16, context.data()) == kErrInvalid && errno == 71);
    Require(entries[0] == 0);
    Require(sceFaceTrackerUnregisterUser(9, context.data()) == kErrInvalid && errno == 71);

    std::vector<std::uint8_t> retryContext(kContextSize, 0);
    retryContext[kInitFlag] = 1;
    std::vector<std::uint8_t> retryEntries(2 * kUserEntryStride, 0);
    std::vector<std::uint8_t> retryFeatures(2 * kFeatureStride, 0);
    WritePtr(retryContext.data() + kUserDb + kUserDbEntries, retryEntries.data());
    WritePtr(retryContext.data() + kUserDb + kUserDbFeatures, retryFeatures.data());
    WriteI32(retryContext.data() + kUserDb + kUserDbCount, 2);
    WriteI32(retryContext.data() + kTrackCount, 0);
    Require(sceFaceTrackerRegisterUser(31, feature.data(), 16, retryContext.data()) == 0);
    WritePtr(retryContext.data() + kUserDb + kUserDbFeatures, reinterpret_cast<void*>(std::uintptr_t{0x10}));
    errno = 71;
    Require(sceFaceTrackerUnregisterUser(31, retryContext.data()) == kErrInvalid && errno == 71);
    Require(retryEntries[0] == 1 && ReadI32(retryEntries.data() + 8) == 31);
    WritePtr(retryContext.data() + kUserDb + kUserDbFeatures, retryFeatures.data());
    Require(sceFaceTrackerUnregisterUser(31, retryContext.data()) == 0);
    Require(retryEntries[0] == 0 && ReadI32(retryEntries.data() + 4) == -1 && ReadI32(retryEntries.data() + 8) == -1);

    SplitPage trackPage;
    std::uint8_t* const record = trackPage.FirstEnd() - (kRecordUserId + 2);
    std::int32_t trackUser = 32;
    std::memcpy(record + kRecordUserId, &trackUser, sizeof(trackUser));
    trackPage.SetSecondWritable(false);
    WriteI32(retryContext.data() + kTrackCount, 1);
    WritePtr(retryContext.data() + kTrackBase, record);
    Require(sceFaceTrackerRegisterUser(32, feature.data(), 16, retryContext.data()) == 0);
    errno = 71;
    Require(sceFaceTrackerUnregisterUser(32, retryContext.data()) == kErrInvalid && errno == 71);
    Require(retryEntries[0] == 1 && ReadI32(retryEntries.data() + 8) == 32 && ReadI32(record + kRecordUserId) == 32);
    trackPage.SetSecondWritable(true);
    WriteI32(record + kRecordUserId, 32);
    Require(sceFaceTrackerUnregisterUser(32, retryContext.data()) == 0);
    Require(retryEntries[0] == 0 && ReadI32(record + kRecordUserId) == -1);

    Require(sceFaceTrackerRegisterUser(33, feature.data(), 16, retryContext.data()) == 0);
    WriteI32(record + kRecordUserId, 33);
    WritePtr(retryContext.data() + kTrackBase, reinterpret_cast<void*>(std::uintptr_t{0x10}));
    errno = 71;
    Require(sceFaceTrackerUnregisterUser(33, retryContext.data()) == kErrInvalid && errno == 71);
    Require(retryEntries[0] == 1 && ReadI32(retryEntries.data() + 8) == 33);
    WritePtr(retryContext.data() + kTrackBase, record);
    Require(sceFaceTrackerUnregisterUser(33, retryContext.data()) == 0);
    Require(retryEntries[0] == 0 && ReadI32(record + kRecordUserId) == -1);

    std::vector<std::uint8_t> guardContext(kContextSize, 0);
    guardContext[kInitFlag] = 1;
    SplitPage split;
    auto* const guardEntry = split.FirstEnd() - 4;
    const std::array<std::uint8_t, kUserEntryStride> original{};
    std::memcpy(guardEntry, original.data(), original.size());
    split.SetSecondWritable(false);
    WritePtr(guardContext.data() + kUserDb + kUserDbEntries, guardEntry);
    WritePtr(guardContext.data() + kUserDb + kUserDbFeatures, features.data());
    WriteI32(guardContext.data() + kUserDb + kUserDbCount, 1);
    errno = 71;
    Require(sceFaceTrackerRegisterUser(21, feature.data(), 16, guardContext.data()) == kErrInvalid && errno == 71);
    Require(std::memcmp(guardEntry, original.data(), original.size()) == 0);
    split.SetSecondWritable(true);
    Require(sceFaceTrackerRegisterUser(21, feature.data(), 16, guardContext.data()) == 0);
    Require(guardEntry[0] == 1 && ReadI32(guardEntry + 8) == 21);
    return 0;
}
