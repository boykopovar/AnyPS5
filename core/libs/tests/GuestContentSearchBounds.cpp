#include "prx/libSceContentSearch/include/Api.hpp"
#include "prx/libSceContentSearch/include/InventoryExports.hpp"
#include "ProcessParametersFixture.hpp"
#include "SceTypes.hpp"
#include "tests/GuardedBuffer.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrInvalidArgument = static_cast<int>(0x809D1003u);
constexpr std::uint8_t kSentinel = 0xA5;
alignas(16) std::array<std::byte, 0x40> processParameters{};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "ContentSearch bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    template <typename T>
    T* ExactEnd() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T));
    }

    template <typename T>
    T* Straddle(std::size_t width = sizeof(T), std::size_t overlap = 1) const {
        return reinterpret_cast<T*>(base + pageSize - width + overlap);
    }

    std::byte* Guard() const {
        return base + pageSize;
    }

    std::byte* BytesFromEnd(std::size_t bytesBeforeGuard) const {
        return base + pageSize - bytesBeforeGuard;
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();
    std::uint8_t fill = kSentinel;

    explicit ReadOnlyPage(std::uint8_t byteFill = kSentinel) : fill(byteFill) {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, fill, pageSize);
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    template <typename T>
    T* As() const {
        return reinterpret_cast<T*>(base);
    }

    bool IsIntact(std::size_t bytes) const {
        for (std::size_t i = 0; i < bytes; ++i) {
            if (static_cast<std::uint8_t>(base[i]) != fill) return false;
        }
        return true;
    }

    ~ReadOnlyPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
};

}

