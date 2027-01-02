#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#ifndef _WIN32
#include <sys/mman.h>
#include <unistd.h>
#else
#include <windows.h>
#undef far
#undef near
#endif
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
#include <vector>

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL X509_STORE_CTX check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> static void RequireFault(TAction action, const char* function, std::source_location location = std::source_location::current()) {
    try { action(); } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        Require(message.starts_with(function) && message.find("faults on") != std::string::npos, location);
        return;
    }
    Require(false, location);
}

constexpr std::size_t ContextSize = 240;
constexpr std::size_t ChainOffset = 160;
constexpr std::size_t ErrorDepthOffset = 180;
constexpr std::size_t ErrorOffset = 184;
constexpr std::size_t CurrentCertOffset = 192;
constexpr std::size_t ExDataOffset = 232;

struct alignas(8) TestContext {
    unsigned char bytes[ContextSize];

    TestContext() { std::memset(bytes, 0xAA, sizeof(bytes)); }

    template<typename TValue> void Write(std::size_t offset, TValue value) { std::memcpy(bytes + offset, &value, sizeof(value)); }

    template<typename TValue> TValue Read(std::size_t offset) const {
        TValue value;
        std::memcpy(&value, bytes + offset, sizeof(value));
        return value;
    }
};

static LibreSslX509StoreContext* Context(TestContext& context) {
    return reinterpret_cast<LibreSslX509StoreContext*>(context.bytes);
}

static bool OnlyChanged(const TestContext& context, std::size_t offset, std::size_t size) {
    for (std::size_t index = 0; index < ContextSize; ++index)
        if ((index < offset || index >= offset + size) && context.bytes[index] != 0xAA) return false;
    return true;
}

static void TestGetError() {
    TestContext context;
    context.Write<std::int32_t>(ErrorOffset, 0);
    Require(X509_STORE_CTX_get_error_nid_postfix(Context(context)) == 0);
    context.Write<std::int32_t>(ErrorOffset, 20);
    Require(X509_STORE_CTX_get_error_nid_postfix(Context(context)) == 20);
    context.Write<std::int32_t>(ErrorOffset, -7);
    Require(X509_STORE_CTX_get_error_nid_postfix(Context(context)) == -7);
    Require(OnlyChanged(context, ErrorOffset, 4));
    RequireFault([] { X509_STORE_CTX_get_error_nid_postfix(nullptr); }, "X509_STORE_CTX_get_error_nid_postfix");
}

static void TestSetError() {
    TestContext context;
    X509_STORE_CTX_set_error_nid_postfix(Context(context), 10);
    Require(context.Read<std::int32_t>(ErrorOffset) == 10);
    Require(X509_STORE_CTX_get_error_nid_postfix(Context(context)) == 10);
    X509_STORE_CTX_set_error_nid_postfix(Context(context), -1);
    Require(context.Read<std::int32_t>(ErrorOffset) == -1);
    X509_STORE_CTX_set_error_nid_postfix(Context(context), 0);
    Require(context.Read<std::int32_t>(ErrorOffset) == 0);
    Require(OnlyChanged(context, ErrorOffset, 4));
    RequireFault([] { X509_STORE_CTX_set_error_nid_postfix(nullptr, 1); }, "X509_STORE_CTX_set_error_nid_postfix");
}

static void TestGetErrorDepth() {
    TestContext context;
    context.Write<std::int32_t>(ErrorDepthOffset, 0);
    Require(X509_STORE_CTX_get_error_depth_nid_postfix(Context(context)) == 0);
    context.Write<std::int32_t>(ErrorDepthOffset, 3);
    Require(X509_STORE_CTX_get_error_depth_nid_postfix(Context(context)) == 3);
    context.Write<std::int32_t>(ErrorOffset, 9);
    Require(X509_STORE_CTX_get_error_depth_nid_postfix(Context(context)) == 3);
    X509_STORE_CTX_set_error_nid_postfix(Context(context), 11);
    Require(X509_STORE_CTX_get_error_depth_nid_postfix(Context(context)) == 3);
    RequireFault([] { X509_STORE_CTX_get_error_depth_nid_postfix(nullptr); }, "X509_STORE_CTX_get_error_depth_nid_postfix");
}

