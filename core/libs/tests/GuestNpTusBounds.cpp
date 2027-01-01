#include "prx/libSceNpTus/include/Api.hpp"
#include "ProcessParametersFixture.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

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

constexpr int SIGNED_OUT = static_cast<int>(0x80550006);
constexpr int INVALID_ARGUMENT = static_cast<int>(0x80550704);
constexpr int TOO_MANY_OBJECTS = static_cast<int>(0x80550706);
constexpr int ABORTED = static_cast<int>(0x80550707);
constexpr int INSUFFICIENT_ARGUMENT = static_cast<int>(0x8055070C);
constexpr int INVALID_ID = static_cast<int>(0x8055070E);
constexpr int INVALID_TYPE = static_cast<int>(0x80550711);
constexpr int INVALID_ALIGNMENT = static_cast<int>(0x80550714);
constexpr int TOO_MANY_SLOTID = static_cast<int>(0x80550718);
constexpr int TOO_MANY_NPID = static_cast<int>(0x80550719);

constexpr std::uint32_t INVALID_SERVICE_LABEL = 0xFFFFFFFFu;
constexpr std::size_t MAX_TITLE_CONTEXTS = 32;
constexpr std::size_t MAX_REQUESTS = 256;
constexpr int MAX_SLOTS = 64;
constexpr int MAX_USERS = 101;
constexpr int MAX_FRIENDS = 100;
constexpr std::int32_t TSS_MAX_SLOT_ID = 15;
constexpr std::uint64_t TSS_MAX_SIZE = 64u * 1024u;
constexpr std::uint64_t VARIABLE_ENTRY_SIZE = 0x78u;
constexpr std::uint64_t DATA_STATUS_ENTRY_SIZE = 0x1F0u;
constexpr std::uint64_t DATA_STATUS_ENTRY_SIZE_LONG = 0x210u;

struct FriendsOptParam {
    std::uint64_t size;
    std::uint32_t* startSerialRank;
    std::uint32_t* hits;
};

struct TssGetDataOptParam {
    std::uint64_t size;
    std::uint64_t* offset;
    std::uint64_t* lastByte;
    void* ifParam;
};

void RequireImpl(bool ok, const char* expr, int line) {
    if (ok) return;
    std::fprintf(stderr, "GuestNpTusBounds failure at line %d: %s\n", line, expr);
    std::abort();
}

#define Require(expr) RequireImpl(static_cast<bool>(expr), #expr, __LINE__)

struct GuardPagePair {
    std::uint8_t* base = nullptr;
    std::size_t pageSize = 0;

    GuardPagePair() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = static_cast<std::size_t>(info.dwPageSize);
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        std::memset(base, 0, pageSize * 2);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long sysPage = sysconf(_SC_PAGESIZE);
        Require(sysPage > 0);
        pageSize = static_cast<std::size_t>(sysPage);
        void* mem = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mem != MAP_FAILED);
        base = static_cast<std::uint8_t*>(mem);
        std::memset(base, 0, pageSize * 2);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardPagePair() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardPagePair(const GuardPagePair&) = delete;
    GuardPagePair& operator=(const GuardPagePair&) = delete;

    std::uint8_t* PageEnd() const {
        return base + pageSize;
    }
};

NpOnlineId MakeOnlineId(const char* name) {
    NpOnlineId id{};
    std::strncpy(id.data, name, sizeof(id.data) - 1);
    return id;
}

NpId MakeNpId(const char* name) {
    NpId id{};
    id.handle = MakeOnlineId(name);
    return id;
}

void CheckFinishedSignedOut(int req) {
    int result = 0;
    Require(sceNpTusWaitAsync(req, &result) == 0);
    Require(result == SIGNED_OUT);
}

