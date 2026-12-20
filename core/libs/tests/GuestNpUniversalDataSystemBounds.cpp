#include "prx/libSceNpUniversalDataSystem/include/Api.hpp"
#include "SceTypes.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int kErrInvalidArg = static_cast<int>(0x80553102u);
constexpr int kErrInvalidEventName = static_cast<int>(0x8055310Du);
constexpr int kErrNullObject = static_cast<int>(0x80553119u);
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "NpUniversalDataSystem bounds check failed at line %u\n", location.line());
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

    char* BytesFromEnd(std::size_t bytesBeforeGuard) const {
        return reinterpret_cast<char*>(base + pageSize - bytesBeforeGuard);
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    ReadOnlyPage() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
#endif
        std::memset(base, kSentinel, pageSize);
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
    }

    bool IsIntact(std::size_t bytes) const {
        for (std::size_t i = 0; i < bytes; ++i) {
            if (static_cast<std::uint8_t>(base[i]) != kSentinel) return false;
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

void CheckSystemAndHandles(const GuardSpan& span, const ReadOnlyPage& ro) {
    auto* straddleInit = span.Straddle<NpUniversalDataSystemInitParam>();
    Require(sceNpUniversalDataSystemInitialize(straddleInit) == kErrInvalidArg);

    auto* exactInit = span.ExactEnd<NpUniversalDataSystemInitParam>();
    *exactInit = {sizeof(NpUniversalDataSystemInitParam), 0x10000};
    Require(sceNpUniversalDataSystemInitialize(exactInit) == 0);

    auto* exactMem = span.ExactEnd<NpUniversalDataSystemMemoryStat>();
    std::memset(exactMem, 0x5A, sizeof(NpUniversalDataSystemMemoryStat));
    Require(sceNpUniversalDataSystemGetMemoryStat(exactMem) == 0);
    Require(exactMem->pool_size == 0);
    Require(sceNpUniversalDataSystemGetMemoryStat(span.Straddle<NpUniversalDataSystemMemoryStat>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemGetMemoryStat(reinterpret_cast<NpUniversalDataSystemMemoryStat*>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(NpUniversalDataSystemMemoryStat)));

    auto* exactStorage = span.ExactEnd<NpUniversalDataSystemStorageStat>();
    std::memset(exactStorage, 0x5A, sizeof(NpUniversalDataSystemStorageStat));
    Require(sceNpUniversalDataSystemGetStorageStat(0, exactStorage) == 0);
    Require(exactStorage->in_events == 0);
    Require(sceNpUniversalDataSystemGetStorageStat(0, span.Straddle<NpUniversalDataSystemStorageStat>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemGetStorageStat(0, reinterpret_cast<NpUniversalDataSystemStorageStat*>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(NpUniversalDataSystemStorageStat)));

    int* exactCtx = span.ExactEnd<int>();
    *exactCtx = -1;
    Require(sceNpUniversalDataSystemCreateContext(exactCtx, 1, 0, 0) == 0);
    Require(*exactCtx >= 0);
    Require(sceNpUniversalDataSystemDestroyContext(*exactCtx) == 0);

    errno = EBUSY;
    Require(sceNpUniversalDataSystemCreateContext(span.Straddle<int>(), 1, 0, 0) == kErrInvalidArg);
    Require(errno == EBUSY);
    errno = EBUSY;
    Require(sceNpUniversalDataSystemCreateContext(reinterpret_cast<int*>(ro.base), 1, 0, 0) == kErrInvalidArg);
    Require(errno == EBUSY);
    Require(ro.IsIntact(sizeof(int)));

    int* exactHandle = span.ExactEnd<int>();
    *exactHandle = -1;
    Require(sceNpUniversalDataSystemCreateHandle(exactHandle) == 0);
    Require(sceNpUniversalDataSystemDestroyHandle(*exactHandle) == 0);
    Require(sceNpUniversalDataSystemCreateHandle(span.Straddle<int>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemCreateHandle(reinterpret_cast<int*>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(int)));
}

void CheckPropertiesAndEvents(const GuardSpan& span, const ReadOnlyPage& ro) {
    auto** exactObjOut = span.ExactEnd<NpUniversalDataSystemEventPropertyObject*>();
    *exactObjOut = nullptr;
    Require(sceNpUniversalDataSystemCreateEventPropertyObject(exactObjOut) == 0);
    NpUniversalDataSystemEventPropertyObject* obj = *exactObjOut;
    Require(obj != nullptr);
    Require(sceNpUniversalDataSystemCreateEventPropertyObject(span.Straddle<NpUniversalDataSystemEventPropertyObject*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemCreateEventPropertyObject(reinterpret_cast<NpUniversalDataSystemEventPropertyObject**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    auto** exactArrOut = span.ExactEnd<NpUniversalDataSystemEventPropertyArray*>();
    *exactArrOut = nullptr;
    Require(sceNpUniversalDataSystemCreateEventPropertyArray(exactArrOut) == 0);
    NpUniversalDataSystemEventPropertyArray* arr = *exactArrOut;
    Require(arr != nullptr);
    Require(sceNpUniversalDataSystemCreateEventPropertyArray(span.Straddle<NpUniversalDataSystemEventPropertyArray*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemCreateEventPropertyArray(reinterpret_cast<NpUniversalDataSystemEventPropertyArray**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    Require(sceNpUniversalDataSystemEventPropertyObjectSetObject(obj, "o", nullptr, exactObjOut) == 0);
    Require(*exactObjOut != nullptr);
    Require(sceNpUniversalDataSystemEventPropertyObjectSetObject(obj, "o_bad", nullptr, span.Straddle<NpUniversalDataSystemEventPropertyObject*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemEventPropertyObjectSetObject(obj, "o_ro", nullptr, reinterpret_cast<NpUniversalDataSystemEventPropertyObject**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    Require(sceNpUniversalDataSystemEventPropertyObjectSetArray(obj, "a", nullptr, exactArrOut) == 0);
    Require(*exactArrOut != nullptr);
    Require(sceNpUniversalDataSystemEventPropertyObjectSetArray(obj, "a_bad", nullptr, span.Straddle<NpUniversalDataSystemEventPropertyArray*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemEventPropertyObjectSetArray(obj, "a_ro", nullptr, reinterpret_cast<NpUniversalDataSystemEventPropertyArray**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    Require(sceNpUniversalDataSystemEventPropertyArraySetObject(arr, nullptr, exactObjOut) == 0);
    Require(*exactObjOut != nullptr);
    Require(sceNpUniversalDataSystemEventPropertyArraySetObject(arr, nullptr, span.Straddle<NpUniversalDataSystemEventPropertyObject*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemEventPropertyArraySetObject(arr, nullptr, reinterpret_cast<NpUniversalDataSystemEventPropertyObject**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    Require(sceNpUniversalDataSystemEventPropertyArraySetArray(arr, nullptr, exactArrOut) == 0);
    Require(*exactArrOut != nullptr);
    Require(sceNpUniversalDataSystemEventPropertyArraySetArray(arr, nullptr, span.Straddle<NpUniversalDataSystemEventPropertyArray*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemEventPropertyArraySetArray(arr, nullptr, reinterpret_cast<NpUniversalDataSystemEventPropertyArray**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    char* unterminatedName = span.BytesFromEnd(4);
    std::memcpy(unterminatedName, "ABCD", 4);
    NpUniversalDataSystemEvent* unusedEvent = nullptr;
    Require(sceNpUniversalDataSystemCreateEvent(unterminatedName, nullptr, &unusedEvent, nullptr) == kErrInvalidEventName);

    constexpr char kEvtName[] = "_BoundsEvent";
    char* exactName = span.BytesFromEnd(sizeof(kEvtName));
    std::memcpy(exactName, kEvtName, sizeof(kEvtName));

    NpUniversalDataSystemEventPropertyObject nonLiveObject{};
    NpUniversalDataSystemEvent* rejectedEvent = nullptr;
    Require(sceNpUniversalDataSystemCreateEvent(exactName, &nonLiveObject, &rejectedEvent, nullptr) == kErrNullObject);
    Require(rejectedEvent == nullptr);

    Require(sceNpUniversalDataSystemCreateEvent(exactName, nullptr, span.Straddle<NpUniversalDataSystemEvent*>(), nullptr) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemCreateEvent(exactName, nullptr, reinterpret_cast<NpUniversalDataSystemEvent**>(ro.base), nullptr) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    NpUniversalDataSystemEvent* tmpEvent = nullptr;
    Require(sceNpUniversalDataSystemCreateEvent(exactName, nullptr, &tmpEvent, span.Straddle<NpUniversalDataSystemEventPropertyObject*>()) == kErrInvalidArg);
    Require(tmpEvent == nullptr);
    Require(sceNpUniversalDataSystemCreateEvent(exactName, nullptr, &tmpEvent, reinterpret_cast<NpUniversalDataSystemEventPropertyObject**>(ro.base)) == kErrInvalidArg);
    Require(tmpEvent == nullptr);
    Require(ro.IsIntact(sizeof(void*)));

    NpUniversalDataSystemEvent* exactEvent = nullptr;
    Require(sceNpUniversalDataSystemCreateEvent(exactName, obj, &exactEvent, nullptr) == 0);
    Require(exactEvent != nullptr);

    std::size_t* exactSize = span.ExactEnd<std::size_t>();
    *exactSize = 0;
    errno = EDOM;
    Require(sceNpUniversalDataSystemEventEstimateSize(exactEvent, exactSize) == 0);
    Require(errno == EDOM && *exactSize > 0);
    errno = EDOM;
    Require(sceNpUniversalDataSystemEventEstimateSize(exactEvent, span.Straddle<std::size_t>()) == kErrInvalidArg);
    Require(errno == EDOM);
    errno = EDOM;
    Require(sceNpUniversalDataSystemEventEstimateSize(exactEvent, reinterpret_cast<std::size_t*>(ro.base)) == kErrInvalidArg);
    Require(errno == EDOM);
    Require(ro.IsIntact(sizeof(std::size_t)));

    constexpr std::size_t kBufWidth = 8;
    char* exactBuf = span.BytesFromEnd(kBufWidth);
    std::memset(exactBuf, 0, kBufWidth);
    *exactSize = 0;
    errno = EDOM;
    Require(sceNpUniversalDataSystemEventToString(exactEvent, exactBuf, kBufWidth, exactSize) == 0);
    Require(errno == EDOM && *exactSize >= kBufWidth);

    char* straddleBuf = span.BytesFromEnd(kBufWidth - 1);
    errno = EDOM;
    Require(sceNpUniversalDataSystemEventToString(exactEvent, straddleBuf, kBufWidth, nullptr) == kErrInvalidArg);
    Require(errno == EDOM);
    errno = EDOM;
    Require(sceNpUniversalDataSystemEventToString(exactEvent, reinterpret_cast<char*>(ro.base), kBufWidth, nullptr) == kErrInvalidArg);
    Require(errno == EDOM);
    Require(ro.IsIntact(kBufWidth));

    errno = EDOM;
    Require(sceNpUniversalDataSystemEventToString(exactEvent, nullptr, 0, span.Straddle<std::size_t>()) == kErrInvalidArg);
    Require(errno == EDOM);
    errno = EDOM;
    Require(sceNpUniversalDataSystemEventToString(exactEvent, nullptr, 0, reinterpret_cast<std::size_t*>(ro.base)) == kErrInvalidArg);
    Require(errno == EDOM);
    Require(ro.IsIntact(sizeof(std::size_t)));

    Require(sceNpUniversalDataSystemDestroyEvent(exactEvent) == 0);
    Require(sceNpUniversalDataSystemDestroyEventPropertyArray(arr) == 0);
    Require(sceNpUniversalDataSystemDestroyEventPropertyObject(obj) == 0);
}

void CheckInternalRecords(const GuardSpan& span, const ReadOnlyPage& ro) {
    Require(sceNpUniversalDataSystemIntInitialize(span.Straddle<NpUniversalDataSystemIntInitParam>()) == kErrInvalidArg);

    std::uint8_t scratchMem[16] = {};
    auto* exactIntInit = span.ExactEnd<NpUniversalDataSystemIntInitParam>();
    *exactIntInit = {sizeof(NpUniversalDataSystemIntInitParam), scratchMem};
    Require(sceNpUniversalDataSystemIntInitialize(exactIntInit) == 0);

    void** exactRecOut = span.ExactEnd<void*>();
    *exactRecOut = nullptr;
    Require(sceNpUniversalDataSystemIntCreateRecordArray(exactRecOut) == 0);
    void* recArr = *exactRecOut;
    Require(recArr != nullptr);
    Require(sceNpUniversalDataSystemIntCreateRecordArray(span.Straddle<void*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemIntCreateRecordArray(reinterpret_cast<void**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    *exactRecOut = nullptr;
    Require(sceNpUniversalDataSystemIntCreateRecordObject(exactRecOut) == 0);
    void* recObj = *exactRecOut;
    Require(recObj != nullptr);
    Require(sceNpUniversalDataSystemIntCreateRecordObject(span.Straddle<void*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemIntCreateRecordObject(reinterpret_cast<void**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    *exactRecOut = nullptr;
    Require(sceNpUniversalDataSystemIntCreateRecordData("rec", exactRecOut) == 0);
    void* recData = *exactRecOut;
    Require(recData != nullptr);
    Require(sceNpUniversalDataSystemIntCreateRecordData("rec", span.Straddle<void*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemIntCreateRecordData("rec", reinterpret_cast<void**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    Require(sceNpUniversalDataSystemIntRecordArraySetObject(recArr, recObj, exactRecOut) == 0);
    Require(*exactRecOut != nullptr);
    Require(sceNpUniversalDataSystemIntRecordArraySetObject(recArr, recObj, span.Straddle<void*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemIntRecordArraySetObject(recArr, recObj, reinterpret_cast<void**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    Require(sceNpUniversalDataSystemIntRecordArraySetArray(recArr, recArr, exactRecOut) == 0);
    Require(*exactRecOut != nullptr);
    Require(sceNpUniversalDataSystemIntRecordArraySetArray(recArr, recArr, span.Straddle<void*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemIntRecordArraySetArray(recArr, recArr, reinterpret_cast<void**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    Require(sceNpUniversalDataSystemIntRecordObjectSetObject(recObj, "co", recObj, exactRecOut) == 0);
    Require(*exactRecOut != nullptr);
    Require(sceNpUniversalDataSystemIntRecordObjectSetObject(recObj, "co_bad", recObj, span.Straddle<void*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemIntRecordObjectSetObject(recObj, "co_ro", recObj, reinterpret_cast<void**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    Require(sceNpUniversalDataSystemIntRecordObjectSetArray(recObj, "ca", recArr, exactRecOut) == 0);
    Require(*exactRecOut != nullptr);
    Require(sceNpUniversalDataSystemIntRecordObjectSetArray(recObj, "ca_bad", recArr, span.Straddle<void*>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemIntRecordObjectSetArray(recObj, "ca_ro", recArr, reinterpret_cast<void**>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(void*)));

    std::size_t* exactEst = span.ExactEnd<std::size_t>();
    *exactEst = 0;
    Require(sceNpUniversalDataSystemIntRecordDataEstimateSize(recData, exactEst) == 0);
    Require(*exactEst > 0);
    Require(sceNpUniversalDataSystemIntRecordDataEstimateSize(recData, span.Straddle<std::size_t>()) == kErrInvalidArg);
    Require(sceNpUniversalDataSystemIntRecordDataEstimateSize(recData, reinterpret_cast<std::size_t*>(ro.base)) == kErrInvalidArg);
    Require(ro.IsIntact(sizeof(std::size_t)));

    Require(sceNpUniversalDataSystemIntDestroyRecordData(recData) == 0);
    Require(sceNpUniversalDataSystemIntDestroyRecordObject(recObj) == 0);
    Require(sceNpUniversalDataSystemIntDestroyRecordArray(recArr) == 0);
    Require(sceNpUniversalDataSystemIntTerminate() == 0);
}

}

int main() {
    GuardSpan span;
    ReadOnlyPage ro;

    CheckSystemAndHandles(span, ro);
    CheckPropertiesAndEvents(span, ro);
    CheckInternalRecords(span, ro);

    Require(sceNpUniversalDataSystemTerminate() == 0);
    return 0;
}
