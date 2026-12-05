#include "prx/libSceIcu/Identified.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <type_traits>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::uint32_t BogusResource = 0xffffffffu;
constexpr std::int32_t InvalidFormatError = 3;

static_assert(std::is_same_v<decltype(&res_read_nid_postfix),
    void (APS5_VABI*)(Icu::ResourceData*, const Icu::DataInfo*, const void*, std::int32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&res_countArrayItems_nid_postfix),
    std::int32_t (APS5_VABI*)(const Icu::ResourceData*, std::uint32_t)>);
static_assert(std::is_same_v<decltype(&res_getArrayItem_nid_postfix),
    std::uint32_t (APS5_VABI*)(const Icu::ResourceData*, std::uint32_t, std::int32_t)>);
static_assert(std::is_same_v<decltype(&res_getTableItemByIndex_nid_postfix),
    std::uint32_t (APS5_VABI*)(const Icu::ResourceData*, std::uint32_t, std::int32_t, const char**)>);
static_assert(std::is_same_v<decltype(&res_getTableItemByKey_nid_postfix),
    std::uint32_t (APS5_VABI*)(const Icu::ResourceData*, std::uint32_t, std::int32_t*, const char**)>);
static_assert(std::is_same_v<decltype(&res_getResource_nid_postfix),
    std::uint32_t (APS5_VABI*)(const Icu::ResourceData*, const char*)>);
static_assert(std::is_same_v<decltype(&res_getStringNoTrace_nid_postfix),
    const char16_t* (APS5_VABI*)(const Icu::ResourceData*, std::uint32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&res_getAlias_nid_postfix),
    const char16_t* (APS5_VABI*)(const Icu::ResourceData*, std::uint32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&res_getBinaryNoTrace_nid_postfix),
    const std::uint8_t* (APS5_VABI*)(const Icu::ResourceData*, std::uint32_t, std::int32_t*)>);
static_assert(std::is_same_v<decltype(&res_getIntVectorNoTrace_nid_postfix),
    const std::int32_t* (APS5_VABI*)(const Icu::ResourceData*, std::uint32_t, std::int32_t*)>);

[[noreturn]] void Fail(const char* message) {
    std::fprintf(stderr, "libSceIcu ResourceData: %s\n", message);
    std::abort();
}

void Require(bool condition, const char* message) {
    if (!condition) Fail(message);
}

template <typename TAction>
void RequireThrows(TAction action, const char* message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    Fail(message);
}

struct MappedPage {
    void* data = nullptr;
    std::size_t size = 0;

    MappedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        data = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        data = mapped == MAP_FAILED ? nullptr : mapped;
#endif
        Require(data != nullptr, "allocate mapped page");
    }

    ~MappedPage() {
        if (!data) return;
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, size);
#endif
    }

    void SetReadOnly() {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(data, size, PAGE_READONLY, &oldProtect) != 0, "set page read-only");
#else
        Require(mprotect(data, size, PROT_READ) == 0, "set page read-only");
#endif
    }

    void SetReadWrite() {
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(data, size, PAGE_READWRITE, &oldProtect) != 0, "set page read-write");
#else
        Require(mprotect(data, size, PROT_READ | PROT_WRITE) == 0, "set page read-write");
#endif
    }

    template <typename T>
    T* At(std::size_t offset = 0) {
        return reinterpret_cast<T*>(static_cast<std::uint8_t*>(data) + offset);
    }
};

std::uint32_t g_hookCalls = 0;

void HostWriteHook(std::uintptr_t, std::size_t) {
    ++g_hookCalls;
    errno = ENOSPC;
}

Icu::DataInfo ValidInfo(std::uint8_t majorVersion, std::uint8_t minorVersion) {
    Icu::DataInfo info{};
    info.size = sizeof(Icu::DataInfo);
    info.isBigEndian = 0;
    info.charsetFamily = 0;
    info.sizeofUChar = 2;
    info.dataFormat[0] = 0x52;
    info.dataFormat[1] = 0x65;
    info.dataFormat[2] = 0x73;
    info.dataFormat[3] = 0x42;
    info.formatVersion[0] = majorVersion;
    info.formatVersion[1] = minorVersion;
    return info;
}

std::uint32_t MakeRes(std::uint32_t type, std::uint32_t offset) {
    return (type << 28) | (offset & 0x0fffffffu);
}

void PutKey(std::int32_t* root, std::size_t byteOffset, const char* text) {
    std::memcpy(reinterpret_cast<char*>(root) + byteOffset, text, std::strlen(text) + 1);
}