void CheckTitleContextBoundaries() {
    NpId npId = MakeNpId("tus-bounds-user");
    const std::uint8_t titleId[16]{1};
    const std::uint8_t titleSecret[128]{2};

    Require(sceNpTssCreateNpTitleCtx(0, nullptr) == INSUFFICIENT_ARGUMENT);
    Require(sceNpTssCreateNpTitleCtx(INVALID_SERVICE_LABEL, &npId) == INVALID_ARGUMENT);
    Require(sceNpTusCreateTitleCtx(nullptr, titleSecret, &npId) == INSUFFICIENT_ARGUMENT);
    Require(sceNpTusCreateTitleCtx(titleId, nullptr, &npId) == INSUFFICIENT_ARGUMENT);
    Require(sceNpTusCreateTitleCtx(titleId, titleSecret, nullptr) == INSUFFICIENT_ARGUMENT);

    std::array<int, MAX_TITLE_CONTEXTS> contexts{};
    for (std::size_t i = 0; i < MAX_TITLE_CONTEXTS; ++i) {
        int ctx = 0;
        switch (i % 5) {
            case 0: ctx = sceNpTusCreateNpTitleCtxA(0, 1); break;
            case 1: ctx = sceNpTusCreateNpTitleCtx(0, &npId); break;
            case 2: ctx = sceNpTssCreateNpTitleCtxA(0, 1); break;
            case 3: ctx = sceNpTssCreateNpTitleCtx(0, &npId); break;
            default: ctx = sceNpTusCreateTitleCtx(titleId, titleSecret, &npId); break;
        }
        Require(ctx > 0);
        contexts[i] = ctx;
    }

    Require(sceNpTusCreateNpTitleCtxA(0, 1) == TOO_MANY_OBJECTS);
    Require(sceNpTusCreateNpTitleCtx(0, &npId) == TOO_MANY_OBJECTS);
    Require(sceNpTssCreateNpTitleCtxA(0, 1) == TOO_MANY_OBJECTS);
    Require(sceNpTssCreateNpTitleCtx(0, &npId) == TOO_MANY_OBJECTS);
    Require(sceNpTusCreateTitleCtx(titleId, titleSecret, &npId) == TOO_MANY_OBJECTS);

    Require(sceNpTusDeleteNpTitleCtx(contexts[17]) == 0);
    Require(sceNpTusDeleteNpTitleCtx(contexts[17]) == INVALID_ID);
    contexts[17] = sceNpTssCreateNpTitleCtx(0, &npId);
    Require(contexts[17] > 0);
    Require(sceNpTusCreateTitleCtx(titleId, titleSecret, &npId) == TOO_MANY_OBJECTS);

    for (const int ctx : contexts) {
        Require(sceNpTusDeleteNpTitleCtx(ctx) == 0);
    }
    Require(sceNpTusDeleteNpTitleCtx(0) == INVALID_ID);
    Require(sceNpTusDeleteNpTitleCtx(-1) == INVALID_ID);
}

