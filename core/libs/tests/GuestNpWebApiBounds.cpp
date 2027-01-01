#include "ProcessParametersFixture.hpp"
#include "SceTypes.hpp"
#include "prx/libSceNpWebApi/include/Api.hpp"

#include <array>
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

constexpr int kInvalidArgument = static_cast<int>(0x80552902u);
constexpr int kNpInvalidArgument = static_cast<int>(0x80550003u);
constexpr int kInitialUser = 0x10000000;
constexpr std::uint8_t kSentinel = 0xA5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "NpWebApi bounds check failed at line %u\n", location.line());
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
        std::memset(base, kSentinel, pageSize);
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

    std::byte* Guard() const {
        return base + pageSize;
    }
};

struct ReadOnlyPage {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    explicit ReadOnlyPage(const void* initialData, std::size_t initialSize) {
        Require(initialSize <= pageSize);
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        base = static_cast<std::byte*>(region);
        std::memset(base, kSentinel, pageSize);
        if (initialData && initialSize > 0) std::memcpy(base, initialData, initialSize);
        Require(mprotect(base, pageSize, PROT_READ) == 0);
#endif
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

alignas(16) std::array<std::byte, 0x40> process{};

void InstallProcessParameters() {
    const std::uint64_t size = process.size();
    const std::uint32_t magic = 0x4942524f;
    const std::uint32_t sdkVersion = 0x03000000u;
    std::memcpy(process.data(), &size, sizeof(size));
    std::memcpy(process.data() + 8, &magic, sizeof(magic));
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
}

void TestIntInitializeBounds() {
    GuardSpan span;

    errno = 71;
    Require(sceNpWebApiIntInitialize(nullptr) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiIntInitialize(reinterpret_cast<const NpWebApiIntInitializeArgs*>(span.Guard())) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiIntInitialize(reinterpret_cast<const NpWebApiIntInitializeArgs*>(span.Guard() - sizeof(NpWebApiIntInitializeArgs) + 1)) == kInvalidArgument);
    Require(errno == 71);

    NpWebApiIntInitializeArgs badArgs{};
    badArgs.libHttpCtxId = 1;
    badArgs.poolSize = 0x4000;
    badArgs.structSize = sizeof(NpWebApiIntInitializeArgs) - 1;
    auto* exactPtr = span.Guard() - sizeof(NpWebApiIntInitializeArgs);
    std::memcpy(exactPtr, &badArgs, sizeof(badArgs));
    errno = 71;
    Require(sceNpWebApiIntInitialize(reinterpret_cast<const NpWebApiIntInitializeArgs*>(exactPtr)) == kInvalidArgument);
    Require(errno == 71);

    NpWebApiIntInitializeArgs goodArgs{};
    goodArgs.libHttpCtxId = 1;
    goodArgs.poolSize = 0x4000;
    goodArgs.structSize = sizeof(NpWebApiIntInitializeArgs);
    std::memcpy(exactPtr, &goodArgs, sizeof(goodArgs));
    errno = 71;
    const int libCtxId = sceNpWebApiIntInitialize(reinterpret_cast<const NpWebApiIntInitializeArgs*>(exactPtr));
    Require(libCtxId > 0);
    Require(errno == 71);
    Require(sceNpWebApiTerminate(libCtxId) == 0);
}

void TestMemoryPoolStatsBounds(int libCtxId, std::size_t expectedPoolSize) {
    GuardSpan span;
    ReadOnlyPage roPage(nullptr, 0);

    errno = 71;
    Require(sceNpWebApiGetMemoryPoolStats(libCtxId, nullptr) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiGetMemoryPoolStats(libCtxId, reinterpret_cast<NpWebApiMemoryPoolStats*>(span.Guard())) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiGetMemoryPoolStats(libCtxId, reinterpret_cast<NpWebApiMemoryPoolStats*>(span.Guard() - 8)) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiGetMemoryPoolStats(libCtxId, reinterpret_cast<NpWebApiMemoryPoolStats*>(roPage.base)) == kInvalidArgument);
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactStats = reinterpret_cast<NpWebApiMemoryPoolStats*>(span.Guard() - sizeof(NpWebApiMemoryPoolStats));
    errno = 71;
    Require(sceNpWebApiGetMemoryPoolStats(libCtxId, exactStats) == 0);
    Require(errno == 71);
    NpWebApiMemoryPoolStats out{};
    std::memcpy(&out, exactStats, sizeof(out));
    Require(out.poolSize == expectedPoolSize);
}

void TestRequestBounds(int userCtxId) {
    GuardSpan paramSpan;
    GuardSpan extraSpan;
    GuardSpan idSpan;
    ReadOnlyPage roPage(nullptr, 0);

    errno = 71;
    Require(sceNpWebApiCreateRequest(userCtxId, "group", "/v1", 0,
        reinterpret_cast<const NpWebApiContentParameter*>(paramSpan.Guard()), nullptr) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiCreateRequest(userCtxId, "group", "/v1", 0,
        reinterpret_cast<const NpWebApiContentParameter*>(paramSpan.Guard() - 8), nullptr) == kInvalidArgument);
    Require(errno == 71);

    NpWebApiContentParameter content{};
    content.contentLength = 0;
    content.contentType = nullptr;
    auto* exactContent = paramSpan.Guard() - sizeof(NpWebApiContentParameter);
    std::memcpy(exactContent, &content, sizeof(content));

    errno = 71;
    Require(sceNpWebApiCreateRequest(userCtxId, "group", "/v1", 0,
        reinterpret_cast<const NpWebApiContentParameter*>(exactContent),
        reinterpret_cast<std::int64_t*>(idSpan.Guard())) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiCreateRequest(userCtxId, "group", "/v1", 0,
        reinterpret_cast<const NpWebApiContentParameter*>(exactContent),
        reinterpret_cast<std::int64_t*>(idSpan.Guard() - 4)) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiCreateRequest(userCtxId, "group", "/v1", 0,
        reinterpret_cast<const NpWebApiContentParameter*>(exactContent),
        reinterpret_cast<std::int64_t*>(roPage.base)) == kInvalidArgument);
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactReqId = reinterpret_cast<std::int64_t*>(idSpan.Guard() - sizeof(std::int64_t));
    errno = 71;
    Require(sceNpWebApiCreateRequest(userCtxId, "group", "/v1", 0,
        reinterpret_cast<const NpWebApiContentParameter*>(exactContent), exactReqId) == 0);
    Require(errno == 71);
    std::int64_t createdId = 0;
    std::memcpy(&createdId, exactReqId, sizeof(createdId));
    Require(createdId > 0);
    Require(sceNpWebApiDeleteRequest(createdId) == 0);

    errno = 71;
    Require(sceNpWebApiIntCreateRequest(userCtxId, "group", "/v1", 0,
        reinterpret_cast<const NpWebApiContentParameter*>(paramSpan.Guard()), nullptr, nullptr) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiIntCreateRequest(userCtxId, "group", "/v1", 0, nullptr,
        reinterpret_cast<const NpWebApiIntCreateRequestExtraArgs*>(extraSpan.Guard()), nullptr) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiIntCreateRequest(userCtxId, "group", "/v1", 0, nullptr,
        reinterpret_cast<const NpWebApiIntCreateRequestExtraArgs*>(extraSpan.Guard() - 8), nullptr) == kInvalidArgument);
    Require(errno == 71);

    NpWebApiIntCreateRequestExtraArgs extra{};
    auto* exactExtra = extraSpan.Guard() - sizeof(NpWebApiIntCreateRequestExtraArgs);
    std::memcpy(exactExtra, &extra, sizeof(extra));

    errno = 71;
    Require(sceNpWebApiIntCreateRequest(userCtxId, "group", "/v1", 0,
        reinterpret_cast<const NpWebApiContentParameter*>(exactContent),
        reinterpret_cast<const NpWebApiIntCreateRequestExtraArgs*>(exactExtra),
        reinterpret_cast<std::int64_t*>(idSpan.Guard() - 4)) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiIntCreateRequest(userCtxId, "group", "/v1", 0,
        reinterpret_cast<const NpWebApiContentParameter*>(exactContent),
        reinterpret_cast<const NpWebApiIntCreateRequestExtraArgs*>(exactExtra), exactReqId) == 0);
    Require(errno == 71);
    std::memcpy(&createdId, exactReqId, sizeof(createdId));
    Require(createdId > 0);
    Require(sceNpWebApiDeleteRequest(createdId) == 0);
}

void TestMultipartBounds(int userCtxId) {
    GuardSpan idSpan;
    GuardSpan paramSpan;
    GuardSpan indexSpan;
    ReadOnlyPage roPage(nullptr, 0);

    errno = 71;
    Require(sceNpWebApiCreateMultipartRequest(userCtxId, "group", "/mp", 1,
        reinterpret_cast<std::int64_t*>(idSpan.Guard())) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiCreateMultipartRequest(userCtxId, "group", "/mp", 1,
        reinterpret_cast<std::int64_t*>(idSpan.Guard() - 4)) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiCreateMultipartRequest(userCtxId, "group", "/mp", 1,
        reinterpret_cast<std::int64_t*>(roPage.base)) == kInvalidArgument);
    Require(errno == 71);

    auto* exactReqId = reinterpret_cast<std::int64_t*>(idSpan.Guard() - sizeof(std::int64_t));
    errno = 71;
    Require(sceNpWebApiCreateMultipartRequest(userCtxId, "group", "/mp", 1, exactReqId) == 0);
    Require(errno == 71);
    std::int64_t mpReqId = 0;
    std::memcpy(&mpReqId, exactReqId, sizeof(mpReqId));

    errno = 71;
    Require(sceNpWebApiAddMultipartPart(mpReqId, nullptr, nullptr) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiAddMultipartPart(mpReqId,
        reinterpret_cast<const NpWebApiMultipartPartParameter*>(paramSpan.Guard()), nullptr) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiAddMultipartPart(mpReqId,
        reinterpret_cast<const NpWebApiMultipartPartParameter*>(paramSpan.Guard() - 8), nullptr) == kInvalidArgument);
    Require(errno == 71);

    NpWebApiMultipartPartParameter partParam{};
    partParam.headers = nullptr;
    partParam.headerNum = 0;
    partParam.contentLength = 64;
    auto* exactPartParam = paramSpan.Guard() - sizeof(NpWebApiMultipartPartParameter);
    std::memcpy(exactPartParam, &partParam, sizeof(partParam));

    errno = 71;
    Require(sceNpWebApiAddMultipartPart(mpReqId,
        reinterpret_cast<const NpWebApiMultipartPartParameter*>(exactPartParam),
        reinterpret_cast<int*>(indexSpan.Guard())) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiAddMultipartPart(mpReqId,
        reinterpret_cast<const NpWebApiMultipartPartParameter*>(exactPartParam),
        reinterpret_cast<int*>(indexSpan.Guard() - 2)) == kInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiAddMultipartPart(mpReqId,
        reinterpret_cast<const NpWebApiMultipartPartParameter*>(exactPartParam),
        reinterpret_cast<int*>(roPage.base)) == kInvalidArgument);
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactPartIndex = reinterpret_cast<int*>(indexSpan.Guard() - sizeof(int));
    errno = 71;
    Require(sceNpWebApiAddMultipartPart(mpReqId,
        reinterpret_cast<const NpWebApiMultipartPartParameter*>(exactPartParam), exactPartIndex) == 0);
    Require(errno == 71);
    int partIndex = 0;
    std::memcpy(&partIndex, exactPartIndex, sizeof(partIndex));
    Require(partIndex == 1);
    Require(sceNpWebApiDeleteRequest(mpReqId) == 0);
}

void TestParseNpIdBounds() {
    GuardSpan srcSpan;
    GuardSpan dstSpan;
    ReadOnlyPage roPage(nullptr, 0);

    errno = 71;
    Require(sceNpWebApiUtilityParseNpId(nullptr, nullptr) == kNpInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiUtilityParseNpId(reinterpret_cast<const char*>(srcSpan.Guard()), nullptr) == kNpInvalidArgument);
    Require(errno == 71);

    auto* unterminated = srcSpan.Guard() - 4;
    std::memset(unterminated, 'A', 4);
    errno = 71;
    Require(sceNpWebApiUtilityParseNpId(reinterpret_cast<const char*>(unterminated), nullptr) == kNpInvalidArgument);
    Require(errno == 71);

    constexpr char kEncoded[] = "YWJjZEBv";
    constexpr std::size_t kEncodedBytes = sizeof(kEncoded);
    auto* exactSrc = srcSpan.Guard() - kEncodedBytes;
    std::memcpy(exactSrc, kEncoded, kEncodedBytes);

    errno = 71;
    Require(sceNpWebApiUtilityParseNpId(reinterpret_cast<const char*>(exactSrc),
        reinterpret_cast<NpId*>(dstSpan.Guard())) == kNpInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiUtilityParseNpId(reinterpret_cast<const char*>(exactSrc),
        reinterpret_cast<NpId*>(dstSpan.Guard() - sizeof(NpId) + 1)) == kNpInvalidArgument);
    Require(errno == 71);

    errno = 71;
    Require(sceNpWebApiUtilityParseNpId(reinterpret_cast<const char*>(exactSrc),
        reinterpret_cast<NpId*>(roPage.base)) == kNpInvalidArgument);
    Require(errno == 71);
    Require(roPage.base[0] == std::byte{kSentinel});

    auto* exactNpId = reinterpret_cast<NpId*>(dstSpan.Guard() - sizeof(NpId));
    errno = 71;
    Require(sceNpWebApiUtilityParseNpId(reinterpret_cast<const char*>(exactSrc), exactNpId) == 0);
    Require(errno == 71);

    NpId parsed{};
    std::memcpy(&parsed, exactNpId, sizeof(parsed));
    Require(std::memcmp(parsed.handle.data, "abcd", 4) == 0);
    Require(parsed.opt[0] == 'o');
    Require(parsed.reserved[0] == 0x01);
}

}

int main() {
    InstallProcessParameters();

    TestIntInitializeBounds();

    constexpr std::size_t kPoolSize = 0x10000;
    const int libCtxId = sceNpWebApiInitialize(1, kPoolSize);
    Require(libCtxId > 0);
    const int userCtxId = sceNpWebApiCreateContextA(libCtxId, kInitialUser);
    Require(userCtxId > 0);

    TestMemoryPoolStatsBounds(libCtxId, kPoolSize);
    TestRequestBounds(userCtxId);
    TestMultipartBounds(userCtxId);
    TestParseNpIdBounds();

    Require(sceNpWebApiDeleteContext(userCtxId) == 0);
    Require(sceNpWebApiTerminate(libCtxId) == 0);
    return 0;
}