void PutU16String(std::int32_t* root, std::size_t wordOffset, const char16_t* text, std::int32_t length) {
    root[wordOffset] = length;
    auto* dest = reinterpret_cast<char16_t*>(root + wordOffset + 1);
    std::memcpy(dest, text, static_cast<std::size_t>(length) * sizeof(char16_t));
    dest[length] = 0;
}

struct BundleFixture {
    MappedPage page;
    std::int32_t* root = nullptr;
    Icu::ResourceData* resData = nullptr;
    Icu::DataInfo* info = nullptr;
    std::int32_t* status = nullptr;
    std::int32_t* lengthOut = nullptr;
    std::int32_t* indexOut = nullptr;
    const char** keyOut = nullptr;

    std::uint32_t resStr = 0;
    std::uint32_t resStrEmpty = 0;
    std::uint32_t resStrV2Implicit = 0;
    std::uint32_t resStrV2Explicit = 0;
    std::uint32_t resAlias = 0;
    std::uint32_t resBinary = 0;
    std::uint32_t resIntVec = 0;
    std::uint32_t resInt = 0;
    std::uint32_t resArray = 0;
    std::uint32_t resArray16 = 0;
    std::uint32_t resTable = 0;
    std::uint32_t resTable16 = 0;
    std::uint32_t resTable32 = 0;

    BundleFixture() {
        root = page.At<std::int32_t>(0);
        resData = page.At<Icu::ResourceData>(2048);
        info = page.At<Icu::DataInfo>(2240);
        status = page.At<std::int32_t>(2304);
        lengthOut = page.At<std::int32_t>(2320);
        indexOut = page.At<std::int32_t>(2336);
        keyOut = page.At<const char*>(2352);

        std::memset(page.data, 0, page.size);

        constexpr std::size_t kIndexLen = 7;
        constexpr std::size_t kKeysStartWord = 1 + kIndexLen;
        constexpr std::size_t kKeysTopWord = 24;
        constexpr std::size_t k16BitTopWord = 40;
        constexpr std::size_t kBundleTopWord = 140;

        root[1 + 0] = static_cast<std::int32_t>(kIndexLen);
        root[1 + 1] = static_cast<std::int32_t>(kKeysTopWord);
        root[1 + 2] = static_cast<std::int32_t>(kBundleTopWord);
        root[1 + 3] = static_cast<std::int32_t>(kBundleTopWord);
        root[1 + 4] = 8;
        root[1 + 5] = 0;
        root[1 + 6] = static_cast<std::int32_t>(k16BitTopWord);

        const std::size_t kAlphaKey = kKeysStartWord * 4;
        const std::size_t kBetaKey = kAlphaKey + 8;
        const std::size_t kGammaKey = kBetaKey + 8;
        PutKey(root, kAlphaKey, "alpha");
        PutKey(root, kBetaKey, "beta");
        PutKey(root, kGammaKey, "gamma");

        auto* units16 = reinterpret_cast<std::uint16_t*>(root + kKeysTopWord);
        units16[0] = 0;
        units16[1] = u'h';
        units16[2] = u'i';
        units16[3] = 0;
        units16[4] = static_cast<std::uint16_t>(0xdc00u | 3u);
        units16[5] = u'x';
        units16[6] = u'y';
        units16[7] = u'z';
        units16[8] = 0;
        units16[10] = 2;
        units16[11] = 1;
        units16[12] = 4;
        units16[16] = 2;
        units16[17] = static_cast<std::uint16_t>(kAlphaKey);
        units16[18] = static_cast<std::uint16_t>(kBetaKey);
        units16[19] = 1;
        units16[20] = 4;

        resStrV2Implicit = MakeRes(6, 1);
        resStrV2Explicit = MakeRes(6, 4);
        resArray16 = MakeRes(9, 10);
        resTable16 = MakeRes(5, 16);

        PutU16String(root, 44, u"hello", 5);
        resStr = MakeRes(0, 44);
        resStrEmpty = MakeRes(0, 0);

        PutU16String(root, 52, u"/a/b", 4);
        resAlias = MakeRes(3, 52);

        root[60] = 4;
        auto* bin = reinterpret_cast<std::uint8_t*>(root + 61);
        bin[0] = 0x11;
        bin[1] = 0x22;
        bin[2] = 0x33;
        bin[3] = 0x44;
        resBinary = MakeRes(1, 60);

        root[64] = 3;
        root[65] = -7;
        root[66] = 42;
        root[67] = 1000;
        resIntVec = MakeRes(14, 64);

        resInt = MakeRes(7, 123);

        root[70] = 2;
        root[71] = static_cast<std::int32_t>(resStr);
        root[72] = static_cast<std::int32_t>(resInt);
        resArray = MakeRes(8, 70);

        root[80] = 2;
        root[81] = static_cast<std::int32_t>(kAlphaKey);
        root[82] = static_cast<std::int32_t>(kGammaKey);
        root[83] = static_cast<std::int32_t>(resIntVec);
        root[84] = static_cast<std::int32_t>(resBinary);
        resTable32 = MakeRes(4, 80);

        auto* table16Header = reinterpret_cast<std::uint16_t*>(root + 90);
        table16Header[0] = 3;
        table16Header[1] = static_cast<std::uint16_t>(kAlphaKey);
        table16Header[2] = static_cast<std::uint16_t>(kBetaKey);
        table16Header[3] = static_cast<std::uint16_t>(kGammaKey);
        auto* tableResources = reinterpret_cast<std::uint32_t*>(table16Header + 4);
        tableResources[0] = resStr;
        tableResources[1] = resArray;
        tableResources[2] = resAlias;
        resTable = MakeRes(2, 90);

        root[0] = static_cast<std::int32_t>(resTable);
        *info = ValidInfo(2, 0);
        *status = 0;
    }
};