void CheckRequestLifecycleAndSettings() {
    NpId npId = MakeNpId("tus-req-user");
    const std::uint8_t titleId[16]{3};
    const std::uint8_t titleSecret[128]{4};
    const int ctxA = sceNpTusCreateNpTitleCtxA(0, 1);
    const int ctxB = sceNpTssCreateNpTitleCtx(0, &npId);
    const int ctxC = sceNpTusCreateTitleCtx(titleId, titleSecret, &npId);
    Require(ctxA > 0 && ctxB > 0 && ctxC > 0);

    std::array<int, MAX_REQUESTS> reqs{};
    for (std::size_t i = 0; i < MAX_REQUESTS; ++i) {
        const int owner = (i % 3 == 0) ? ctxA : ((i % 3 == 1) ? ctxB : ctxC);
        reqs[i] = sceNpTusCreateRequest(owner);
        Require(reqs[i] > 0);
    }
    Require(sceNpTusCreateRequest(ctxA) == TOO_MANY_OBJECTS);
    Require(sceNpTusCreateRequest(ctxB) == TOO_MANY_OBJECTS);
    Require(sceNpTusCreateRequest(ctxC) == TOO_MANY_OBJECTS);

    const int req = reqs[0];
    int pollRes = 0x12345678;
    Require(sceNpTusPollAsync(req, &pollRes) == 1);
    Require(pollRes == 0x12345678);
    Require(sceNpTusPollAsync(req, nullptr) == 1);
    Require(sceNpTusWaitAsync(req, &pollRes) == INVALID_ARGUMENT);
    Require(pollRes == 0x12345678);
    Require(sceNpTusWaitAsync(req, nullptr) == INVALID_ARGUMENT);

    Require(sceNpTusAbortRequest(req) == 0);
    Require(sceNpTusWaitAsync(req, &pollRes) == INVALID_ARGUMENT);
    Require(sceNpTusPollAsync(req, &pollRes) == 1);

    std::int32_t slotZero = 0;
    std::uint8_t varBuf[256]{};
    Require(sceNpTusGetMultiSlotVariableAAsync(req, 1, &slotZero, varBuf, sizeof(varBuf), 1, nullptr) == 0);
    Require(sceNpTusPollAsync(req, nullptr) == 0);
    Require(sceNpTusPollAsync(req, &pollRes) == 0);
    Require(pollRes == ABORTED);
    pollRes = 0;
    Require(sceNpTusWaitAsync(req, nullptr) == 0);
    Require(sceNpTusWaitAsync(req, &pollRes) == 0);
    Require(pollRes == ABORTED);

    const int fresh = reqs[1];
    Require(sceNpTusSetTimeout(fresh, 0, 0, 0, 0, 0) == 0);
    Require(sceNpTusSetTimeout(fresh, 0, 1000000, 10000000, 10000000, 10000000) == 0);
    Require(sceNpTusSetTimeout(fresh, -1, 0, 0, 0, 0) == INVALID_ARGUMENT);
    Require(sceNpTusSetTimeout(fresh, 0, 999999, 0, 0, 0) == INVALID_ARGUMENT);
    Require(sceNpTusSetTimeout(fresh, 0, -1, 0, 0, 0) == INVALID_ARGUMENT);
    Require(sceNpTusSetTimeout(fresh, 0, 0, 9999999, 0, 0) == INVALID_ARGUMENT);
    Require(sceNpTusSetTimeout(fresh, 0, 0, 0, 9999999, 0) == INVALID_ARGUMENT);
    Require(sceNpTusSetTimeout(fresh, 0, 0, 0, 0, 9999999) == INVALID_ARGUMENT);
    Require(sceNpTusSetTimeout(req + 99999, -1, 0, 0, 0, 0) == INVALID_ARGUMENT);
    Require(sceNpTusSetTimeout(req + 99999, 0, 0, 0, 0, 0) == INVALID_ID);

    Require(sceNpTusChangeModeForOtherSaveDataOwners(fresh, 0) == 0);
    Require(sceNpTusChangeModeForOtherSaveDataOwners(fresh, 3) == 0);
    Require(sceNpTusChangeModeForOtherSaveDataOwners(fresh, 4) == INVALID_ARGUMENT);
    Require(sceNpTusChangeModeForOtherSaveDataOwners(req + 99999, 4) == INVALID_ARGUMENT);
    Require(sceNpTusChangeModeForOtherSaveDataOwners(req + 99999, 3) == INVALID_ID);

    Require(sceNpTusGetMultiSlotVariableAAsync(fresh, 1, &slotZero, varBuf, sizeof(varBuf), 1, nullptr) == 0);
    Require(sceNpTusPollAsync(fresh, nullptr) == 0);
    Require(sceNpTusPollAsync(fresh, &pollRes) == 0);
    Require(pollRes == SIGNED_OUT);
    Require(sceNpTusWaitAsync(fresh, nullptr) == 0);
    pollRes = 0;
    Require(sceNpTusWaitAsync(fresh, &pollRes) == 0);
    Require(pollRes == SIGNED_OUT);

    Require(sceNpTusDeleteRequest(req) == 0);
    Require(sceNpTusCreateRequest(ctxC) > 0);
    Require(sceNpTusDeleteRequest(req) == INVALID_ID);
    Require(sceNpTusAbortRequest(req) == INVALID_ID);
    Require(sceNpTusPollAsync(req, &pollRes) == INVALID_ID);
    Require(sceNpTusWaitAsync(req, &pollRes) == INVALID_ID);
    Require(sceNpTusSetTimeout(req, 0, 0, 0, 0, 0) == INVALID_ID);
    Require(sceNpTusChangeModeForOtherSaveDataOwners(req, 0) == INVALID_ID);

    Require(sceNpTusDeleteNpTitleCtx(ctxA) == 0);
    Require(sceNpTusDeleteNpTitleCtx(ctxB) == 0);
    Require(sceNpTusDeleteNpTitleCtx(ctxC) == 0);
}

