#include "prx/libSceNpCommon/include/Api.hpp"
#include "prx/libSceNpManager/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include "SceTypes.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int InvalidArgument = static_cast<int>(0x80550003u);
constexpr int OutOfMemory = static_cast<int>(0x80550005u);
constexpr int SignedOut = static_cast<int>(0x80550006u);
constexpr int UserNotFound = static_cast<int>(0x80550007u);
constexpr int InvalidSize = static_cast<int>(0x80550011u);
constexpr int InitialUserId = 0x10000000;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "NpManager bounds check failed at line %u\n", location.line());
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
    std::size_t writablePages = 1;

    explicit GuardSpan(std::size_t pages = 1) : writablePages(pages) {
        const std::size_t totalBytes = (writablePages + 1) * pageSize;
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, totalBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + writablePages * pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, totalBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + writablePages * pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, (writablePages + 1) * pageSize);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    std::size_t WritableBytes() const {
        return writablePages * pageSize;
    }

    template <typename T>
    T* ExactEnd() const {
        return reinterpret_cast<T*>(base + WritableBytes() - sizeof(T));
    }

    template <typename T>
    T* CrossingGuard(std::size_t spillBytes = 1) const {
        return reinterpret_cast<T*>(base + WritableBytes() - sizeof(T) + spillBytes);
    }

    void* TailRaw(std::size_t size, std::size_t spillBytes = 0) const {
        return base + WritableBytes() - size + spillBytes;
    }

    void FillWritable(unsigned char byte = 0xA5) const {
        std::memset(base, byte, WritableBytes());
    }
};