void TestResReadAndQueries() {
    BundleFixture fx;

    res_read_nid_postfix(fx.resData, fx.info, fx.root, 140 * 4, fx.status);
    Require(*fx.status == 0, "res_read v2 succeeds");
    Require(fx.resData->rootRes == fx.resTable, "res_read sets rootRes");
    Require(fx.resData->pRoot == fx.root, "res_read sets pRoot");
    Require(fx.resData->p16BitUnits == reinterpret_cast<const std::uint16_t*>(fx.root + 24), "res_read sets p16BitUnits");

    *fx.lengthOut = -1;
    const char16_t* str = res_getStringNoTrace_nid_postfix(fx.resData, fx.resStr, fx.lengthOut);
    Require(str != nullptr && *fx.lengthOut == 5 && std::memcmp(str, u"hello", 10) == 0, "res_getStringNoTrace string");
    Require(res_getStringNoTrace_nid_postfix(fx.resData, fx.resStr, nullptr) == str, "res_getStringNoTrace null pLength");

    *fx.lengthOut = -1;
    const char16_t* emptyStr = res_getStringNoTrace_nid_postfix(fx.resData, fx.resStrEmpty, fx.lengthOut);
    Require(emptyStr != nullptr && *fx.lengthOut == 0 && emptyStr[0] == 0, "res_getStringNoTrace empty");

    *fx.lengthOut = -1;
    const char16_t* v2Imp = res_getStringNoTrace_nid_postfix(fx.resData, fx.resStrV2Implicit, fx.lengthOut);
    Require(v2Imp != nullptr && *fx.lengthOut == 2 && std::memcmp(v2Imp, u"hi", 4) == 0, "res_getStringNoTrace v2 implicit");

    *fx.lengthOut = -1;
    const char16_t* v2Exp = res_getStringNoTrace_nid_postfix(fx.resData, fx.resStrV2Explicit, fx.lengthOut);
    Require(v2Exp != nullptr && *fx.lengthOut == 3 && std::memcmp(v2Exp, u"xyz", 6) == 0, "res_getStringNoTrace v2 explicit");

    *fx.lengthOut = 99;
    Require(res_getStringNoTrace_nid_postfix(fx.resData, fx.resInt, fx.lengthOut) == nullptr && *fx.lengthOut == 0, "res_getStringNoTrace wrong type");

    *fx.lengthOut = -1;
    const char16_t* alias = res_getAlias_nid_postfix(fx.resData, fx.resAlias, fx.lengthOut);
    Require(alias != nullptr && *fx.lengthOut == 4 && std::memcmp(alias, u"/a/b", 8) == 0, "res_getAlias");
    Require(res_getAlias_nid_postfix(fx.resData, fx.resStr, fx.lengthOut) == nullptr && *fx.lengthOut == 0, "res_getAlias wrong type");

    *fx.lengthOut = -1;
    const std::uint8_t* bin = res_getBinaryNoTrace_nid_postfix(fx.resData, fx.resBinary, fx.lengthOut);
    Require(bin != nullptr && *fx.lengthOut == 4 && bin[0] == 0x11 && bin[3] == 0x44, "res_getBinaryNoTrace");
    Require(res_getBinaryNoTrace_nid_postfix(fx.resData, fx.resStr, fx.lengthOut) == nullptr && *fx.lengthOut == 0, "res_getBinaryNoTrace wrong type");

    *fx.lengthOut = -1;
    const std::int32_t* ivec = res_getIntVectorNoTrace_nid_postfix(fx.resData, fx.resIntVec, fx.lengthOut);
    Require(ivec != nullptr && *fx.lengthOut == 3 && ivec[0] == -7 && ivec[1] == 42 && ivec[2] == 1000, "res_getIntVectorNoTrace");
    Require(res_getIntVectorNoTrace_nid_postfix(fx.resData, fx.resStr, fx.lengthOut) == nullptr && *fx.lengthOut == 0, "res_getIntVectorNoTrace wrong type");

    Require(res_countArrayItems_nid_postfix(fx.resData, fx.resStr) == 1, "count string");
    Require(res_countArrayItems_nid_postfix(fx.resData, fx.resArray) == 2, "count array");
    Require(res_countArrayItems_nid_postfix(fx.resData, fx.resArray16) == 2, "count array16");
    Require(res_countArrayItems_nid_postfix(fx.resData, fx.resTable) == 3, "count table");
    Require(res_countArrayItems_nid_postfix(fx.resData, fx.resTable16) == 2, "count table16");
    Require(res_countArrayItems_nid_postfix(fx.resData, fx.resTable32) == 2, "count table32");
    Require(res_countArrayItems_nid_postfix(fx.resData, MakeRes(8, 0)) == 0, "count empty array");

    Require(res_getArrayItem_nid_postfix(fx.resData, fx.resArray, 0) == fx.resStr, "array[0]");
    Require(res_getArrayItem_nid_postfix(fx.resData, fx.resArray, 1) == fx.resInt, "array[1]");
    Require(res_getArrayItem_nid_postfix(fx.resData, fx.resArray, -1) == BogusResource, "array[-1]");
    Require(res_getArrayItem_nid_postfix(fx.resData, fx.resArray, 2) == BogusResource, "array[2]");
    Require(res_getArrayItem_nid_postfix(fx.resData, fx.resArray16, 0) == fx.resStrV2Implicit, "array16[0]");
    Require(res_getArrayItem_nid_postfix(fx.resData, fx.resArray16, 1) == fx.resStrV2Explicit, "array16[1]");
    Require(res_getArrayItem_nid_postfix(fx.resData, fx.resStr, 0) == BogusResource, "non-array item");

    *fx.keyOut = nullptr;
    Require(res_getTableItemByIndex_nid_postfix(fx.resData, fx.resTable, 1, fx.keyOut) == fx.resArray, "table[1]");
    Require(*fx.keyOut != nullptr && std::strcmp(*fx.keyOut, "beta") == 0, "table[1] key");
    Require(res_getTableItemByIndex_nid_postfix(fx.resData, fx.resTable16, 1, fx.keyOut) == fx.resStrV2Explicit, "table16[1]");
    Require(*fx.keyOut != nullptr && std::strcmp(*fx.keyOut, "beta") == 0, "table16[1] key");
    Require(res_getTableItemByIndex_nid_postfix(fx.resData, fx.resTable32, 0, fx.keyOut) == fx.resIntVec, "table32[0]");
    Require(*fx.keyOut != nullptr && std::strcmp(*fx.keyOut, "alpha") == 0, "table32[0] key");
    Require(res_getTableItemByIndex_nid_postfix(fx.resData, fx.resTable, 9, fx.keyOut) == BogusResource, "table[9] bogus");

    *fx.keyOut = "gamma";
    *fx.indexOut = -9;
    Require(res_getTableItemByKey_nid_postfix(fx.resData, fx.resTable, fx.indexOut, fx.keyOut) == fx.resAlias, "table['gamma']");
    Require(*fx.indexOut == 2 && std::strcmp(*fx.keyOut, "gamma") == 0, "table['gamma'] index and key");

    *fx.keyOut = "missing";
    *fx.indexOut = 5;
    Require(res_getTableItemByKey_nid_postfix(fx.resData, fx.resTable, fx.indexOut, fx.keyOut) == BogusResource, "table['missing']");
    Require(*fx.indexOut == -1, "table['missing'] sets index -1");
    Require(res_getTableItemByKey_nid_postfix(fx.resData, fx.resTable, fx.indexOut, nullptr) == BogusResource, "null key ptr");

    Require(res_getResource_nid_postfix(fx.resData, "alpha") == fx.resStr, "res_getResource alpha");
    Require(res_getResource_nid_postfix(fx.resData, "missing") == BogusResource, "res_getResource missing");
    Require(res_getResource_nid_postfix(fx.resData, nullptr) == BogusResource, "res_getResource null");
}