int main() {
    const std::uint64_t processSize = processParameters.size();
    const std::uint32_t processMagic = 0x4942524f;
    const std::uint32_t sdkVersion = 0x06500000;
    std::memcpy(processParameters.data(), &processSize, sizeof(processSize));
    std::memcpy(processParameters.data() + 8, &processMagic, sizeof(processMagic));
    std::memcpy(processParameters.data() + 0x10, &sdkVersion, sizeof(sdkVersion));
    Require(ProcessParametersFixture::Install(processParameters.data(), processParameters.size()));

    const GuardSpan span;
    const ReadOnlyPage roPage;

    Require(sceContentSearchInit(nullptr) == kErrInvalidArgument);
    Require(sceContentSearchInit(reinterpret_cast<const ContentSearchInitParam*>(span.Guard())) == kErrInvalidArgument);
    Require(sceContentSearchInit(span.Straddle<ContentSearchInitParam>()) == kErrInvalidArgument);
    auto* exactInit = span.ExactEnd<ContentSearchInitParam>();
    *exactInit = {3 * 1024 * 1024};
    Require(sceContentSearchInit(exactInit) == 0);

    std::uint64_t avContentId = 0;
    unsigned char validEvent[12] = {0x1D, 0x00, 0x00, 0x10, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11};
    Require(sceContentSearchGetContentIdByAvContentCreatedEvent(nullptr, &avContentId) == kErrInvalidArgument);
    Require(sceContentSearchGetContentIdByAvContentCreatedEvent(span.Guard(), &avContentId) == kErrInvalidArgument);
    Require(sceContentSearchGetContentIdByAvContentCreatedEvent(span.BytesFromEnd(11), &avContentId) == kErrInvalidArgument);
    std::byte* exactEvent = span.BytesFromEnd(12);
    std::memcpy(exactEvent, validEvent, 12);
    Require(sceContentSearchGetContentIdByAvContentCreatedEvent(exactEvent, nullptr) == kErrInvalidArgument);
    Require(sceContentSearchGetContentIdByAvContentCreatedEvent(exactEvent, reinterpret_cast<std::uint64_t*>(span.Guard())) == kErrInvalidArgument);
    Require(sceContentSearchGetContentIdByAvContentCreatedEvent(exactEvent, span.Straddle<std::uint64_t>()) == kErrInvalidArgument);
    Require(sceContentSearchGetContentIdByAvContentCreatedEvent(exactEvent, roPage.As<std::uint64_t>()) == kErrInvalidArgument);
    Require(roPage.IsIntact(sizeof(std::uint64_t)));
    auto* exactAvOut = span.ExactEnd<std::uint64_t>();
    *exactAvOut = 0;
    Require(sceContentSearchGetContentIdByAvContentCreatedEvent(validEvent, exactAvOut) == 0);
    Require(*exactAvOut == 0x1122334455667788u);
    avContentId = 0;
    std::memcpy(exactEvent, validEvent, 12);
    Require(sceContentSearchGetContentIdByAvContentCreatedEvent(exactEvent, &avContentId) == 0);
    Require(avContentId == 0x1122334455667788u);

    ContentSearchColumnValue photo{8, 1};
    ContentSearchContentColumn column{3, 0, &photo, 2};
    ContentSearchContentColumnSet columnSet{&column, 1, 2};
    ContentSearchContentOrderByCondition orderBy{4, 0};
    unsigned char infos[64]{};
    std::int64_t count = -1;
    std::int64_t size = -1;
    std::int64_t updateId = -1;

    Require(sceContentSearchGetContentLastUpdateId(nullptr) == kErrInvalidArgument);
    Require(sceContentSearchGetContentLastUpdateId(reinterpret_cast<std::int64_t*>(span.Guard())) == kErrInvalidArgument);
    Require(sceContentSearchGetContentLastUpdateId(span.Straddle<std::int64_t>()) == kErrInvalidArgument);
    Require(sceContentSearchGetContentLastUpdateId(roPage.As<std::int64_t>()) == kErrInvalidArgument);
    Require(roPage.IsIntact(sizeof(std::int64_t)));
    auto* exactUpdate = span.ExactEnd<std::int64_t>();
    *exactUpdate = 99;
    Require(sceContentSearchGetContentLastUpdateId(exactUpdate) == 0);
    Require(*exactUpdate == 0);

    Require(sceContentSearchGetApplicationLastUpdateId(nullptr) == kErrInvalidArgument);
    Require(sceContentSearchGetApplicationLastUpdateId(reinterpret_cast<std::int64_t*>(span.Guard())) == kErrInvalidArgument);
    Require(sceContentSearchGetApplicationLastUpdateId(span.Straddle<std::int64_t>()) == kErrInvalidArgument);
    Require(sceContentSearchGetApplicationLastUpdateId(roPage.As<std::int64_t>()) == kErrInvalidArgument);
    Require(roPage.IsIntact(sizeof(std::int64_t)));
    *exactUpdate = 99;
    Require(sceContentSearchGetApplicationLastUpdateId(exactUpdate) == 0);
    Require(*exactUpdate == 0);

    Require(sceContentSearchGetMyApplicationIndex(nullptr) == kErrInvalidArgument);
    Require(sceContentSearchGetMyApplicationIndex(reinterpret_cast<std::int32_t*>(span.Guard())) == kErrInvalidArgument);
    Require(sceContentSearchGetMyApplicationIndex(span.Straddle<std::int32_t>()) == kErrInvalidArgument);
    Require(sceContentSearchGetMyApplicationIndex(roPage.As<std::int32_t>()) == kErrInvalidArgument);
    Require(roPage.IsIntact(sizeof(std::int32_t)));

    Require(sceContentSearchGetNumOfContent(reinterpret_cast<const ContentSearchContentColumnSet*>(span.Guard()), 1, &count, &updateId) == kErrInvalidArgument);
    Require(sceContentSearchGetNumOfContent(span.Straddle<ContentSearchContentColumnSet>(), 1, &count, &updateId) == kErrInvalidArgument);
    auto* twoElementSets = reinterpret_cast<ContentSearchContentColumnSet*>(span.Guard() - sizeof(ContentSearchContentColumnSet) - 4);
    std::memcpy(twoElementSets, &columnSet, sizeof(columnSet));
    Require(sceContentSearchGetNumOfContent(twoElementSets, 2, &count, &updateId) == kErrInvalidArgument);

    auto* twoCols = reinterpret_cast<ContentSearchContentColumn*>(span.Guard() - sizeof(ContentSearchContentColumn) - 4);
    std::memcpy(twoCols, &column, sizeof(column));
    ContentSearchContentColumnSet twoColsSet{twoCols, 2, 2};
    Require(sceContentSearchGetTotalContentSize(&twoColsSet, 1, &size, &updateId) == kErrInvalidArgument);

    auto* twoOrders = reinterpret_cast<ContentSearchContentOrderByCondition*>(span.Guard() - sizeof(ContentSearchContentOrderByCondition) - 4);
    std::memcpy(twoOrders, &orderBy, sizeof(orderBy));
    Require(sceContentSearchSearchContent(&columnSet, 1, twoOrders, 2, 0, 1, &count, infos, &updateId) == kErrInvalidArgument);
    Require(sceContentSearchGetNumOfApplication(&columnSet, 1, twoOrders, 2, &count, &updateId) == kErrInvalidArgument);

    for (std::int64_t* badOut : {
             reinterpret_cast<std::int64_t*>(span.Guard()),
             span.Straddle<std::int64_t>(),
             roPage.As<std::int64_t>()}) {
        count = -1;
        updateId = -1;
        Require(sceContentSearchSearchContent(nullptr, 0, nullptr, 0, 0, 1, badOut, infos, &updateId) == kErrInvalidArgument);
        Require(updateId == -1);
        count = -1;
        updateId = -1;
        Require(sceContentSearchSearchContent(nullptr, 0, nullptr, 0, 0, 1, &count, infos, badOut) == kErrInvalidArgument);
        Require(count == -1);
        Require(sceContentSearchGetTotalContentSize(nullptr, 0, badOut, &updateId) == kErrInvalidArgument);
        Require(sceContentSearchGetTotalContentSize(nullptr, 0, &size, badOut) == kErrInvalidArgument);
        Require(sceContentSearchGetNumOfContent(nullptr, 0, badOut, &updateId) == kErrInvalidArgument);
        Require(sceContentSearchGetNumOfContent(nullptr, 0, &count, badOut) == kErrInvalidArgument);
        count = -1;
        updateId = -1;
        Require(sceContentSearchGetNumOfApplication(nullptr, 0, nullptr, 0, badOut, &updateId) == kErrInvalidArgument);
        Require(updateId == -1);
        count = -1;
        updateId = -1;
        Require(sceContentSearchGetNumOfApplication(nullptr, 0, nullptr, 0, &count, badOut) == kErrInvalidArgument);
        Require(count == -1);
        Require(sceContentSearchSearchApplication(nullptr, 0, nullptr, 0, nullptr, 0, 0, 1, badOut, infos, &updateId) == kErrInvalidArgument);
        Require(sceContentSearchSearchApplication(nullptr, 0, nullptr, 0, nullptr, 0, 0, 1, &count, infos, badOut) == kErrInvalidArgument);
    }
    Require(roPage.IsIntact(sizeof(std::int64_t)));

    {
        struct DualOutputCase {
            bool searchContent;
            bool valid;
            bool firstBad;
            bool secondBad;
            bool firstReadOnly;
            bool secondReadOnly;
            bool firstNoAccess;
            bool secondNoAccess;
            bool firstStraddle;
            bool secondStraddle;
            bool firstExactEnd;
            bool secondExactEnd;
        };
        const DualOutputCase cases[] = {
            {true, true, false, false, false, false, false, false, false, false, false, false},
            {true, true, false, false, false, false, false, false, false, false, true, true},
            {true, false, true, false, false, false, false, false, false, false, false, false},
            {true, false, false, true, false, false, false, false, false, false, false, false},
            {true, false, false, false, true, false, false, false, false, false, false, false},
            {true, false, false, false, false, true, false, false, false, false, false, false},
            {true, false, false, false, false, false, true, false, false, false, false, false},
            {true, false, false, false, false, false, false, true, false, false, false, false},
            {true, false, false, false, false, false, false, false, true, false, false, false},
            {true, false, false, false, false, false, false, false, false, true, false, false},
            {false, true, false, false, false, false, false, false, false, false, false, false},
            {false, true, false, false, false, false, false, false, false, false, true, true},
            {false, false, true, false, false, false, false, false, false, false, false, false},
            {false, false, false, true, false, false, false, false, false, false, false, false},
            {false, false, false, false, true, false, false, false, false, false, false, false},
            {false, false, false, false, false, true, false, false, false, false, false, false},
            {false, false, false, false, false, false, true, false, false, false, false, false},
            {false, false, false, false, false, false, false, true, false, false, false, false},
            {false, false, false, false, false, false, false, false, true, false, false, false},
            {false, false, false, false, false, false, false, false, false, true, false, false},
        };
        for (const DualOutputCase& testCase : cases) {
            GuardedBuffer firstGuard;
            GuardedBuffer secondGuard;
            std::int64_t firstLocal = -1;
            std::int64_t secondLocal = -1;
            std::int64_t* firstOut = &firstLocal;
            std::int64_t* secondOut = &secondLocal;
            if (testCase.firstExactEnd) {
                firstOut = firstGuard.At<std::int64_t>(1);
                *firstOut = -1;
            }
            if (testCase.secondExactEnd) {
                secondOut = secondGuard.At<std::int64_t>(1);
                *secondOut = -1;
            }
            if (testCase.firstStraddle) firstOut = reinterpret_cast<std::int64_t*>(firstGuard.At<unsigned char>(sizeof(std::int64_t) - 1));
            if (testCase.secondStraddle) secondOut = reinterpret_cast<std::int64_t*>(secondGuard.At<unsigned char>(sizeof(std::int64_t) - 1));
            if (testCase.firstReadOnly) {
                firstOut = firstGuard.At<std::int64_t>(1);
                *firstOut = -1;
                firstGuard.ReadOnly();
            }
            if (testCase.secondReadOnly) {
                secondOut = secondGuard.At<std::int64_t>(1);
                *secondOut = -1;
                secondGuard.ReadOnly();
            }
            if (testCase.firstNoAccess) {
                firstOut = firstGuard.At<std::int64_t>(1);
                firstGuard.NoAccess();
            }
            if (testCase.secondNoAccess) {
                secondOut = secondGuard.At<std::int64_t>(1);
                secondGuard.NoAccess();
            }
            if (testCase.firstBad) firstOut = reinterpret_cast<std::int64_t*>(0x10);
            if (testCase.secondBad) secondOut = reinterpret_cast<std::int64_t*>(0x10);
            errno = 71;
            const int result = testCase.searchContent
                ? sceContentSearchSearchContent(nullptr, 0, nullptr, 0, 0, 1, firstOut, infos, secondOut)
                : sceContentSearchGetNumOfApplication(nullptr, 0, nullptr, 0, firstOut, secondOut);
            Require(errno == 71);
            if (testCase.valid) {
                Require(result == 0);
                Require(*firstOut == 0 && *secondOut == 0);
            } else {
                Require(result == kErrInvalidArgument);
                if (!testCase.firstBad && !testCase.firstReadOnly && !testCase.firstNoAccess && !testCase.firstStraddle) {
                    Require(*firstOut == -1);
                }
                if (!testCase.secondBad && !testCase.secondReadOnly && !testCase.secondNoAccess && !testCase.secondStraddle) {
                    Require(*secondOut == -1);
                }
                if (testCase.secondReadOnly) Require(*secondOut == -1);
                if (testCase.firstReadOnly) Require(*firstOut == -1);
            }
        }
    }

    auto* exactPrimary = span.ExactEnd<std::int64_t>();
    auto* prevSecondary = exactPrimary - 1;
    *exactPrimary = 55;
    *prevSecondary = 77;
    Require(sceContentSearchSearchContent(nullptr, 0, nullptr, 0, 0, 1, exactPrimary, infos, prevSecondary) == 0);
    Require(*exactPrimary == 0 && *prevSecondary == 0);
    *exactPrimary = 55;
    *prevSecondary = 77;
    Require(sceContentSearchGetTotalContentSize(nullptr, 0, exactPrimary, prevSecondary) == 0);
    Require(*exactPrimary == 0 && *prevSecondary == 0);
    *exactPrimary = 55;
    *prevSecondary = 77;
    Require(sceContentSearchGetNumOfContent(nullptr, 0, exactPrimary, prevSecondary) == 0);
    Require(*exactPrimary == 0 && *prevSecondary == 0);
    *exactPrimary = 55;
    *prevSecondary = 77;
    Require(sceContentSearchGetNumOfApplication(nullptr, 0, nullptr, 0, exactPrimary, prevSecondary) == 0);
    Require(*exactPrimary == 0 && *prevSecondary == 0);
    *exactPrimary = 55;
    *prevSecondary = 77;
    Require(sceContentSearchSearchApplication(nullptr, 0, nullptr, 0, nullptr, 0, 0, 1, exactPrimary, infos, prevSecondary) < 0);
    Require(*exactPrimary == 0 && *prevSecondary == 0);

    Require(sceContentSearchTerm() == 0);
    return 0;
}