static void TestGetCurrentCert() {
    TestContext context;
    int certificate = 0;
    context.Write<void*>(CurrentCertOffset, nullptr);
    Require(X509_STORE_CTX_get_current_cert_nid_postfix(Context(context)) == nullptr);
    context.Write<void*>(CurrentCertOffset, &certificate);
    Require(X509_STORE_CTX_get_current_cert_nid_postfix(Context(context)) == &certificate);
    Require(OnlyChanged(context, CurrentCertOffset, 8));
    RequireFault([] { X509_STORE_CTX_get_current_cert_nid_postfix(nullptr); }, "X509_STORE_CTX_get_current_cert_nid_postfix");
}

static void TestGetChain() {
    TestContext context;
    int chain = 0;
    context.Write<void*>(ChainOffset, nullptr);
    Require(X509_STORE_CTX_get_chain_nid_postfix(Context(context)) == nullptr);
    context.Write<void*>(ChainOffset, &chain);
    Require(X509_STORE_CTX_get_chain_nid_postfix(Context(context)) == &chain);
    Require(OnlyChanged(context, ChainOffset, 8));
    RequireFault([] { X509_STORE_CTX_get_chain_nid_postfix(nullptr); }, "X509_STORE_CTX_get_chain_nid_postfix");
}

static void TestGetExData() {
    RequireFault([] { X509_STORE_CTX_get_ex_data_nid_postfix(nullptr, 0); }, "X509_STORE_CTX_get_ex_data_nid_postfix");
    TestContext context;
    int first = 0;
    int second = 0;
    char* entries[2] {reinterpret_cast<char*>(&first), reinterpret_cast<char*>(&second)};
    LibreSslStack data {2, entries, 0, 2, nullptr};
    context.Write<void*>(ExDataOffset, nullptr);
    Require(X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 0) == nullptr);
    Require(X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 1) == nullptr);
    context.Write<void*>(ExDataOffset, &data);
    Require(X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 1) == &second);
    Require(X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 0) == &first);
    Require(X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 2) == nullptr);
    Require(X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), -1) == nullptr);
    Require(OnlyChanged(context, ExDataOffset, 8));
    Require(data.num == 2 && data.data == entries && entries[0] == reinterpret_cast<char*>(&first) && entries[1] == reinterpret_cast<char*>(&second));
}

static int APS5_VABI CompareCertificates(const void*, const void*) { return 0; }

static void TestGet1Chain() {
    RequireFault([] { X509_STORE_CTX_get1_chain_nid_postfix(nullptr); }, "X509_STORE_CTX_get1_chain_nid_postfix");
    TestContext context;
    context.Write<void*>(ChainOffset, nullptr);
    Require(X509_STORE_CTX_get1_chain_nid_postfix(Context(context)) == nullptr);
    Require(OnlyChanged(context, ChainOffset, 8));

    LibreSslX509 leaf {};
    LibreSslX509 intermediate {};
    LibreSslX509 root {};
    leaf.references = 1;
    intermediate.references = 2;
    root.references = 5;
    char* certificates[6] {reinterpret_cast<char*>(&leaf), reinterpret_cast<char*>(&intermediate), reinterpret_cast<char*>(&root)};
    LibreSslStack chain {3, certificates, 1, 6, CompareCertificates};
    context.Write<void*>(ChainOffset, &chain);
    LibreSslStack* copy = X509_STORE_CTX_get1_chain_nid_postfix(Context(context));
    Require(copy != nullptr && copy != &chain && copy->data != nullptr && copy->data != certificates);
    Require(copy->num == 3 && copy->numAlloc == 6 && copy->sorted == 1 && copy->comp == CompareCertificates);
    Require(copy->data[0] == certificates[0] && copy->data[1] == certificates[1] && copy->data[2] == certificates[2]);
    Require(leaf.references == 2 && intermediate.references == 3 && root.references == 6);
    Require(chain.num == 3 && chain.data == certificates && chain.numAlloc == 6);
    Require(X509_STORE_CTX_get_chain_nid_postfix(Context(context)) == &chain);
    Require(OnlyChanged(context, ChainOffset, 8));
    free_nid_postfix(copy->data);
    free_nid_postfix(copy);

    char* none[4] {};
    LibreSslStack empty {0, none, 0, 4, nullptr};
    context.Write<void*>(ChainOffset, &empty);
    copy = X509_STORE_CTX_get1_chain_nid_postfix(Context(context));
    Require(copy != nullptr && copy != &empty && copy->num == 0 && copy->numAlloc == 4 && copy->comp == nullptr);
    free_nid_postfix(copy->data);
    free_nid_postfix(copy);
    Require(leaf.references == 2 && intermediate.references == 3 && root.references == 6);
}