struct ReadOnlySpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    ReadOnlySpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        std::memset(region, 0, pageSize);
        std::uint64_t size = 0x38;
        std::int32_t userId = InitialUserId;
        std::uint64_t features = 1;
        std::memcpy(region, &size, sizeof(size));
        std::memcpy(static_cast<std::byte*>(region) + 8, &userId, sizeof(userId));
        std::memcpy(static_cast<std::byte*>(region) + 16, &features, sizeof(features));
        DWORD oldProtect = 0;
        Require(VirtualProtect(region, pageSize, PAGE_READONLY, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        std::memset(region, 0, pageSize);
        std::uint64_t size = 0x38;
        std::int32_t userId = InitialUserId;
        std::uint64_t features = 1;
        std::memcpy(region, &size, sizeof(size));
        std::memcpy(static_cast<std::byte*>(region) + 8, &userId, sizeof(userId));
        std::memcpy(static_cast<std::byte*>(region) + 16, &features, sizeof(features));
        Require(mprotect(region, pageSize, PROT_READ) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~ReadOnlySpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlySpan(const ReadOnlySpan&) = delete;
    ReadOnlySpan& operator=(const ReadOnlySpan&) = delete;

    template <typename T>
    T* As() const {
        return reinterpret_cast<T*>(base);
    }
};

template <typename Call>
int CallPreservingErrno(Call call) {
    errno = 71;
    const int result = call();
    Require(errno == 71);
    return result;
}

void TestScalarOutputBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    const int reqId = sceNpCreateRequest();
    Require(reqId > 0);

    guard.FillWritable();
    std::uint32_t* exactU32 = guard.ExactEnd<std::uint32_t>();
    Require(sceNpGetState(InitialUserId, exactU32) == 0 && *exactU32 == 1);
    Require(CallPreservingErrno([&] { return sceNpGetState(InitialUserId, guard.CrossingGuard<std::uint32_t>()); }) == InvalidArgument);
    Require(CallPreservingErrno([&] { return sceNpGetState(InitialUserId, ro.As<std::uint32_t>()); }) == InvalidArgument);

    guard.FillWritable();
    Require(sceNpGetNpReachabilityState(InitialUserId, exactU32) == 0 && *exactU32 == 0);
    Require(CallPreservingErrno([&] { return sceNpGetNpReachabilityState(InitialUserId, guard.CrossingGuard<std::uint32_t>()); }) == InvalidArgument);
    Require(CallPreservingErrno([&] { return sceNpGetNpReachabilityState(InitialUserId, ro.As<std::uint32_t>()); }) == InvalidArgument);

    guard.FillWritable();
    Require(sceNpGetGamePresenceStatusA(InitialUserId, exactU32) == 0 && *exactU32 == 0);
    Require(sceNpGetGamePresenceStatusA(InitialUserId, guard.CrossingGuard<std::uint32_t>()) == InvalidArgument);
    Require(sceNpGetGamePresenceStatusA(InitialUserId, ro.As<std::uint32_t>()) == InvalidArgument);

    guard.FillWritable();
    bool* exactBool = guard.ExactEnd<bool>();
    *exactBool = true;
    Require(sceNpHasSignedUp(InitialUserId, exactBool) == 0 && *exactBool == false);
    Require(CallPreservingErrno([&] { return sceNpHasSignedUp(InitialUserId, guard.CrossingGuard<bool>()); }) == InvalidArgument);
    Require(CallPreservingErrno([&] { return sceNpHasSignedUp(InitialUserId, ro.As<bool>()); }) == InvalidArgument);

    guard.FillWritable();
    std::int32_t* exactI32 = guard.ExactEnd<std::int32_t>();
    *exactI32 = 99;
    Require(sceNpManagerIntGetAccountType(InitialUserId, exactI32) == SignedOut && *exactI32 == 0);
    Require(CallPreservingErrno([&] { return sceNpManagerIntGetAccountType(InitialUserId, guard.CrossingGuard<std::int32_t>()); }) == InvalidArgument);
    Require(CallPreservingErrno([&] { return sceNpManagerIntGetAccountType(InitialUserId, ro.As<std::int32_t>()); }) == InvalidArgument);

    guard.FillWritable();
    std::uint8_t* exactU8 = guard.ExactEnd<std::uint8_t>();
    *exactU8 = 1;
    NpOnlineId validId{};
    Require(sceNpCheckNpAvailability(reqId, &validId, exactU8) == UserNotFound && *exactU8 == 0);
    std::uint8_t* oobU8 = reinterpret_cast<std::uint8_t*>(guard.base + guard.WritableBytes());
    Require(CallPreservingErrno([&] { return sceNpCheckNpAvailability(reqId, &validId, oobU8); }) == InvalidArgument);
    Require(CallPreservingErrno([&] { return sceNpCheckNpAvailability(reqId, &validId, ro.As<std::uint8_t>()); }) == InvalidArgument);

    NpCreateAsyncRequestParameter asyncParam{};
    constexpr std::uint64_t asyncParamSize = 0x18;
    std::memcpy(asyncParam.opaque, &asyncParamSize, sizeof(asyncParamSize));
    const int asyncReqId = sceNpCreateAsyncRequest(&asyncParam);
    Require(asyncReqId > 0);

    guard.FillWritable();
    int* exactRes = guard.ExactEnd<int>();
    Require(sceNpPollAsync(asyncReqId, exactRes) == 0 && *exactRes == SignedOut);
    Require(CallPreservingErrno([&] { return sceNpPollAsync(asyncReqId, guard.CrossingGuard<int>()); }) == InvalidArgument);
    Require(CallPreservingErrno([&] { return sceNpPollAsync(asyncReqId, ro.As<int>()); }) == InvalidArgument);

    guard.FillWritable();
    *exactRes = 0;
    Require(sceNpWaitAsync(asyncReqId, exactRes) == 0 && *exactRes == SignedOut);
    Require(CallPreservingErrno([&] { return sceNpWaitAsync(asyncReqId, guard.CrossingGuard<int>()); }) == InvalidArgument);
    Require(CallPreservingErrno([&] { return sceNpWaitAsync(asyncReqId, ro.As<int>()); }) == InvalidArgument);

    Require(sceNpDeleteRequest(asyncReqId) == 0);
    Require(sceNpDeleteRequest(reqId) == 0);
}

void TestStructAndFixedBufferBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    guard.FillWritable();
    auto* exactOnlineId = guard.ExactEnd<NpOnlineId>();
    std::uint32_t status = 99;
    std::uint64_t accountId = 99;
    Require(sceNpGetGamePresenceStatus(exactOnlineId, &status) == 0 && status == 0);
    Require(sceNpGetGamePresenceStatus(ro.As<NpOnlineId>(), &status) == 0 && status == 0);
    Require(CallPreservingErrno([&] { return sceNpGetGamePresenceStatus(guard.CrossingGuard<NpOnlineId>(), &status); }) == InvalidArgument);
    Require(sceNpGetAccountId(exactOnlineId, &accountId) == SignedOut);
    Require(CallPreservingErrno([&] { return sceNpGetAccountId(guard.CrossingGuard<NpOnlineId>(), &accountId); }) == InvalidArgument);

    guard.FillWritable();
    Require(sceNpGetGamePresenceStatus(exactOnlineId, guard.CrossingGuard<std::uint32_t>()) == InvalidArgument);
    Require(sceNpGetGamePresenceStatus(exactOnlineId, ro.As<std::uint32_t>()) == InvalidArgument);

    guard.FillWritable();
    void* exactEnv = guard.TailRaw(0x18, 0);
    Require(sceNpManagerIntGetNpEnv(exactEnv) == SignedOut);
    for (std::size_t i = 0; i < 0x18; ++i) {
        Require(static_cast<unsigned char>(static_cast<std::byte*>(exactEnv)[i]) == 0);
    }
    Require(CallPreservingErrno([&] { return sceNpManagerIntGetNpEnv(guard.TailRaw(0x18, 1)); }) == InvalidArgument);
    Require(CallPreservingErrno([&] { return sceNpManagerIntGetNpEnv(ro.As<void>()); }) == InvalidArgument);

    guard.FillWritable();
    void* exactSandbox = guard.TailRaw(0x50, 0);
    Require(sceNpGetSandboxInfo(exactSandbox) == 0);
    Require(std::strcmp(static_cast<const char*>(exactSandbox), "RETAIL") == 0);
    Require(std::strcmp(static_cast<const char*>(exactSandbox) + 0x28, "LIVE") == 0);
    Require(sceNpGetSandboxInfo(guard.TailRaw(0x50, 1)) == InvalidArgument);
    Require(sceNpGetSandboxInfo(ro.As<void>()) == InvalidArgument);
}