void CheckSlotUserFriendsAndTssBounds() {
    const int ctx = sceNpTusCreateNpTitleCtxA(0, 1);
    const int req = sceNpTusCreateRequest(ctx);
    Require(ctx > 0 && req > 0);

    std::array<std::int32_t, MAX_SLOTS + 1> slots{};
    slots[0] = 0;
    slots[1] = 0x7FFFFFFF;
    std::array<std::int64_t, MAX_SLOTS + 1> setVals{};
    std::vector<std::uint8_t> bigBuf(static_cast<std::size_t>(MAX_USERS) * DATA_STATUS_ENTRY_SIZE_LONG + 256, 0x5Au);
    std::uint8_t dummyOpt = 0;

    Require(sceNpTusGetMultiSlotVariableA(req, 1, slots.data(), bigBuf.data(), bigBuf.size(), MAX_SLOTS, nullptr) == SIGNED_OUT);
    Require(sceNpTusSetMultiSlotVariableA(req, 1, slots.data(), setVals.data(), MAX_SLOTS, nullptr) == SIGNED_OUT);
    Require(sceNpTusDeleteMultiSlotVariableA(req, 1, slots.data(), MAX_SLOTS, nullptr) == SIGNED_OUT);
    Require(sceNpTusGetMultiSlotVariableAAsync(req, 1, slots.data(), bigBuf.data(), bigBuf.size(), MAX_SLOTS + 1, nullptr) == TOO_MANY_SLOTID);
    Require(sceNpTusGetMultiSlotVariableAAsync(req, 1, slots.data(), bigBuf.data(), bigBuf.size(), MAX_SLOTS + 1, &dummyOpt) == INVALID_ARGUMENT);
    Require(sceNpTusGetMultiSlotVariableAAsync(req, 1, nullptr, bigBuf.data(), bigBuf.size(), 1, &dummyOpt) == INSUFFICIENT_ARGUMENT);
    Require(sceNpTusDeleteMultiSlotDataAAsync(req, 1, slots.data(), MAX_SLOTS, nullptr) == 0);
    CheckFinishedSignedOut(req);
    Require(sceNpTusDeleteMultiSlotDataAAsync(req, 1, slots.data(), MAX_SLOTS + 1, nullptr) == TOO_MANY_SLOTID);
    Require(sceNpTusDeleteMultiSlotDataAAsync(req, 1, slots.data(), MAX_SLOTS + 1, &dummyOpt) == INVALID_ARGUMENT);
    Require(sceNpTusDeleteMultiSlotDataAAsync(req, 1, slots.data(), 0, nullptr) == INVALID_ARGUMENT);

    slots[MAX_SLOTS - 1] = -1;
    Require(sceNpTusGetMultiSlotVariableAAsync(req, 1, slots.data(), bigBuf.data(), bigBuf.size(), MAX_SLOTS, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusDeleteMultiSlotDataAAsync(req, 1, slots.data(), MAX_SLOTS, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusGetMultiSlotDataStatusAAsync(req, 1, slots.data(), bigBuf.data(), bigBuf.size(), MAX_SLOTS, nullptr) == INVALID_ARGUMENT);
    slots[MAX_SLOTS - 1] = 7;

    std::array<std::uint64_t, MAX_USERS + 1> accountIds{};
    std::array<NpOnlineId, MAX_USERS + 1> vUsers{};
    for (int i = 0; i <= MAX_USERS; ++i) {
        accountIds[static_cast<std::size_t>(i)] = static_cast<std::uint64_t>(i + 1);
        vUsers[static_cast<std::size_t>(i)] = MakeOnlineId("vuser");
    }

    Require(sceNpTusGetMultiUserDataStatusAAsync(req, accountIds.data(), 0, bigBuf.data(), bigBuf.size(), MAX_USERS, nullptr) == 0);
    CheckFinishedSignedOut(req);
    Require(sceNpTusGetMultiUserDataStatusAAsync(req, accountIds.data(), 0, bigBuf.data(), bigBuf.size(), MAX_USERS + 1, nullptr) == TOO_MANY_NPID);
    Require(sceNpTusGetMultiUserDataStatusAAsync(req, accountIds.data(), 0, bigBuf.data(), bigBuf.size(), 0, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusGetMultiUserDataStatusAAsync(req, accountIds.data(), -1, bigBuf.data(), bigBuf.size(), 1, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusGetMultiUserVariableAAsync(req, accountIds.data(), 0, bigBuf.data(), bigBuf.size(), MAX_USERS, nullptr) == 0);
    CheckFinishedSignedOut(req);
    Require(sceNpTusGetMultiUserVariableAAsync(req, accountIds.data(), 0, bigBuf.data(), bigBuf.size(), MAX_USERS + 1, nullptr) == TOO_MANY_NPID);

    Require(sceNpTusGetMultiUserDataStatusAVUserAsync(req, vUsers.data(), 0, bigBuf.data(), bigBuf.size(), MAX_USERS, nullptr) == 0);
    CheckFinishedSignedOut(req);
    Require(sceNpTusGetMultiUserVariableVUserAsync(req, vUsers.data(), 0, bigBuf.data(), bigBuf.size(), MAX_USERS, nullptr) == 0);
    CheckFinishedSignedOut(req);
    vUsers[MAX_USERS - 1] = NpOnlineId{};
    Require(sceNpTusGetMultiUserDataStatusAVUserAsync(req, vUsers.data(), 0, bigBuf.data(), bigBuf.size(), MAX_USERS, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusGetMultiUserVariableForCrossSaveVUserAsync(req, vUsers.data(), 0, bigBuf.data(), bigBuf.size(), MAX_USERS, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusGetMultiUserDataStatusVUserAsync(req, vUsers.data(), 0, bigBuf.data(), bigBuf.size(), MAX_USERS, nullptr) == INVALID_ARGUMENT);
    vUsers[MAX_USERS - 1] = MakeOnlineId("vuser");

    Require(sceNpTusGetFriendsVariableA(req, 0, 1, 1, bigBuf.data(), MAX_FRIENDS * VARIABLE_ENTRY_SIZE, MAX_FRIENDS, nullptr) == SIGNED_OUT);
    Require(sceNpTusGetFriendsVariableA(req, 0, 0, 4, bigBuf.data(), VARIABLE_ENTRY_SIZE, 1, nullptr) == SIGNED_OUT);
    Require(sceNpTusGetFriendsVariableForCrossSave(req, 0, 1, 0, bigBuf.data(), VARIABLE_ENTRY_SIZE, 1, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusGetFriendsVariableA(req, 0, 1, 5, bigBuf.data(), VARIABLE_ENTRY_SIZE, 1, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusGetFriendsVariableA(req, 0, 1, 1, bigBuf.data(), (MAX_FRIENDS + 1) * VARIABLE_ENTRY_SIZE, MAX_FRIENDS + 1, nullptr) == TOO_MANY_NPID);
    Require(sceNpTusGetFriendsVariableA(req, 0, 1, 1, bigBuf.data(), VARIABLE_ENTRY_SIZE - 1, 1, nullptr) == INVALID_ALIGNMENT);
    Require(sceNpTusGetFriendsVariableA(req, 0, 1, 1, bigBuf.data(), VARIABLE_ENTRY_SIZE + 1, 1, nullptr) == INVALID_ALIGNMENT);

    Require(sceNpTusGetFriendsDataStatusA(req, 0, 1, 1, bigBuf.data(), MAX_FRIENDS * DATA_STATUS_ENTRY_SIZE, MAX_FRIENDS, nullptr) == SIGNED_OUT);
    Require(sceNpTusGetFriendsDataStatusForCrossSave(req, 0, 0, 2, bigBuf.data(), MAX_FRIENDS * DATA_STATUS_ENTRY_SIZE_LONG, MAX_FRIENDS, nullptr) == SIGNED_OUT);
    Require(sceNpTusGetFriendsDataStatusA(req, 0, 0, 0, bigBuf.data(), DATA_STATUS_ENTRY_SIZE, 1, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusGetFriendsDataStatusA(req, 0, 0, 3, bigBuf.data(), DATA_STATUS_ENTRY_SIZE, 1, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusGetFriendsDataStatusA(req, 0, 0, 1, bigBuf.data(), DATA_STATUS_ENTRY_SIZE + 1, 1, nullptr) == INVALID_ALIGNMENT);
    Require(sceNpTusGetFriendsDataStatusA(req, 0, 0, 1, bigBuf.data(), (MAX_FRIENDS + 1) * DATA_STATUS_ENTRY_SIZE, MAX_FRIENDS + 1, nullptr) == TOO_MANY_NPID);

    std::uint32_t rank = 0;
    std::uint32_t hits = 0;
    FriendsOptParam friendsOpt{sizeof(FriendsOptParam) - 1, &rank, &hits};
    Require(sceNpTusGetFriendsVariableA(req, 0, 1, 1, bigBuf.data(), VARIABLE_ENTRY_SIZE, 1, &friendsOpt) == INVALID_ARGUMENT);

    std::uint8_t status24[0x18]{};
    std::uint8_t payload[64]{};
    std::uint64_t contentLength = 0;
    Require(sceNpTssGetData(req, TSS_MAX_SLOT_ID, status24, sizeof(status24), payload, sizeof(payload), nullptr) == SIGNED_OUT);
    Require(sceNpTssGetData(req, TSS_MAX_SLOT_ID + 1, status24, sizeof(status24), payload, sizeof(payload), nullptr) == INVALID_ARGUMENT);
    Require(sceNpTssGetData(req, -1, status24, sizeof(status24), payload, sizeof(payload), nullptr) == INVALID_ARGUMENT);
    Require(sceNpTssGetData(req, 0, status24, 0x17, payload, sizeof(payload), nullptr) == INVALID_ALIGNMENT);
    Require(sceNpTssGetData(req, 0, status24, 0x19, payload, sizeof(payload), nullptr) == INVALID_ALIGNMENT);
    Require(sceNpTssGetStorage(req, 0, payload, sizeof(payload), &contentLength, nullptr) == SIGNED_OUT);
    Require(sceNpTssGetStorage(req, -1, payload, sizeof(payload), &contentLength, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTssGetSmallStorage(req, payload, TSS_MAX_SIZE, &contentLength, nullptr) == SIGNED_OUT);
    Require(sceNpTssGetSmallStorage(req, payload, TSS_MAX_SIZE + 1, &contentLength, nullptr) == INVALID_ARGUMENT);

    TssGetDataOptParam badTssOpt{sizeof(TssGetDataOptParam) - 8, nullptr, nullptr, nullptr};
    Require(sceNpTssGetData(req, 0, status24, sizeof(status24), payload, sizeof(payload), &badTssOpt) == INVALID_ALIGNMENT);
    Require(sceNpTssGetStorage(req, 0, payload, sizeof(payload), &contentLength, &badTssOpt) == INVALID_ALIGNMENT);
    Require(sceNpTssGetSmallStorage(req, payload, 16, &contentLength, &badTssOpt) == INVALID_ALIGNMENT);

    const NpId targetNpId = MakeNpId("target");
    const NpOnlineId targetVUser = MakeOnlineId("vtarget");
    const NpOnlineId emptyVUser{};
    Require(sceNpTusSetDataA(req, 1, 0, 1, 1, payload, nullptr, 0, nullptr, nullptr, nullptr) == SIGNED_OUT);
    Require(sceNpTusSetDataA(req, 1, 0, 1, 2, payload, nullptr, 0, nullptr, nullptr, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusSetDataA(req, 1, 0, 1, 0, payload, nullptr, 0, nullptr, nullptr, nullptr) == INSUFFICIENT_ARGUMENT);
    Require(sceNpTusSetDataA(req, 1, 0, 1, 1, nullptr, nullptr, 0, nullptr, nullptr, nullptr) == INSUFFICIENT_ARGUMENT);
    Require(sceNpTusSetDataA(req, 1, -1, 1, 1, payload, nullptr, 0, nullptr, nullptr, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusSetDataA(req, 1, 0, 1, 1, payload, nullptr, 0, nullptr, nullptr, &dummyOpt) == INVALID_ARGUMENT);
    Require(sceNpTusSetDataAVUser(req, nullptr, 0, 1, 1, payload, nullptr, 0, nullptr, nullptr, nullptr) == INSUFFICIENT_ARGUMENT);
    Require(sceNpTusSetDataAVUser(req, &emptyVUser, 0, 1, 1, payload, nullptr, 0, nullptr, nullptr, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusSetDataAVUser(req, &targetVUser, 0, 1, 1, payload, nullptr, 0, nullptr, nullptr, nullptr) == SIGNED_OUT);
    Require(sceNpTusSetDataVUser(req, &emptyVUser, 0, 1, 1, payload, nullptr, 0, nullptr, nullptr, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusSetData(req, &targetNpId, 0, 1, 2, payload, nullptr, 0, nullptr, nullptr, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusSetData(req, &targetNpId, 0, 1, 1, payload, nullptr, 0, nullptr, nullptr, nullptr) == SIGNED_OUT);

    Require(sceNpTusTryAndSetVariableA(req, 1, 0, 1, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == SIGNED_OUT);
    Require(sceNpTusTryAndSetVariableA(req, 1, 0, 6, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == SIGNED_OUT);
    Require(sceNpTusTryAndSetVariableA(req, 1, 0, 0, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == INVALID_TYPE);
    Require(sceNpTusTryAndSetVariableA(req, 1, 0, 7, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == INVALID_TYPE);
    Require(sceNpTusTryAndSetVariableAVUser(req, &targetVUser, 0, 0, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == INVALID_TYPE);
    Require(sceNpTusTryAndSetVariableForCrossSave(req, 1, 0, 7, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == INVALID_TYPE);
    Require(sceNpTusTryAndSetVariableForCrossSaveVUser(req, &targetVUser, 0, 7, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == INVALID_TYPE);
    Require(sceNpTusTryAndSetVariable(req, &targetNpId, 0, 0, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusTryAndSetVariableVUser(req, &targetVUser, 0, 7, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusTryAndSetVariableVUser(req, &emptyVUser, 0, 1, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, nullptr) == INVALID_ARGUMENT);
    Require(sceNpTusTryAndSetVariableA(req, 1, 0, 1, 10, nullptr, nullptr, nullptr, nullptr, 0, nullptr) == INSUFFICIENT_ARGUMENT);
    Require(sceNpTusTryAndSetVariableA(req, 1, 0, 1, 10, nullptr, nullptr, nullptr, bigBuf.data(), 256, &dummyOpt) == INVALID_ARGUMENT);

    Require(sceNpTusDeleteNpTitleCtx(ctx) == 0);
}

void CheckGuardPageBoundaries() {
    GuardPagePair guard;
    std::uint8_t* const pageEnd = guard.PageEnd();
    const int ctx = sceNpTusCreateNpTitleCtxA(0, 1);
    const int req = sceNpTusCreateRequest(ctx);
    Require(ctx > 0 && req > 0);

    std::vector<std::uint8_t> outBuf(DATA_STATUS_ENTRY_SIZE_LONG * 4 + 256, 0x5Au);

    auto* const validFriendsOpt = reinterpret_cast<FriendsOptParam*>(pageEnd - sizeof(FriendsOptParam));
    *validFriendsOpt = FriendsOptParam{sizeof(FriendsOptParam), nullptr, nullptr};
    Require(sceNpTusGetFriendsVariableAAsync(req, 0, 1, 1, outBuf.data(), VARIABLE_ENTRY_SIZE, 1, validFriendsOpt) == 0);
    CheckFinishedSignedOut(req);

    auto* const straddleFriendsOpt = reinterpret_cast<FriendsOptParam*>(pageEnd - sizeof(FriendsOptParam) + 1);
    std::memmove(straddleFriendsOpt, validFriendsOpt, sizeof(FriendsOptParam) - 1);
    errno = 71;
    Require(sceNpTusGetFriendsVariableAAsync(req, 0, 1, 1, outBuf.data(), VARIABLE_ENTRY_SIZE, 1, straddleFriendsOpt) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTusGetFriendsDataStatusAAsync(req, 0, 1, 1, outBuf.data(), DATA_STATUS_ENTRY_SIZE, 1, pageEnd) == INVALID_ARGUMENT);
    Require(errno == 71);

    auto* const validTssOpt = reinterpret_cast<TssGetDataOptParam*>(pageEnd - sizeof(TssGetDataOptParam));
    *validTssOpt = TssGetDataOptParam{sizeof(TssGetDataOptParam), nullptr, nullptr, nullptr};
    std::uint8_t status24[0x18]{};
    std::uint8_t dataBuf[16]{};
    std::uint64_t contentLength = 0;
    Require(sceNpTssGetDataAsync(req, 0, status24, sizeof(status24), dataBuf, sizeof(dataBuf), validTssOpt) == 0);
    CheckFinishedSignedOut(req);

    auto* const straddleTssOpt = reinterpret_cast<TssGetDataOptParam*>(pageEnd - sizeof(TssGetDataOptParam) + 1);
    std::memmove(straddleTssOpt, validTssOpt, sizeof(TssGetDataOptParam) - 1);
    errno = 71;
    Require(sceNpTssGetDataAsync(req, 0, status24, sizeof(status24), dataBuf, sizeof(dataBuf), straddleTssOpt) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTssGetStorageAsync(req, 0, dataBuf, sizeof(dataBuf), &contentLength, straddleTssOpt) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTssGetSmallStorageAsync(req, dataBuf, sizeof(dataBuf), &contentLength, pageEnd) == INVALID_ARGUMENT);
    Require(errno == 71);

    auto* const validWaitOut = reinterpret_cast<int*>(pageEnd - sizeof(int));
    *validWaitOut = 0;
    Require(sceNpTusWaitAsync(req, validWaitOut) == 0);
    Require(*validWaitOut == SIGNED_OUT);
    *validWaitOut = 0;
    Require(sceNpTusPollAsync(req, validWaitOut) == 0);
    Require(*validWaitOut == SIGNED_OUT);

    auto* const straddleWaitOut = reinterpret_cast<int*>(pageEnd - sizeof(int) + 1);
    errno = 71;
    Require(sceNpTusWaitAsync(req, straddleWaitOut) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTusPollAsync(req, straddleWaitOut) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTusWaitAsync(req, reinterpret_cast<int*>(pageEnd)) == INVALID_ARGUMENT);
    Require(errno == 71);

    auto* const validSlots = reinterpret_cast<std::int32_t*>(pageEnd - static_cast<std::size_t>(MAX_SLOTS) * sizeof(std::int32_t));
    for (int i = 0; i < MAX_SLOTS; ++i) validSlots[i] = i;
    Require(sceNpTusGetMultiSlotVariableAAsync(req, 1, validSlots, outBuf.data(), outBuf.size(), MAX_SLOTS, nullptr) == 0);
    CheckFinishedSignedOut(req);
    Require(sceNpTusDeleteMultiSlotDataAAsync(req, 1, validSlots, MAX_SLOTS, nullptr) == 0);
    CheckFinishedSignedOut(req);

    auto* const straddleSlots = reinterpret_cast<std::int32_t*>(pageEnd - static_cast<std::size_t>(MAX_SLOTS) * sizeof(std::int32_t) + 2);
    for (int i = 0; i < MAX_SLOTS - 1; ++i) {
        std::int32_t v = i;
        std::memcpy(reinterpret_cast<std::uint8_t*>(straddleSlots) + static_cast<std::size_t>(i) * sizeof(std::int32_t), &v, sizeof(v));
    }
    std::memset(pageEnd - 2, 0, 2);
    errno = 71;
    Require(sceNpTusGetMultiSlotVariableAAsync(req, 1, straddleSlots, outBuf.data(), outBuf.size(), MAX_SLOTS, nullptr) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTusDeleteMultiSlotVariableAAsync(req, 1, straddleSlots, MAX_SLOTS, nullptr) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTusDeleteMultiSlotDataAAsync(req, 1, straddleSlots, MAX_SLOTS, nullptr) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTusGetMultiSlotDataStatusAAsync(req, 1, straddleSlots, outBuf.data(), outBuf.size(), MAX_SLOTS, nullptr) == INVALID_ARGUMENT);
    Require(errno == 71);

    auto* const singleVUserPageEdge = reinterpret_cast<NpOnlineId*>(pageEnd - 1);
    *reinterpret_cast<char*>(singleVUserPageEdge) = 'u';
    Require(sceNpTusSetDataAVUserAsync(req, singleVUserPageEdge, 0, 1, 1, dataBuf, nullptr, 0, nullptr, nullptr, nullptr) == 0);
    CheckFinishedSignedOut(req);

    const auto* const guardVUser = reinterpret_cast<const NpOnlineId*>(pageEnd);
    errno = 71;
    Require(sceNpTusSetDataAVUserAsync(req, guardVUser, 0, 1, 1, dataBuf, nullptr, 0, nullptr, nullptr, nullptr) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTusTryAndSetVariableAVUserAsync(req, guardVUser, 0, 1, 1, nullptr, nullptr, nullptr, outBuf.data(), 64, nullptr) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTusAddAndGetVariableVUserAsync(req, guardVUser, 0, 1, nullptr, nullptr, outBuf.data(), 64, nullptr) == INVALID_ARGUMENT);
    Require(errno == 71);

    auto* const vUserArr = reinterpret_cast<NpOnlineId*>(pageEnd - 3 * sizeof(NpOnlineId));
    for (int i = 0; i < 3; ++i) vUserArr[i] = MakeOnlineId("ok");
    Require(sceNpTusGetMultiUserVariableAVUserAsync(req, vUserArr, 0, outBuf.data(), outBuf.size(), 3, nullptr) == 0);
    CheckFinishedSignedOut(req);
    errno = 71;
    Require(sceNpTusGetMultiUserVariableAVUserAsync(req, vUserArr, 0, outBuf.data(), outBuf.size(), 4, nullptr) == INVALID_ARGUMENT);
    Require(errno == 71);
    errno = 71;
    Require(sceNpTusGetMultiUserDataStatusVUserAsync(req, vUserArr, 0, outBuf.data(), outBuf.size(), 4, nullptr) == INVALID_ARGUMENT);
    Require(errno == 71);

    Require(sceNpTusDeleteNpTitleCtx(ctx) == 0);
}

}

int main() {
    alignas(16) static std::byte processParameters[0x40]{};
    Require(ProcessParametersFixture::Install(processParameters, sizeof(processParameters)));
    CheckTitleContextBoundaries();
    CheckRequestLifecycleAndSettings();
    CheckSlotUserFriendsAndTssBounds();
    CheckGuardPageBoundaries();
    return 0;
}