int allocations = 0;
int frees = 0;

void* APS5_VABI CountingAllocate(std::size_t size) {
    ++allocations;
    return std::malloc(size);
}

void APS5_VABI CountingFree(void* pointer) {
    if (pointer) ++frees;
    std::free(pointer);
}

void* APS5_VABI CountingCalloc(std::size_t count, std::size_t size) {
    ++allocations;
    return std::calloc(count, size);
}

void* APS5_VABI CountingReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

static void TestGet1ChainWithoutCapacity() {
    allocations = frees = 0;

    TestContext context;
    LibreSslStack empty {0, nullptr, 0, 0, nullptr};
    context.Write<void*>(ChainOffset, &empty);
    LibreSslStack* copy = X509_STORE_CTX_get1_chain_nid_postfix(Context(context));
    Require(copy != nullptr && copy != &empty && copy->num == 0 && copy->numAlloc == 0 && copy->comp == nullptr);
    Require(allocations == 2 && frees == 0);
    Require(OnlyChanged(context, ChainOffset, 8));
    free_nid_postfix(copy->data);
    free_nid_postfix(copy);
    Require(allocations == frees);
}

struct MappedRegion {
    void* ptr = nullptr;
    std::size_t size = 0;
    std::size_t pageSize = 0;

    explicit MappedRegion(std::size_t pages) {
#ifdef _WIN32
        SYSTEM_INFO info {};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        size = pages * pageSize;
        ptr = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(ptr != nullptr);
#else
        const long page = sysconf(_SC_PAGESIZE);
        pageSize = static_cast<std::size_t>(page > 0 ? page : 4096);
        size = pages * pageSize;
        ptr = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(ptr != MAP_FAILED);
#endif
    }

    ~MappedRegion() {
        if (!ptr) return;
#ifdef _WIN32
        VirtualFree(ptr, 0, MEM_RELEASE);
#else
        munmap(ptr, size);
#endif
    }

    void ProtectPage(std::size_t pageIndex, bool readOnly, bool inaccessible = false) {
        auto* const target = static_cast<std::uint8_t*>(ptr) + pageIndex * pageSize;
#ifdef _WIN32
        DWORD oldProtect = 0;
        const DWORD protect = inaccessible ? PAGE_NOACCESS : (readOnly ? PAGE_READONLY : PAGE_READWRITE);
        Require(VirtualProtect(target, pageSize, protect, &oldProtect) != 0);
#else
        const int protect = inaccessible ? PROT_NONE : (readOnly ? PROT_READ : (PROT_READ | PROT_WRITE));
        Require(mprotect(target, pageSize, protect) == 0);
#endif
    }
};

struct MappedPage : MappedRegion {
    explicit MappedPage(bool readOnly, bool inaccessible = false) : MappedRegion(1) {
        if (inaccessible || readOnly) ProtectPage(0, readOnly, inaccessible);
    }

    void SetProtection(bool readOnly, bool inaccessible = false) {
        ProtectPage(0, readOnly, inaccessible);
    }
};

std::uintptr_t watchAddress = 0;
std::size_t watchSize = 0;
std::size_t watchHits = 0;
MappedPage* writeUnlockPage = nullptr;
MappedPage* readUnlockPage = nullptr;
std::uintptr_t readWatchAddress = 0;
std::size_t readWatchSize = 0;
std::size_t readWatchHits = 0;

void WatchWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == watchAddress && bytes == watchSize) {
        ++watchHits;
        if (writeUnlockPage) writeUnlockPage->SetProtection(false, false);
    }
    errno = EIO;
}