void TestPremiumParameterAndUriBounds(const GuardSpan& guard, const GuardSpan& multiGuard, const ReadOnlySpan& ro) {
    const int reqId = sceNpCreateRequest();
    Require(reqId > 0);

    guard.FillWritable();
    void* exactParam = guard.TailRaw(0x38, 0);
    std::memset(exactParam, 0, 0x38);
    std::uint64_t size = 0x38;
    std::int32_t userId = InitialUserId;
    std::uint64_t features = 1;
    std::memcpy(exactParam, &size, sizeof(size));
    std::memcpy(static_cast<std::byte*>(exactParam) + 8, &userId, sizeof(userId));
    std::memcpy(static_cast<std::byte*>(exactParam) + 16, &features, sizeof(features));

    NpCheckPremiumResult premiumResult{};
    Require(sceNpCheckPremium(reqId, static_cast<const NpCheckPremiumParameter*>(exactParam), &premiumResult) == SignedOut);
    Require(sceNpCheckPremium(reqId, ro.As<NpCheckPremiumParameter>(), &premiumResult) == SignedOut);
    Require(sceNpNotifyPremiumFeature(exactParam) == 0);
    Require(sceNpNotifyPremiumFeature(ro.As<void>()) == 0);

    void* cross38 = guard.TailRaw(0x38, 1);
    std::memset(cross38, 0, 0x37);
    std::memcpy(cross38, &size, sizeof(size));
    std::memcpy(static_cast<std::byte*>(cross38) + 8, &userId, sizeof(userId));
    std::memcpy(static_cast<std::byte*>(cross38) + 16, &features, sizeof(features));
    Require(CallPreservingErrno([&] {
        return sceNpCheckPremium(reqId, static_cast<const NpCheckPremiumParameter*>(cross38), &premiumResult);
    }) == InvalidArgument);
    Require(CallPreservingErrno([&] {
        return sceNpCheckPremium(reqId, static_cast<const NpCheckPremiumParameter*>(guard.TailRaw(8, 1)), &premiumResult);
    }) == InvalidArgument);
    Require(CallPreservingErrno([&] { return sceNpNotifyPremiumFeature(cross38); }) == InvalidArgument);

    void* wrongSizeParam = guard.TailRaw(0x38, 0);
    size = 0x30;
    std::memcpy(wrongSizeParam, &size, sizeof(size));
    Require(sceNpNotifyPremiumFeature(wrongSizeParam) == InvalidSize);

    std::array<char, 64> authOut{};
    guard.FillWritable('a');
    char* uriAtEnd = reinterpret_cast<char*>(guard.base + guard.WritableBytes() - 16);
    uriAtEnd[15] = '\0';
    Require(sceNpManagerIntGetAuthorizationCodeWithPsnoUri(reqId, InitialUserId, uriAtEnd, 0, authOut.data(), authOut.size()) == SignedOut);

    guard.FillWritable('b');
    Require(CallPreservingErrno([&] {
        return sceNpManagerIntGetAuthorizationCodeWithPsnoUri(reqId, InitialUserId, uriAtEnd, 0, authOut.data(), authOut.size());
    }) == InvalidArgument);

    multiGuard.FillWritable('c');
    const char* longUri = reinterpret_cast<const char*>(multiGuard.base);
    Require(CallPreservingErrno([&] {
        return sceNpManagerIntGetAuthorizationCodeWithPsnoUri(reqId, InitialUserId, longUri, 0, authOut.data(), authOut.size());
    }) == OutOfMemory);

    Require(sceNpDeleteRequest(reqId) == 0);
}