void TestResReadErrors() {
    BundleFixture fx;

    *fx.status = 7;
    fx.resData->rootRes = 0x12345678u;
    res_read_nid_postfix(fx.resData, fx.info, fx.root, 140 * 4, fx.status);
    Require(*fx.status == 7 && fx.resData->rootRes == 0, "failing incoming status still zeroes ResourceData");

    *fx.status = 0;
    fx.info->dataFormat[0] = 'X';
    res_read_nid_postfix(fx.resData, fx.info, fx.root, 140 * 4, fx.status);
    Require(*fx.status == InvalidFormatError, "bad dataFormat sets U_INVALID_FORMAT_ERROR");

    *fx.info = ValidInfo(2, 0);
    *fx.status = 0;
    res_read_nid_postfix(fx.resData, fx.info, fx.root, 4, fx.status);
    Require(*fx.status == InvalidFormatError, "truncated length sets U_INVALID_FORMAT_ERROR");
}

void TestGuestPointersAndHostWrite() {
    BundleFixture fx;
    res_read_nid_postfix(fx.resData, fx.info, fx.root, 140 * 4, fx.status);
    Require(*fx.status == 0, "init fixture");

    MappedPage roPage;
    auto* roLen = roPage.At<std::int32_t>(0);
    *roLen = 77;
    roPage.SetReadOnly();
    auto* scratchResData = fx.page.At<Icu::ResourceData>(2560);
    RequireThrows([&] { res_read_nid_postfix(nullptr, fx.info, fx.root, 140 * 4, fx.status); }, "null pResData faults");
    RequireThrows([&] { res_read_nid_postfix(scratchResData, fx.info, fx.root, 140 * 4, nullptr); }, "null errorCode faults");
    RequireThrows([&] { res_countArrayItems_nid_postfix(nullptr, fx.resArray); }, "null pResData count faults");

    g_hookCalls = 0;
    errno = EAGAIN;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
    RequireThrows([&] { res_getStringNoTrace_nid_postfix(fx.resData, fx.resStr, roLen); }, "read-only pLength faults under HostWrite hook");
    Require(g_hookCalls == 1, "rejected HostWrite invoked hook");
    Require(errno == EAGAIN, "rejected HostWrite preserved errno");

    g_hookCalls = 0;
    errno = EBUSY;
    const char16_t* str = res_getStringNoTrace_nid_postfix(fx.resData, fx.resStr, fx.lengthOut);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(str != nullptr && *fx.lengthOut == 5, "accepted HostWrite succeeds");
    Require(g_hookCalls == 1, "accepted HostWrite invoked hook");
    Require(errno == EBUSY, "accepted HostWrite preserved errno");
    roPage.SetReadWrite();

    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        MappedPage watched;
        auto* watchedLen = watched.At<std::int32_t>(0);
        *watchedLen = 0;
        const auto addr = reinterpret_cast<std::uintptr_t>(watched.data);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(watched.data, watched.size);
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(addr, watched.size)) {
            auto noop = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(addr, watched.size, noop, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(addr, watched.size, noop, nullptr);
            errno = EPIPE;
            const char16_t* watchedStr = res_getStringNoTrace_nid_postfix(fx.resData, fx.resStr, watchedLen);
            Require(watchedStr != nullptr && *watchedLen == 5, "watched page write succeeds");
            Require(errno == EPIPE, "watched page write preserved errno");
            std::size_t dirtyPages = 0;
            auto countDirty = [](void* ctx, std::uintptr_t, std::uintptr_t) {
                ++(*static_cast<std::size_t*>(ctx));
            };
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(addr, watched.size, countDirty, &dirtyPages);
            Require(dirtyPages >= 1, "watched page recorded dirty write");
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(watched.data, watched.size);
    }
}

} // namespace

int main() {
    TestResReadAndQueries();
    TestResReadErrors();
    TestGuestPointersAndHostWrite();
    std::puts("libSceIcu ResourceData tests passed");
    return 0;
}