void WatchReadHook(std::uintptr_t address, std::size_t bytes) {
    if (address == readWatchAddress && bytes == readWatchSize) {
        ++readWatchHits;
        if (readUnlockPage) readUnlockPage->SetProtection(false, false);
    }
    errno = EIO;
}

struct WriteHookScope {
    WriteHookScope(void* address, std::size_t bytes, MappedPage* unlock = nullptr) {
        writeUnlockPage = unlock;
        watchAddress = reinterpret_cast<std::uintptr_t>(address);
        watchSize = bytes;
        watchHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&WatchWriteHook);
    }

    ~WriteHookScope() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        writeUnlockPage = nullptr;
    }
};

struct ReadHookScope {
    ReadHookScope(MappedPage* page, void* address, std::size_t bytes) {
        readUnlockPage = page;
        readWatchAddress = reinterpret_cast<std::uintptr_t>(address);
        readWatchSize = bytes;
        readWatchHits = 0;
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&WatchReadHook);
    }

    ~ReadHookScope() {
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
        readUnlockPage = nullptr;
    }
};

static void TestGuestFaults() {
    MappedPage inaccessiblePage(false, true);
    auto* badContext = static_cast<LibreSslX509StoreContext*>(inaccessiblePage.ptr);
    auto* wrappedContext = reinterpret_cast<LibreSslX509StoreContext*>(~std::uintptr_t {0} - 15);

    for (LibreSslX509StoreContext* target : {badContext, wrappedContext}) {
        errno = 71;
        RequireFault([&] { X509_STORE_CTX_get_error_nid_postfix(target); }, "X509_STORE_CTX_get_error_nid_postfix");
        Require(errno == 71);
        RequireFault([&] { X509_STORE_CTX_set_error_nid_postfix(target, 5); }, "X509_STORE_CTX_set_error_nid_postfix");
        Require(errno == 71);
        RequireFault([&] { X509_STORE_CTX_get_error_depth_nid_postfix(target); }, "X509_STORE_CTX_get_error_depth_nid_postfix");
        Require(errno == 71);
        RequireFault([&] { X509_STORE_CTX_get_current_cert_nid_postfix(target); }, "X509_STORE_CTX_get_current_cert_nid_postfix");
        Require(errno == 71);
        RequireFault([&] { X509_STORE_CTX_get_chain_nid_postfix(target); }, "X509_STORE_CTX_get_chain_nid_postfix");
        Require(errno == 71);
        RequireFault([&] { X509_STORE_CTX_get_ex_data_nid_postfix(target, 0); }, "X509_STORE_CTX_get_ex_data_nid_postfix");
        Require(errno == 71);
        RequireFault([&] { X509_STORE_CTX_get1_chain_nid_postfix(target); }, "X509_STORE_CTX_get1_chain_nid_postfix");
        Require(errno == 71);
    }

    MappedPage readOnlyContextPage(false);
    auto* readOnlyContext = static_cast<LibreSslX509StoreContext*>(readOnlyContextPage.ptr);
    std::memset(readOnlyContextPage.ptr, 0, ContextSize);
    readOnlyContextPage.SetProtection(true);
    {
        auto* errorField = static_cast<std::uint8_t*>(readOnlyContextPage.ptr) + ErrorOffset;
        WriteHookScope hook(errorField, sizeof(std::int32_t));
        errno = 73;
        RequireFault([&] { X509_STORE_CTX_set_error_nid_postfix(readOnlyContext, 9); }, "X509_STORE_CTX_set_error_nid_postfix");
        Require(errno == 73);
        Require(watchHits == 1);
    }
    {
        auto* errorField = static_cast<std::uint8_t*>(readOnlyContextPage.ptr) + ErrorOffset;
        WriteHookScope hook(errorField, sizeof(std::int32_t), &readOnlyContextPage);
        errno = 72;
        X509_STORE_CTX_set_error_nid_postfix(readOnlyContext, 42);
        Require(errno == 72);
        Require(watchHits >= 1);
        Require(X509_STORE_CTX_get_error_nid_postfix(readOnlyContext) == 42);
    }

    TestContext context;
    context.Write<void*>(ExDataOffset, inaccessiblePage.ptr);
    errno = 74;
    RequireFault([&] { X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 0); }, "X509_STORE_CTX_get_ex_data_nid_postfix");
    Require(errno == 74);

    LibreSslStack badExData {2, static_cast<char**>(inaccessiblePage.ptr), 0, 2, nullptr};
    context.Write<void*>(ExDataOffset, &badExData);
    errno = 75;
    RequireFault([&] { X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 1); }, "X509_STORE_CTX_get_ex_data_nid_postfix");
    Require(errno == 75);

    LibreSslStack wrappedExData {2, reinterpret_cast<char**>(~std::uintptr_t {0} - 7), 0, 2, nullptr};
    context.Write<void*>(ExDataOffset, &wrappedExData);
    errno = 76;
    RequireFault([&] { X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 1); }, "X509_STORE_CTX_get_ex_data_nid_postfix");
    Require(errno == 76);

    LibreSslStack nullExData {1, nullptr, 0, 1, nullptr};
    context.Write<void*>(ExDataOffset, &nullExData);
    bool threwNullExData = false;
    try {
        (void)X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 0);
    } catch (const std::invalid_argument&) {
        threwNullExData = true;
    }
    Require(threwNullExData);
    Require(X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), -1) == nullptr);
    Require(X509_STORE_CTX_get_ex_data_nid_postfix(Context(context), 1) == nullptr);

    auto* badChain = static_cast<LibreSslStack*>(inaccessiblePage.ptr);
    context.Write<void*>(ChainOffset, badChain);
    errno = 79;
    RequireFault([&] { X509_STORE_CTX_get1_chain_nid_postfix(Context(context)); }, "X509_STORE_CTX_get1_chain_nid_postfix");
    Require(errno == 79);

    LibreSslStack zeroWithBadData {0, static_cast<char**>(inaccessiblePage.ptr), 0, 0, nullptr};
    context.Write<void*>(ChainOffset, &zeroWithBadData);
    allocations = frees = 0;
    errno = 81;
    LibreSslStack* zeroCopy = X509_STORE_CTX_get1_chain_nid_postfix(Context(context));
    Require(zeroCopy != nullptr && zeroCopy->num == 0 && zeroCopy->numAlloc == 0 && errno == 81);
    free_nid_postfix(zeroCopy->data);
    free_nid_postfix(zeroCopy);
    Require(allocations == 2 && frees == 2);

    LibreSslStack badDataChain {2, static_cast<char**>(inaccessiblePage.ptr), 0, 2, nullptr};
    context.Write<void*>(ChainOffset, &badDataChain);
    allocations = frees = 0;
    errno = 83;
    RequireFault([&] { X509_STORE_CTX_get1_chain_nid_postfix(Context(context)); }, "X509_STORE_CTX_get1_chain_nid_postfix");
    Require(errno == 83 && allocations == 0 && frees == 0);

    LibreSslStack hugeBadDataChain {0x10000000, static_cast<char**>(inaccessiblePage.ptr), 0, 0x10000000, nullptr};
    context.Write<void*>(ChainOffset, &hugeBadDataChain);
    allocations = frees = 0;
    errno = 84;
    RequireFault([&] { X509_STORE_CTX_get1_chain_nid_postfix(Context(context)); }, "X509_STORE_CTX_get1_chain_nid_postfix");
    Require(errno == 84 && allocations == 0 && frees == 0);

    LibreSslStack wrappedDataChain {2, reinterpret_cast<char**>(~std::uintptr_t {0} - 7), 0, 2, nullptr};
    context.Write<void*>(ChainOffset, &wrappedDataChain);
    allocations = frees = 0;
    errno = 85;
    RequireFault([&] { X509_STORE_CTX_get1_chain_nid_postfix(Context(context)); }, "X509_STORE_CTX_get1_chain_nid_postfix");
    Require(errno == 85 && allocations == 0 && frees == 0);

    MappedPage writableCertPage(false);
    MappedPage readOnlyCertPage(false);
    auto* writableCert = static_cast<LibreSslX509*>(writableCertPage.ptr);
    auto* readOnlyCert = static_cast<LibreSslX509*>(readOnlyCertPage.ptr);
    std::memset(writableCert, 0, sizeof(*writableCert));
    std::memset(readOnlyCert, 0, sizeof(*readOnlyCert));
    writableCert->references = 4;
    readOnlyCert->references = 7;
    readOnlyCertPage.SetProtection(true);

    char* mixedCerts[3] {
        reinterpret_cast<char*>(writableCert),
        reinterpret_cast<char*>(writableCert),
        reinterpret_cast<char*>(readOnlyCert),
    };
    LibreSslStack mixedChain {3, mixedCerts, 0, 3, nullptr};
    context.Write<void*>(ChainOffset, &mixedChain);
    allocations = frees = 0;
    errno = 89;
    RequireFault([&] { X509_STORE_CTX_get1_chain_nid_postfix(Context(context)); }, "X509_STORE_CTX_get1_chain_nid_postfix");
    Require(errno == 89);
    Require(writableCert->references == 4);
    Require(allocations == 0 && frees == 0);

    readOnlyCertPage.SetProtection(false, true);
    allocations = frees = 0;
    errno = 91;
    RequireFault([&] { X509_STORE_CTX_get1_chain_nid_postfix(Context(context)); }, "X509_STORE_CTX_get1_chain_nid_postfix");
    Require(errno == 91);
    Require(writableCert->references == 4);
    Require(allocations == 0 && frees == 0);

    readOnlyCertPage.SetProtection(false, false);
    auto* writableRefs = static_cast<std::uint8_t*>(writableCertPage.ptr) + offsetof(LibreSslX509, references);
    char* validCerts[2] {reinterpret_cast<char*>(writableCert), reinterpret_cast<char*>(writableCert)};
    LibreSslStack validChain {2, validCerts, 0, 2, nullptr};
    context.Write<void*>(ChainOffset, &validChain);
    allocations = frees = 0;
    {
        WriteHookScope hook(writableRefs, sizeof(std::int32_t));
        errno = 93;
        LibreSslStack* copy = X509_STORE_CTX_get1_chain_nid_postfix(Context(context));
        Require(copy != nullptr);
        Require(errno == 93);
        Require(watchHits == 2);
        Require(writableCert->references == 6);
        free_nid_postfix(copy->data);
        free_nid_postfix(copy);
        Require(allocations == 2 && frees == 2);
    }

    MappedPage trappedDataPage(false);
    auto* trappedData = static_cast<char**>(trappedDataPage.ptr);
    trappedData[0] = reinterpret_cast<char*>(writableCert);
    trappedDataPage.SetProtection(false, true);
    LibreSslStack trappedDataChain {1, trappedData, 0, 1, nullptr};
    context.Write<void*>(ChainOffset, &trappedDataChain);
    allocations = frees = 0;
    {
        ReadHookScope hook(&trappedDataPage, trappedData, sizeof(char*));
        errno = 94;
        LibreSslStack* copy = X509_STORE_CTX_get1_chain_nid_postfix(Context(context));
        Require(copy != nullptr && copy->num == 1 && copy->data[0] == reinterpret_cast<char*>(writableCert));
        Require(errno == 94 && readWatchHits == 1 && writableCert->references == 7);
        free_nid_postfix(copy->data);
        free_nid_postfix(copy);
        Require(allocations == 2 && frees == 2);
    }

    char* singleTrappedCert[1] {reinterpret_cast<char*>(writableCert)};
    LibreSslStack trappedCertChain {1, singleTrappedCert, 0, 1, nullptr};
    context.Write<void*>(ChainOffset, &trappedCertChain);
    writableCertPage.SetProtection(false, true);
    allocations = frees = 0;
    {
        ReadHookScope hook(&writableCertPage, writableRefs, sizeof(std::int32_t));
        errno = 95;
        LibreSslStack* copy = X509_STORE_CTX_get1_chain_nid_postfix(Context(context));
        Require(copy != nullptr && copy->num == 1 && errno == 95 && readWatchHits == 1 && writableCert->references == 8);
        free_nid_postfix(copy->data);
        free_nid_postfix(copy);
        Require(allocations == 2 && frees == 2);
    }

    std::vector<char*> manyCerts(300, reinterpret_cast<char*>(writableCert));
    LibreSslStack manyChain {static_cast<int>(manyCerts.size()), manyCerts.data(), 0, static_cast<int>(manyCerts.size()), nullptr};
    context.Write<void*>(ChainOffset, &manyChain);
    allocations = frees = 0;
    LibreSslStack* manyCopy = X509_STORE_CTX_get1_chain_nid_postfix(Context(context));
    Require(manyCopy != nullptr && manyCopy->num == 300 && manyCopy->numAlloc == 300);
    Require(writableCert->references == 308);
    free_nid_postfix(manyCopy->data);
    free_nid_postfix(manyCopy);
    Require(allocations == 2 && frees == 2);

    MappedRegion straddle(2);
    auto* straddleBytes = static_cast<std::uint8_t*>(straddle.ptr) + straddle.pageSize - ErrorOffset - 2;
    std::memset(straddleBytes, 0, ContextSize);
    auto* straddleContext = reinterpret_cast<LibreSslX509StoreContext*>(straddleBytes);
    X509_STORE_CTX_set_error_nid_postfix(straddleContext, 0x12345678);
    Require(X509_STORE_CTX_get_error_nid_postfix(straddleContext) == 0x12345678);
    const std::int32_t expectedError = 0x12345678;
    unsigned char expectedLowBytes[2] {};
    std::memcpy(expectedLowBytes, &expectedError, sizeof(expectedLowBytes));
    auto* const straddleErrorLow = straddleBytes + ErrorOffset;
    straddle.ProtectPage(1, true, false);
    errno = 96;
    RequireFault([&] { X509_STORE_CTX_set_error_nid_postfix(straddleContext, 0x01020304); }, "X509_STORE_CTX_set_error_nid_postfix");
    Require(errno == 96);
    Require(std::memcmp(straddleErrorLow, expectedLowBytes, sizeof(expectedLowBytes)) == 0);
    straddle.ProtectPage(1, false, true);
    errno = 96;
    RequireFault([&] { X509_STORE_CTX_get_error_nid_postfix(straddleContext); }, "X509_STORE_CTX_get_error_nid_postfix");
    Require(errno == 96);
    RequireFault([&] { X509_STORE_CTX_set_error_nid_postfix(straddleContext, 0x01020304); }, "X509_STORE_CTX_set_error_nid_postfix");
    Require(errno == 96);
    Require(std::memcmp(straddleErrorLow, expectedLowBytes, sizeof(expectedLowBytes)) == 0);

    auto* misaligned = reinterpret_cast<char*>(writableCertPage.ptr) + 1;
    char* misalignedCerts[1] {misaligned};
    LibreSslStack misalignedChain {1, misalignedCerts, 0, 1, nullptr};
    context.Write<void*>(ChainOffset, &misalignedChain);
    allocations = frees = 0;
    errno = 97;
    RequireFault([&] { X509_STORE_CTX_get1_chain_nid_postfix(Context(context)); }, "X509_STORE_CTX_get1_chain_nid_postfix");
    Require(errno == 97);
    Require(allocations == 0 && frees == 0);

    auto* wrappedCert = reinterpret_cast<char*>(~std::uintptr_t {0} - 15);
    char* wrappedCerts[1] {wrappedCert};
    LibreSslStack wrappedChain {1, wrappedCerts, 0, 1, nullptr};
    context.Write<void*>(ChainOffset, &wrappedChain);
    allocations = frees = 0;
    errno = 99;
    RequireFault([&] { X509_STORE_CTX_get1_chain_nid_postfix(Context(context)); }, "X509_STORE_CTX_get1_chain_nid_postfix");
    Require(errno == 99);
    Require(allocations == 0 && frees == 0);
}

int main() {
    std::array<void*, 10> heap {
        reinterpret_cast<void*>(CountingAllocate), reinterpret_cast<void*>(CountingFree), reinterpret_cast<void*>(CountingCalloc),
        reinterpret_cast<void*>(CountingReallocate), reinterpret_cast<void*>(UnexpectedAlign), reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign)};
    ApplicationHeapRegister_nid_no_patch(heap.data());
    TestGetError();
    TestSetError();
    TestGetErrorDepth();
    TestGetCurrentCert();
    TestGetChain();
    TestGetExData();
    TestGet1Chain();
    TestGet1ChainWithoutCapacity();
    TestGuestFaults();
    std::puts("libSceLibreSsl X509_STORE_CTX tests passed");
}