struct ContentRestrictionFields {
    std::uint64_t size;
    std::int8_t defaultAgeRestriction;
    std::uint8_t padding[3];
    std::int32_t ageRestrictionCount;
    const void* ageRestrictions;
};
static_assert(sizeof(ContentRestrictionFields) == 0x18);

bool FaultsAsGuestFault(const NpContentRestriction* restriction) {
    try {
        static_cast<void>(sceNpSetContentRestriction(restriction));
    } catch (const std::runtime_error& error) {
        return std::string(error.what()).starts_with("sceNpSetContentRestriction called with an input the console module faults on");
    }
    return false;
}

void TestContentRestrictionGuestReads(const GuardSpan& guard) {
    const std::uint8_t ages[8]{};
    ContentRestrictionFields valid{sizeof(ContentRestrictionFields), 12, {}, 2, ages};

    guard.FillWritable();
    auto* exact = guard.ExactEnd<ContentRestrictionFields>();
    *exact = valid;
    Require(sceNpSetContentRestriction(reinterpret_cast<const NpContentRestriction*>(exact)) == 0);

    errno = 71;
    Require(FaultsAsGuestFault(reinterpret_cast<const NpContentRestriction*>(0x10)));
    Require(errno == 71);

    errno = 71;
    Require(FaultsAsGuestFault(reinterpret_cast<const NpContentRestriction*>(guard.base + guard.WritableBytes())));
    Require(errno == 71);

    guard.FillWritable();
    auto* crossing = guard.CrossingGuard<ContentRestrictionFields>();
    std::memcpy(crossing, &valid, sizeof(valid) - 1);
    errno = 71;
    Require(FaultsAsGuestFault(reinterpret_cast<const NpContentRestriction*>(crossing)));
    Require(errno == 71);

    guard.FillWritable();
    auto* sizeOnly = reinterpret_cast<std::uint64_t*>(guard.base + guard.WritableBytes() - sizeof(std::uint64_t));
    *sizeOnly = sizeof(ContentRestrictionFields) + 8;
    Require(sceNpSetContentRestriction(reinterpret_cast<const NpContentRestriction*>(sizeOnly)) == InvalidSize);

    *sizeOnly = sizeof(ContentRestrictionFields);
    errno = 71;
    Require(FaultsAsGuestFault(reinterpret_cast<const NpContentRestriction*>(sizeOnly)));
    Require(errno == 71);

    guard.FillWritable();
    auto* readOnlyFields = guard.ExactEnd<ContentRestrictionFields>();
    *readOnlyFields = valid;
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(guard.base, guard.WritableBytes(), PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(guard.base, guard.WritableBytes(), PROT_READ) == 0);
#endif
    errno = 71;
    Require(sceNpSetContentRestriction(reinterpret_cast<const NpContentRestriction*>(readOnlyFields)) == 0);
    Require(errno == 71);
#ifdef _WIN32
    Require(VirtualProtect(guard.base, guard.WritableBytes(), PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(guard.base, guard.WritableBytes(), PROT_READ | PROT_WRITE) == 0);
#endif
}

struct TicketReleaseRecord {
    void* pointer;
    int calls;
};

void APS5_VABI ReleaseTicketData(void* pointer, void* context) {
    auto* record = static_cast<TicketReleaseRecord*>(context);
    record->pointer = pointer;
    record->calls += 1;
    errno = 99;
}

void TestTicketClearWritableAndReadOnly() {
    TicketReleaseRecord writableRecord{};
    NpAllocatorEx writableAllocator{};
    writableAllocator.allocator.release = ReleaseTicketData;
    writableAllocator.allocator.context = &writableRecord;
    std::uint8_t writablePayload[4]{};
    NpTicketObject writableTicket{};
    writableTicket.context = &writableAllocator;
    writableTicket.data = writablePayload;
    writableTicket.size = sizeof(writablePayload);
    errno = 71;
    _ZN3sce2np8NpTicket5ClearEv(&writableTicket);
    Require(errno == 71);
    Require(writableRecord.calls == 1 && writableRecord.pointer == writablePayload);
    Require(writableTicket.data == nullptr && writableTicket.size == 0);
    errno = 71;
    _ZN3sce2np8NpTicket5ClearEv(&writableTicket);
    Require(errno == 71);
    Require(writableRecord.calls == 1);
    Require(writableTicket.data == nullptr && writableTicket.size == 0);

    TicketReleaseRecord record{};
    NpAllocatorEx allocator{};
    allocator.allocator.release = ReleaseTicketData;
    allocator.allocator.context = &record;
    std::uint8_t payload[4]{};
    const std::size_t pageSize = PageSize();
#ifdef _WIN32
    void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(region != nullptr);
#else
    void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(region != MAP_FAILED);
#endif
    auto* ticket = static_cast<NpTicketObject*>(region);
    *ticket = {};
    ticket->context = &allocator;
    ticket->data = payload;
    ticket->size = sizeof(payload);
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(region, pageSize, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(region, pageSize, PROT_READ) == 0);
#endif
    errno = 71;
    _ZN3sce2np8NpTicket5ClearEv(ticket);
    Require(errno == 71);
    Require(record.calls == 0);
    Require(ticket->data == payload && ticket->size == sizeof(payload));
    errno = 71;
    _ZN3sce2np8NpTicket5ClearEv(ticket);
    Require(errno == 71);
    Require(record.calls == 0);
    Require(ticket->data == payload && ticket->size == sizeof(payload));
#ifdef _WIN32
    Require(VirtualProtect(region, pageSize, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(region, pageSize, PROT_READ | PROT_WRITE) == 0);
#endif
    errno = 71;
    _ZN3sce2np8NpTicket5ClearEv(ticket);
    Require(errno == 71);
    Require(record.calls == 1 && record.pointer == payload);
    Require(ticket->data == nullptr && ticket->size == 0);
#ifdef _WIN32
    Require(VirtualFree(region, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(region, pageSize) == 0);
#endif
}

}

int main() {
    GuardSpan guard(1);
    GuardSpan multiGuard(3);
    ReadOnlySpan ro;
    TestScalarOutputBounds(guard, ro);
    TestStructAndFixedBufferBounds(guard, ro);
    TestPremiumParameterAndUriBounds(guard, multiGuard, ro);
    TestContentRestrictionGuestReads(guard);
    TestTicketClearWritableAndReadOnly();
    return 0;
}
