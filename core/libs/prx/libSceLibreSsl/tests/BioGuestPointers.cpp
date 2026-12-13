#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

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
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using LibreSsl::Bio;
using LibreSsl::BioBuffer;
using LibreSsl::BioInfoCallback;
using LibreSsl::BioMethod;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL BIO guest pointer check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

int allocations = 0;

void* APS5_VABI Allocate(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    if (pointer) ++allocations;
    return pointer;
}

void APS5_VABI Free(void* pointer) {
    if (pointer) --allocations;
    std::free(pointer);
}

void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t size) {
    void* pointer = std::calloc(count ? count : 1, size ? size : 1);
    if (pointer) ++allocations;
    return pointer;
}

void* APS5_VABI Reallocate(void* pointer, std::size_t size) {
    void* moved = std::realloc(pointer, size ? size : 1);
    if (moved && !pointer) ++allocations;
    return moved;
}

void* APS5_VABI Align(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

void InitializeHeap() {
    const std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Free), reinterpret_cast<void*>(AllocateZeroed),
        reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align), reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

int methodCalls = 0;
int callbackCalls = 0;
std::int64_t callbackResult = 1;

int APS5_VABI StubWrite(Bio*, const char*, int size) {
    ++methodCalls;
    return size;
}

int APS5_VABI StubPuts(Bio*, const char* source) {
    ++methodCalls;
    return source ? static_cast<int>(std::strlen(source)) : 0;
}

std::int64_t APS5_VABI StubControl(Bio*, int, std::int64_t argument, void*) {
    ++methodCalls;
    return argument + 10;
}

int APS5_VABI StubDestroy(Bio*) {
    ++methodCalls;
    return 1;
}

std::int64_t APS5_VABI StubCallbackControl(Bio*, int, BioInfoCallback) {
    ++methodCalls;
    return 1;
}

int alternateMethodCalls = 0;
const BioMethod* swappedMethod = nullptr;

int APS5_VABI AlternateWrite(Bio*, const char*, int size) {
    ++alternateMethodCalls;
    return size;
}

std::int64_t APS5_VABI StubBioCallback(Bio*, int, const char*, int, std::int64_t, std::int64_t) {
    ++callbackCalls;
    return callbackResult;
}

std::int64_t APS5_VABI InitializingCallback(Bio* bio, int operation, const char*, int, std::int64_t, std::int64_t result) {
    if (operation == 3) bio->initialized = 1;
    return result;
}

std::int64_t APS5_VABI ReconfiguringCallback(Bio* bio, int operation, const char*, int, std::int64_t, std::int64_t result) {
    if (operation == 3) {
        bio->initialized = 1;
        bio->method = swappedMethod;
    }
    return result;
}

void APS5_VABI DummyInfo(Bio*, int, const char*, int, std::int64_t, std::int64_t) {}

bool sslFreeExCallbackRan = false;

void APS5_VABI UpdateBioOnSslFree(void*, void* pointer, LibreSslExData*, int, std::int64_t, void*) {
    sslFreeExCallbackRan = true;
    auto* bio = static_cast<Bio*>(pointer);
    if (bio) bio->callbackArgument = reinterpret_cast<char*>(bio);
}

template <typename TCall>
void ExpectRuntimeError(TCall call, std::source_location location = std::source_location::current()) {
    methodCalls = 0;
    callbackCalls = 0;
    errno = E2BIG;
    bool threw = false;
    try {
        call();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw, location);
    Require(errno == E2BIG, location);
    Require(methodCalls == 0 && callbackCalls == 0, location);
}

std::size_t digestWriteHookCalls = 0;

void DigestHostWriteHook(std::uintptr_t, std::size_t) {
    ++digestWriteHookCalls;
    errno = 99;
}

struct HostWriteHookGuard {
    explicit HostWriteHookGuard(void (*hook)(std::uintptr_t, std::size_t)) {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(hook);
    }
    ~HostWriteHookGuard() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

template <typename TCall>
void ExpectDigestRuntimeError(TCall call, std::source_location location = std::source_location::current()) {
    errno = 73;
    bool threw = false;
    try {
        call();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw, location);
    Require(errno == 73, location);
}

struct GuardedPages {
    std::size_t pageSize = 0;
    std::uint8_t* base = nullptr;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096u;
        void* mapped = mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<std::uint8_t*>(mapped);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, 2 * pageSize);
#endif
    }

    void SetPage(std::size_t index, bool read, bool write) {
        auto* page = base + index * pageSize;
#ifdef _WIN32
        DWORD protect = PAGE_NOACCESS;
        if (read && write) protect = PAGE_READWRITE;
        else if (read) protect = PAGE_READONLY;
        DWORD previous = 0;
        Require(VirtualProtect(page, pageSize, protect, &previous) != 0);
#else
        int protect = PROT_NONE;
        if (read && write) protect = PROT_READ | PROT_WRITE;
        else if (read) protect = PROT_READ;
        Require(mprotect(page, pageSize, protect) == 0);
#endif
    }
};

GuardedPages* protectPages = nullptr;

int APS5_VABI FlipReadOnlyWrite(Bio*, const char*, int size) {
    ++methodCalls;
    if (protectPages) protectPages->SetPage(1, true, false);
    return size;
}

void CheckBioGuestPointers() {
    GuardedPages pages;
    const std::size_t page = pages.pageSize;

    const BioMethod customMethod{0x7f, "custom", StubWrite, nullptr, StubPuts, nullptr, StubControl, nullptr, StubDestroy, StubCallbackControl};
    Bio validBio{};
    validBio.method = &customMethod;
    validBio.initialized = 1;
    validBio.shutdown = 1;
    validBio.references = 1;

    BioBuffer validBuffer{};
    LibreSslSslInternal validInternal{};
    LibreSslSsl validSsl{};
    validSsl.internal = &validInternal;

    std::memcpy(pages.base, &customMethod, sizeof(customMethod));
    std::memcpy(pages.base + 256, &validBio, sizeof(validBio));
    std::memcpy(pages.base + 512, &validBuffer, sizeof(validBuffer));
    std::memcpy(pages.base + 640, &validInternal, sizeof(validInternal));
    std::memcpy(pages.base + 1280, &validSsl, sizeof(validSsl));
    pages.SetPage(0, true, false);
    pages.SetPage(1, false, false);

    const auto* roMethod = reinterpret_cast<const BioMethod*>(pages.base);
    auto* roBio = reinterpret_cast<Bio*>(pages.base + 256);
    auto* roBuffer = reinterpret_cast<BioBuffer*>(pages.base + 512);
    auto* roInternal = reinterpret_cast<LibreSslSslInternal*>(pages.base + 640);
    auto* roSsl = reinterpret_cast<LibreSslSsl*>(pages.base + 1280);
    auto* noAccess = pages.base + page;
    auto* unmapped = reinterpret_cast<void*>(std::uintptr_t{1});

    bool invalidMethodThrew = false;
    try {
        BIO_new_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        invalidMethodThrew = true;
    }
    Require(invalidMethodThrew && allocations == 0);

    ExpectRuntimeError([&] { BIO_new_nid_postfix(reinterpret_cast<const BioMethod*>(unmapped)); });
    Require(allocations == 0);
    ExpectRuntimeError([&] { BIO_new_nid_postfix(reinterpret_cast<const BioMethod*>(noAccess)); });
    Require(allocations == 0);

    Bio* createdRo = BIO_new_nid_postfix(roMethod);
    Require(createdRo != nullptr && allocations == 1);
    createdRo->initialized = 1;
    methodCalls = 0;
    Require(BIO_ctrl_nid_postfix(createdRo, 1, 5, nullptr) == 15 && methodCalls == 1);
    Require(BIO_write_nid_postfix(createdRo, "abcd", 4) == 4 && createdRo->bytesWritten == 4 && methodCalls == 2);
    Require(BIO_puts_nid_postfix(createdRo, "xyz") == 3 && createdRo->bytesWritten == 7 && methodCalls == 3);
    Require(BIO_free_nid_postfix(createdRo) == 1 && methodCalls == 4 && allocations == 0);

    Require(BIO_free_nid_postfix(nullptr) == 0);
    Require(BIO_ctrl_nid_postfix(nullptr, 1, 0, nullptr) == 0);
    Require(BIO_write_nid_postfix(reinterpret_cast<Bio*>(unmapped), "abc", -1) == 0);
    Require(BIO_puts_nid_postfix(nullptr, "abc") == -2);

    std::array<unsigned char, sizeof(Bio)> roSnapshot{};
    std::memcpy(roSnapshot.data(), roBio, sizeof(Bio));
    for (Bio* badBio : {reinterpret_cast<Bio*>(unmapped), reinterpret_cast<Bio*>(noAccess), roBio}) {
        ExpectRuntimeError([&] { BIO_free_nid_postfix(badBio); });
        ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(badBio, 8, 0, nullptr); });
        ExpectRuntimeError([&] { BIO_write_nid_postfix(badBio, "abc", 3); });
        ExpectRuntimeError([&] { BIO_puts_nid_postfix(badBio, "abc"); });
    }
    Require(std::memcmp(roBio, roSnapshot.data(), sizeof(Bio)) == 0);

    Bio* bio = BIO_new_nid_postfix(roMethod);
    Require(bio != nullptr && allocations == 1);
    bio->initialized = 1;
    for (const BioMethod* badMethod : {reinterpret_cast<const BioMethod*>(unmapped), reinterpret_cast<const BioMethod*>(noAccess)}) {
        bio->method = badMethod;
        ExpectRuntimeError([&] { BIO_free_nid_postfix(bio); });
        Require(bio->references == 1 && allocations == 1);
        ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(bio, 1, 0, nullptr); });
        ExpectRuntimeError([&] { BIO_write_nid_postfix(bio, "a", 1); });
        ExpectRuntimeError([&] { BIO_puts_nid_postfix(bio, "a"); });

        bio->callback = StubBioCallback;
        callbackResult = 1;
        ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(bio, 1, 0, nullptr); });
        ExpectRuntimeError([&] { BIO_write_nid_postfix(bio, "a", 1); });
        ExpectRuntimeError([&] { BIO_puts_nid_postfix(bio, "a"); });
        bio->callback = nullptr;
    }

    bio->callback = StubBioCallback;
    callbackResult = 0;
    bio->method = reinterpret_cast<const BioMethod*>(unmapped);
    callbackCalls = 0;
    Require(BIO_free_nid_postfix(bio) == 0 && callbackCalls == 1 && bio->references == 0 && allocations == 1);

    bio->references = 1;
    callbackResult = 1;
    callbackCalls = 0;
    errno = E2BIG;
    bool threwAfterCallback = false;
    try {
        BIO_free_nid_postfix(bio);
    } catch (const std::runtime_error&) {
        threwAfterCallback = true;
    }
    Require(threwAfterCallback && errno == E2BIG && callbackCalls == 1 && allocations == 1);

    bio->callback = nullptr;
    bio->method = roMethod;
    bio->references = 2;
    methodCalls = 0;
    Require(BIO_free_nid_postfix(bio) == 1 && methodCalls == 0 && bio->references == 1 && allocations == 1);
    Require(BIO_free_nid_postfix(bio) == 1 && methodCalls == 1 && allocations == 0);

    pages.SetPage(0, true, true);
    pages.SetPage(1, true, true);
    auto* straddleMethod = reinterpret_cast<BioMethod*>(pages.base + page - 16);
    std::memcpy(straddleMethod, &customMethod, sizeof(customMethod));
    pages.SetPage(0, true, false);
    pages.SetPage(1, false, false);
    ExpectRuntimeError([&] { BIO_new_nid_postfix(straddleMethod); });
    Require(allocations == 0);
    Bio* straddleMethodOwner = BIO_new_nid_postfix(&customMethod);
    straddleMethodOwner->initialized = 1;
    straddleMethodOwner->method = straddleMethod;
    ExpectRuntimeError([&] { BIO_free_nid_postfix(straddleMethodOwner); });
    ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(straddleMethodOwner, 1, 0, nullptr); });
    ExpectRuntimeError([&] { BIO_write_nid_postfix(straddleMethodOwner, "a", 1); });
    ExpectRuntimeError([&] { BIO_puts_nid_postfix(straddleMethodOwner, "a"); });
    straddleMethodOwner->method = &customMethod;
    Require(BIO_free_nid_postfix(straddleMethodOwner) == 1 && allocations == 0);

    pages.SetPage(0, true, true);
    pages.SetPage(1, true, true);
    auto* straddleBio = reinterpret_cast<Bio*>(pages.base + page - 16);
    std::memcpy(straddleBio, &validBio, sizeof(validBio));
    std::array<unsigned char, 16> straddlePrefix{};
    std::memcpy(straddlePrefix.data(), straddleBio, 16);
    pages.SetPage(1, true, false);
    ExpectRuntimeError([&] { BIO_free_nid_postfix(straddleBio); });
    ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(straddleBio, 1, 0, nullptr); });
    ExpectRuntimeError([&] { BIO_write_nid_postfix(straddleBio, "a", 1); });
    ExpectRuntimeError([&] { BIO_puts_nid_postfix(straddleBio, "a"); });
    Require(std::memcmp(straddleBio, straddlePrefix.data(), 16) == 0);

    pages.SetPage(1, false, false);
    ExpectRuntimeError([&] { BIO_free_nid_postfix(straddleBio); });
    ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(straddleBio, 1, 0, nullptr); });
    ExpectRuntimeError([&] { BIO_write_nid_postfix(straddleBio, "a", 1); });
    ExpectRuntimeError([&] { BIO_puts_nid_postfix(straddleBio, "a"); });
    Require(std::memcmp(straddleBio, straddlePrefix.data(), 16) == 0);

    char readOut[8]{};
    const BioMethod* memMethod = BIO_s_mem_nid_postfix();
    ExpectRuntimeError([&] { memMethod->read(reinterpret_cast<Bio*>(noAccess), readOut, 4); });
    ExpectRuntimeError([&] { memMethod->write(reinterpret_cast<Bio*>(noAccess), "a", 1); });
    ExpectRuntimeError([&] { memMethod->control(reinterpret_cast<Bio*>(noAccess), 2, 0, nullptr); });

    pages.SetPage(0, true, false);
    Bio* memBio = BIO_new_nid_postfix(memMethod);
    Require(memBio != nullptr && memBio->data != nullptr);
    void* realMemData = memBio->data;
    for (void* badBuffer : {static_cast<void*>(noAccess), static_cast<void*>(roBuffer)}) {
        memBio->data = badBuffer;
        ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(memBio, 2, 0, nullptr); });
        ExpectRuntimeError([&] { BIO_write_nid_postfix(memBio, "a", 1); });
        ExpectRuntimeError([&] { memMethod->read(memBio, readOut, 4); });
    }
    memBio->data = realMemData;
    Require(BIO_free_nid_postfix(memBio) == 1 && allocations == 0);

    const BioMethod* sslMethod = BIO_f_ssl_nid_postfix();
    Bio* sslBio = BIO_new_nid_postfix(sslMethod);
    Require(sslBio != nullptr && sslBio->data != nullptr);
    void** attachedSsl = static_cast<void**>(sslBio->data);

    *attachedSsl = noAccess;
    ExpectRuntimeError([&] { sslMethod->callbackControl(sslBio, 14, DummyInfo); });

    LibreSslSsl sslCopy{};
    sslCopy.internal = roInternal;
    *attachedSsl = &sslCopy;
    ExpectRuntimeError([&] { sslMethod->callbackControl(sslBio, 14, DummyInfo); });

    sslCopy.internal = &validInternal;
    sslCopy.rbio = roBio;
    ExpectRuntimeError([&] { sslMethod->callbackControl(sslBio, 15, DummyInfo); });

    Bio* forward = BIO_new_nid_postfix(roMethod);
    Require(forward != nullptr);
    forward->method = reinterpret_cast<const BioMethod*>(noAccess);
    sslCopy.rbio = forward;
    ExpectRuntimeError([&] { sslMethod->callbackControl(sslBio, 15, DummyInfo); });
    forward->method = roMethod;
    methodCalls = 0;
    Require(sslMethod->callbackControl(sslBio, 15, DummyInfo) == 1 && methodCalls == 1);

    validInternal.infoCallback = nullptr;
    *attachedSsl = roSsl;
    Require(sslMethod->callbackControl(sslBio, 14, DummyInfo) == 1 && validInternal.infoCallback == reinterpret_cast<void*>(DummyInfo));

    pages.SetPage(0, true, true);
    pages.SetPage(1, true, true);
    auto* straddleSsl = reinterpret_cast<LibreSslSsl*>(pages.base + page - 16);
    std::memcpy(straddleSsl, &validSsl, sizeof(validSsl));
    pages.SetPage(0, true, false);
    pages.SetPage(1, false, false);
    *attachedSsl = straddleSsl;
    ExpectRuntimeError([&] { sslMethod->callbackControl(sslBio, 14, DummyInfo); });

    *attachedSsl = nullptr;
    Require(BIO_free_nid_postfix(forward) == 1 && BIO_free_nid_postfix(sslBio) == 1 && allocations == 0);

    {
        const BioMethod probeMethod{0x7f, "probe", StubWrite, nullptr, StubPuts, nullptr, StubControl, nullptr, StubDestroy, StubCallbackControl};
        Bio probe{};
        probe.method = &probeMethod;
        probe.references = 1;
        probe.callback = InitializingCallback;
        methodCalls = 0;
        Require(BIO_write_nid_postfix(&probe, "abc", 3) == 3 && methodCalls == 1 && probe.bytesWritten == 3);
    }

    {
        const BioMethod replacementMethod{0x7f, "replacement", AlternateWrite, nullptr, StubPuts, nullptr, StubControl, nullptr, StubDestroy, StubCallbackControl};
        Bio swapBio{};
        swapBio.method = &customMethod;
        swapBio.references = 1;
        swapBio.callback = ReconfiguringCallback;
        swappedMethod = &replacementMethod;
        methodCalls = 0;
        alternateMethodCalls = 0;
        Require(BIO_write_nid_postfix(&swapBio, "abcd", 4) == 4 && methodCalls == 0 && alternateMethodCalls == 1 && swapBio.bytesWritten == 4);

        swapBio.initialized = 0;
        swapBio.method = &customMethod;
        swappedMethod = reinterpret_cast<const BioMethod*>(noAccess);
        alternateMethodCalls = 0;
        ExpectRuntimeError([&] { BIO_write_nid_postfix(&swapBio, "efgh", 4); });
        Require(alternateMethodCalls == 0 && swapBio.bytesWritten == 4);
        swappedMethod = nullptr;
    }

    {
        Bio* memBio = BIO_new_nid_postfix(memMethod);
        Require(memBio != nullptr && memBio->data != nullptr);
        void* realMemData = memBio->data;
        const BioBuffer sampleBuffer{4, reinterpret_cast<char*>(pages.base), 16};
        for (const bool secondReadable : {true, false}) {
            pages.SetPage(0, true, true);
            pages.SetPage(1, true, true);
            auto* straddleBuffer = reinterpret_cast<BioBuffer*>(pages.base + page - 8);
            std::memcpy(straddleBuffer, &sampleBuffer, sizeof(sampleBuffer));
            std::array<unsigned char, 8> prefix{};
            std::memcpy(prefix.data(), straddleBuffer, 8);
            pages.SetPage(1, secondReadable, false);
            memBio->data = straddleBuffer;
            ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(memBio, 2, 0, nullptr); });
            ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(memBio, 10, 0, nullptr); });
            ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(memBio, 1, 0, nullptr); });
            ExpectRuntimeError([&] { BIO_write_nid_postfix(memBio, "a", 1); });
            ExpectRuntimeError([&] { memMethod->read(memBio, readOut, 4); });
            ExpectRuntimeError([&] { memMethod->gets(memBio, readOut, 4); });
            Require(std::memcmp(straddleBuffer, prefix.data(), 8) == 0);
        }

        for (const bool secondReadable : {true, false}) {
            pages.SetPage(0, true, true);
            pages.SetPage(1, true, true);
            auto* straddleBytes = reinterpret_cast<char*>(pages.base + page - 4);
            std::memcpy(straddleBytes, "ABCD1234", 8);
            BioBuffer dataStraddle{4, straddleBytes, 16};
            pages.SetPage(1, secondReadable, false);
            memBio->data = &dataStraddle;
            ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(memBio, 1, 0, nullptr); });
            Require(std::memcmp(straddleBytes, "ABCD", 4) == 0 && dataStraddle.length == 4);
        }

        memBio->data = realMemData;
        pages.SetPage(0, true, false);
        pages.SetPage(1, false, false);
        Require(BIO_free_nid_postfix(memBio) == 1 && allocations == 0);
    }

    {
        Bio* memBio = BIO_new_nid_postfix(memMethod);
        Require(memBio != nullptr);
        Require(BIO_write_nid_postfix(memBio, "hello", 5) == 5);
        char* currentData = nullptr;
        Require(BIO_ctrl_nid_postfix(memBio, 3, 0, &currentData) == 5 && currentData != nullptr);
        Require(BIO_write_nid_postfix(memBio, currentData + 1, 3) == 3);
        Require(BIO_ctrl_nid_postfix(memBio, 3, 0, &currentData) == 8);
        Require(std::memcmp(currentData, "helloell", 8) == 0);
        ExpectRuntimeError([&] { BIO_write_nid_postfix(memBio, reinterpret_cast<const char*>(noAccess), 64); });
        char* afterFail = nullptr;
        Require(BIO_ctrl_nid_postfix(memBio, 3, 0, &afterFail) == 8 && std::memcmp(afterFail, "helloell", 8) == 0);
        Require(BIO_free_nid_postfix(memBio) == 1 && allocations == 0);
    }

    {
        Bio* badSslBio = BIO_new_nid_postfix(sslMethod);
        Require(badSslBio != nullptr && badSslBio->data != nullptr);
        void* realSslData = badSslBio->data;
        std::array<unsigned char, 48> validSslBytes{};
        std::memcpy(validSslBytes.data(), realSslData, validSslBytes.size());

        pages.SetPage(0, true, true);
        std::memcpy(pages.base + 1536, validSslBytes.data(), validSslBytes.size());
        pages.SetPage(0, true, false);
        pages.SetPage(1, false, false);
        for (void* badData : {static_cast<void*>(noAccess), static_cast<void*>(pages.base + 1536)}) {
            badSslBio->data = badData;
            ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(badSslBio, 8, 0, nullptr); });
            ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(badSslBio, 9, 0, nullptr); });
            ExpectRuntimeError([&] { sslMethod->callbackControl(badSslBio, 14, DummyInfo); });
            ExpectRuntimeError([&] { sslMethod->destroy(badSslBio); });
        }

        for (const bool secondReadable : {true, false}) {
            pages.SetPage(0, true, true);
            pages.SetPage(1, true, true);
            auto* straddleState = pages.base + page - 16;
            std::memcpy(straddleState, validSslBytes.data(), validSslBytes.size());
            pages.SetPage(1, secondReadable, false);
            badSslBio->data = straddleState;
            ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(badSslBio, 8, 0, nullptr); });
            ExpectRuntimeError([&] { sslMethod->callbackControl(badSslBio, 14, DummyInfo); });
            ExpectRuntimeError([&] { sslMethod->destroy(badSslBio); });
            Require(std::memcmp(straddleState, validSslBytes.data(), 16) == 0);
        }

        badSslBio->data = realSslData;
        pages.SetPage(0, true, false);
        pages.SetPage(1, false, false);
        Require(BIO_free_nid_postfix(badSslBio) == 1 && allocations == 0);
    }

    {
        pages.SetPage(0, true, true);
        pages.SetPage(1, true, true);
        auto* toctouBio = reinterpret_cast<Bio*>(pages.base + page - 16);
        std::memcpy(toctouBio, &validBio, sizeof(validBio));
        const BioMethod flipMethod{0x7f, "flip", FlipReadOnlyWrite, nullptr, StubPuts, nullptr, StubControl, nullptr, StubDestroy, StubCallbackControl};
        toctouBio->method = &flipMethod;
        protectPages = &pages;
        methodCalls = 0;
        errno = E2BIG;
        bool threwToctou = false;
        try {
            BIO_write_nid_postfix(toctouBio, "abc", 3);
        } catch (const std::runtime_error&) {
            threwToctou = true;
        }
        protectPages = nullptr;
        Require(threwToctou && errno == E2BIG && methodCalls == 1 && toctouBio->bytesWritten == 0);
        pages.SetPage(0, true, false);
        pages.SetPage(1, false, false);
    }

    {
        ExpectRuntimeError([&] { BIO_new_mem_buf_nid_postfix(noAccess, -1); });
        ExpectRuntimeError([&] { BIO_new_mem_buf_nid_postfix(unmapped, -1); });
        pages.SetPage(0, true, true);
        pages.SetPage(1, true, true);
        auto* straddleText = reinterpret_cast<char*>(pages.base + page - 4);
        std::memcpy(straddleText, "abcd", 4);
        pages.SetPage(1, false, false);
        ExpectRuntimeError([&] { BIO_new_mem_buf_nid_postfix(straddleText, -1); });
        Require(allocations == 0);

        pages.SetPage(0, true, false);
        Bio* roMem = BIO_new_mem_buf_nid_postfix("hello", -1);
        Require(roMem != nullptr && BIO_ctrl_nid_postfix(roMem, 10, 0, nullptr) == 5);
        Require(memMethod->read(roMem, readOut, 2) == 2 && std::memcmp(readOut, "he", 2) == 0);
        Require(BIO_ctrl_nid_postfix(roMem, 10, 0, nullptr) == 3);
        Require(BIO_ctrl_nid_postfix(roMem, 1, 0, nullptr) == 1);
        Require(BIO_ctrl_nid_postfix(roMem, 10, 0, nullptr) == 5);
        Require(BIO_free_nid_postfix(roMem) == 1 && allocations == 0);
    }

    {
        LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
        Require(context != nullptr);
        LibreSslSsl* socketSsl = SSL_new_nid_postfix(context);
        Require(socketSsl != nullptr && SSL_set_fd_nid_postfix(socketSsl, 7) == 1 && socketSsl->rbio != nullptr);
        auto* socketBio = static_cast<Bio*>(socketSsl->rbio);
        ExpectRuntimeError([&] { socketBio->method->control(nullptr, 8, 0, nullptr); });
        ExpectRuntimeError([&] { socketBio->method->control(reinterpret_cast<Bio*>(noAccess), 8, 0, nullptr); });
        ExpectRuntimeError([&] { socketBio->method->control(roBio, 8, 0, nullptr); });
        ExpectRuntimeError([&] { socketBio->method->control(roBio, 9, 1, nullptr); });
        Require(std::memcmp(roBio, roSnapshot.data(), sizeof(Bio)) == 0);
        Require(socketBio->method->control(socketBio, 8, 0, nullptr) == 0);
        Require(socketBio->method->control(socketBio, 9, 1, nullptr) == 1 && socketBio->method->control(socketBio, 8, 0, nullptr) == 1);
        Require(socketBio->method->control(socketBio, 9, 0, nullptr) == 1 && socketBio->method->control(socketBio, 8, 0, nullptr) == 0);
        SSL_free_nid_postfix(socketSsl);

        Bio* sslBioTest = BIO_new_nid_postfix(sslMethod);
        Require(sslBioTest != nullptr && sslBioTest->data != nullptr);
        auto** attached = static_cast<void**>(sslBioTest->data);
        sslBioTest->flags = 0xf;
        sslBioTest->retryReason = 3;

        pages.SetPage(0, true, true);
        pages.SetPage(1, true, true);
        LibreSslSslInternal activeInternal{};
        activeInternal.handshakeFunc = reinterpret_cast<void*>(std::uintptr_t{1});
        activeInternal.shutdown = 2;
        auto* roActiveInternal = reinterpret_cast<LibreSslSslInternal*>(pages.base + 2048);
        std::memcpy(roActiveInternal, &activeInternal, sizeof(activeInternal));
        LibreSslSsl activeRoSsl{};
        activeRoSsl.internal = &validInternal;
        activeRoSsl.references = 1;
        auto* roActiveSsl = reinterpret_cast<LibreSslSsl*>(pages.base + 2560);
        std::memcpy(roActiveSsl, &activeRoSsl, sizeof(activeRoSsl));
        auto* straddleSsl = reinterpret_cast<LibreSslSsl*>(pages.base + page - 16);
        std::memcpy(straddleSsl, &validSsl, sizeof(validSsl));
        auto* straddleText = reinterpret_cast<char*>(pages.base + page - 4);
        std::memcpy(straddleText, "abcd", 4);
        pages.SetPage(0, true, false);
        pages.SetPage(1, false, false);

        for (void* badSsl : {static_cast<void*>(noAccess), static_cast<void*>(straddleSsl), static_cast<void*>(roActiveSsl)}) {
            *attached = badSsl;
            sslBioTest->initialized = 1;
            ExpectRuntimeError([&] { sslMethod->read(sslBioTest, readOut, 4); });
            ExpectRuntimeError([&] { sslMethod->write(sslBioTest, "a", 1); });
            if (badSsl != roActiveSsl) {
                ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(sslBioTest, 10, 0, nullptr); });
                ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(sslBioTest, 13, 0, nullptr); });
                ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(sslBioTest, 11, 0, nullptr); });
            }
            ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(sslBioTest, 101, 0, nullptr); });
            ExpectRuntimeError([&] { sslMethod->destroy(sslBioTest); });
            Require(sslBioTest->flags == 0xf && sslBioTest->retryReason == 3);
        }
        Require(roActiveSsl->references == 1);

        LibreSslSsl roInternalSsl{};
        roInternalSsl.internal = roActiveInternal;
        *attached = &roInternalSsl;
        ExpectRuntimeError([&] { sslMethod->read(sslBioTest, readOut, 4); });
        ExpectRuntimeError([&] { sslMethod->write(sslBioTest, "a", 1); });
        ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(sslBioTest, 101, 0, nullptr); });
        ExpectRuntimeError([&] { sslMethod->destroy(sslBioTest); });
        Require(roActiveInternal->rwstate == 0);
        sslBioTest->initialized = 0;

        *attached = nullptr;
        sslBioTest->flags = 0;
        sslBioTest->retryReason = 0;
        ERR_clear_error_nid_postfix();
        Require(sslMethod->puts(sslBioTest, "abc") == -2 && ERR_get_error_nid_postfix() == 0x20fff078 && ERR_get_error_nid_postfix() == 0);
        sslBioTest->initialized = 1;
        ExpectRuntimeError([&] { BIO_puts_nid_postfix(sslBioTest, reinterpret_cast<const char*>(noAccess)); });
        ExpectRuntimeError([&] { BIO_puts_nid_postfix(sslBioTest, straddleText); });
        sslBioTest->initialized = 0;

        ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(sslBioTest, 109, 0, noAccess); });
        Require(sslBioTest->shutdown == 1 && sslBioTest->initialized == 0 && sslBioTest->next == nullptr && *attached == nullptr);

        LibreSslSsl setSslCopy{};
        setSslCopy.rbio = noAccess;
        ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(sslBioTest, 109, 0, &setSslCopy); });
        Require(sslBioTest->shutdown == 1 && sslBioTest->initialized == 0 && sslBioTest->next == nullptr && *attached == nullptr);

        setSslCopy.rbio = roBio;
        ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(sslBioTest, 109, 0, &setSslCopy); });
        Require(sslBioTest->shutdown == 1 && sslBioTest->initialized == 0 && sslBioTest->next == nullptr && *attached == nullptr);
        Require(std::memcmp(roBio, roSnapshot.data(), sizeof(Bio)) == 0);

        setSslCopy.rbio = nullptr;
        setSslCopy.wbio = nullptr;
        *attached = &setSslCopy;
        sslBioTest->next = reinterpret_cast<Bio*>(noAccess);
        ExpectRuntimeError([&] { BIO_ctrl_nid_postfix(sslBioTest, 11, 0, nullptr); });
        sslBioTest->next = nullptr;
        *attached = nullptr;
        Require(BIO_free_nid_postfix(sslBioTest) == 1);

        const int exIndex = SSL_get_ex_new_index_nid_postfix(0, nullptr, nullptr, nullptr, UpdateBioOnSslFree);
        Require(exIndex >= 0);
        LibreSslSsl* destroyTarget = SSL_new_nid_postfix(context);
        Bio* destroyBio = BIO_new_nid_postfix(sslMethod);
        Require(destroyTarget != nullptr && destroyBio != nullptr);
        Require(SSL_set_ex_data_nid_postfix(destroyTarget, exIndex, destroyBio) == 1);
        Require(BIO_ctrl_nid_postfix(destroyBio, 109, 1, destroyTarget) == 1);
        sslFreeExCallbackRan = false;
        Require(sslMethod->destroy(destroyBio) == 1);
        Require(sslFreeExCallbackRan && destroyBio->callbackArgument == reinterpret_cast<char*>(destroyBio));
        Require(destroyBio->initialized == 0 && destroyBio->flags == 0 && destroyBio->references == 1 && destroyBio->data == nullptr);
        destroyBio->method = nullptr;
        Require(BIO_free_nid_postfix(destroyBio) == 1);

        Bio* throwingDestroyBio = BIO_new_nid_postfix(sslMethod);
        Require(throwingDestroyBio != nullptr && throwingDestroyBio->data != nullptr);
        LibreSslSsl nullInternalSsl{};
        *static_cast<void**>(throwingDestroyBio->data) = &nullInternalSsl;
        bool destroyThrew = false;
        try {
            sslMethod->destroy(throwingDestroyBio);
        } catch (const std::runtime_error& error) {
            destroyThrew = std::string(error.what()).starts_with("SSL_shutdown_nid_postfix");
        }
        Require(destroyThrew && throwingDestroyBio->data == nullptr);
        bool secondDestroyThrew = false;
        try {
            sslMethod->destroy(throwingDestroyBio);
        } catch (const std::invalid_argument&) {
            secondDestroyThrew = true;
        }
        Require(secondDestroyThrew);
        throwingDestroyBio->method = nullptr;
        Require(BIO_free_nid_postfix(throwingDestroyBio) == 1);

        SSL_CTX_free_nid_postfix(context);
        Require(allocations == 0);
    }
}

void CheckDigestGuestPointers() {
    HostWriteHookGuard hookGuard(DigestHostWriteHook);

    GuardedPages roPages;
    GuardedPages rwPages;
    const std::size_t page = roPages.pageSize;

    auto* roMd5 = reinterpret_cast<Md5Context*>(roPages.base);
    auto* roSha1 = reinterpret_cast<Sha1Context*>(roPages.base + 128);
    auto* roSha256 = reinterpret_cast<Sha256Context*>(roPages.base + 256);
    auto* roSha512 = reinterpret_cast<Sha512Context*>(roPages.base + 384);
    auto* roDigest = roPages.base + 640;
    Require(MD5_Init_nid_postfix(roMd5) == 1);
    Require(SHA1_Init_nid_postfix(roSha1) == 1);
    Require(SHA256_Init_nid_postfix(roSha256) == 1);
    Require(SHA512_Init_nid_postfix(roSha512) == 1);
    Sha256Context roSha256Snapshot = *roSha256;
    Sha512Context roSha512Snapshot = *roSha512;
    roPages.SetPage(0, true, false);
    roPages.SetPage(1, false, false);

    auto* noAccess = roPages.base + page;
    auto* unmapped = reinterpret_cast<void*>(std::uintptr_t{1});

    for (void* badContext : {static_cast<void*>(roMd5), static_cast<void*>(noAccess), unmapped}) {
        ExpectDigestRuntimeError([&] { MD5_Init_nid_postfix(static_cast<Md5Context*>(badContext)); });
    }
    for (void* badContext : {static_cast<void*>(roSha1), static_cast<void*>(noAccess), unmapped}) {
        ExpectDigestRuntimeError([&] { SHA1_Init_nid_postfix(static_cast<Sha1Context*>(badContext)); });
    }
    for (void* badContext : {static_cast<void*>(roSha256), static_cast<void*>(noAccess), unmapped}) {
        ExpectDigestRuntimeError([&] { SHA256_Init_nid_postfix(static_cast<Sha256Context*>(badContext)); });
    }
    for (void* badContext : {static_cast<void*>(roSha512), static_cast<void*>(noAccess), unmapped}) {
        ExpectDigestRuntimeError([&] { SHA512_Init_nid_postfix(static_cast<Sha512Context*>(badContext)); });
    }

    rwPages.SetPage(1, false, false);
    auto* rwMd5 = reinterpret_cast<Md5Context*>(rwPages.base);
    auto* rwSha1 = reinterpret_cast<Sha1Context*>(rwPages.base + 128);
    auto* rwSha256 = reinterpret_cast<Sha256Context*>(rwPages.base + 256);
    auto* rwSha512 = reinterpret_cast<Sha512Context*>(rwPages.base + 384);
    auto* rwInput = rwPages.base + 1536;
    auto* rwDigest256 = rwPages.base + 1600;
    auto* rwDigest512 = rwPages.base + 1664;
    auto* rwOneshotDigest = rwPages.base + 1792;
    auto* rwNoAccess = rwPages.base + rwPages.pageSize;
    auto* rwStraddleInput = rwPages.base + rwPages.pageSize - 16;

    Require(SHA256_Init_nid_postfix(rwSha256) == 1);
    Require(SHA512_Init_nid_postfix(rwSha512) == 1);
    const Sha256Context rwSha256Snapshot = *rwSha256;
    const Sha512Context rwSha512Snapshot = *rwSha512;

    for (const void* badInput : {static_cast<const void*>(rwNoAccess), static_cast<const void*>(rwStraddleInput)}) {
        ExpectDigestRuntimeError([&] { SHA256_Update_nid_postfix(rwSha256, badInput, 32); });
        Require(std::memcmp(rwSha256, &rwSha256Snapshot, sizeof(Sha256Context)) == 0);
        ExpectDigestRuntimeError([&] { SHA512_Update_nid_postfix(rwSha512, badInput, 32); });
        Require(std::memcmp(rwSha512, &rwSha512Snapshot, sizeof(Sha512Context)) == 0);
    }

    ExpectDigestRuntimeError([&] { SHA256_Update_nid_postfix(rwSha256, rwPages.base + 2048, rwPages.pageSize); });
    Require(std::memcmp(rwSha256, &rwSha256Snapshot, sizeof(Sha256Context)) == 0);
    ExpectDigestRuntimeError([&] { SHA512_Update_nid_postfix(rwSha512, rwPages.base + 2048, rwPages.pageSize); });
    Require(std::memcmp(rwSha512, &rwSha512Snapshot, sizeof(Sha512Context)) == 0);

    ExpectDigestRuntimeError([&] { SHA256_Update_nid_postfix(roSha256, "abc", 3); });
    Require(std::memcmp(roSha256, &roSha256Snapshot, sizeof(Sha256Context)) == 0);
    ExpectDigestRuntimeError([&] { SHA512_Update_nid_postfix(roSha512, "abc", 3); });
    Require(std::memcmp(roSha512, &roSha512Snapshot, sizeof(Sha512Context)) == 0);

    for (unsigned char* badOutput : {roDigest, noAccess}) {
        Require(MD5_Init_nid_postfix(rwMd5) == 1);
        Require(SHA1_Init_nid_postfix(rwSha1) == 1);
        Require(SHA256_Init_nid_postfix(rwSha256) == 1);
        Require(SHA512_Init_nid_postfix(rwSha512) == 1);
        ExpectDigestRuntimeError([&] { MD5_Final_nid_postfix(badOutput, rwMd5); });
        ExpectDigestRuntimeError([&] { SHA1_Final_nid_postfix(badOutput, rwSha1); });
        ExpectDigestRuntimeError([&] { SHA256_Final_nid_postfix(badOutput, rwSha256); });
        ExpectDigestRuntimeError([&] { SHA512_Final_nid_postfix(badOutput, rwSha512); });
        ExpectDigestRuntimeError([&] { SHA256_nid_postfix(reinterpret_cast<const unsigned char*>("abc"), 3, badOutput); });
    }
    ExpectDigestRuntimeError([&] { SHA256_nid_postfix(noAccess, 3, rwOneshotDigest); });

    static constexpr std::array<unsigned char, 32> expectedSha256{
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
    };
    static constexpr std::array<unsigned char, 64> expectedSha512{
        0xdd, 0xaf, 0x35, 0xa1, 0x93, 0x61, 0x7a, 0xba, 0xcc, 0x41, 0x73, 0x49, 0xae, 0x20, 0x41, 0x31,
        0x12, 0xe6, 0xfa, 0x4e, 0x89, 0xa9, 0x7e, 0xa2, 0x0a, 0x9e, 0xee, 0xe6, 0x4b, 0x55, 0xd3, 0x9a,
        0x21, 0x92, 0x99, 0x2a, 0x27, 0x4f, 0xc1, 0xa8, 0x36, 0xba, 0x3c, 0x23, 0xa3, 0xfe, 0xeb, 0xbd,
        0x45, 0x4d, 0x44, 0x23, 0x64, 0x3c, 0xe8, 0x0e, 0x2a, 0x9a, 0xc9, 0x4f, 0xa5, 0x4c, 0xa4, 0x9f,
    };

    std::memcpy(rwInput, "abc", 3);

    digestWriteHookCalls = 0;
    errno = 73;
    Require(SHA256_Init_nid_postfix(rwSha256) == 1 && errno == 73 && digestWriteHookCalls > 0);
    const std::size_t afterSha256Init = digestWriteHookCalls;
    Require(SHA256_Update_nid_postfix(rwSha256, rwInput, 3) == 1 && errno == 73 && digestWriteHookCalls > afterSha256Init);
    const std::size_t afterSha256Update = digestWriteHookCalls;
    Require(SHA256_Final_nid_postfix(rwDigest256, rwSha256) == 1 && errno == 73 && digestWriteHookCalls > afterSha256Update);
    Require(std::memcmp(rwDigest256, expectedSha256.data(), expectedSha256.size()) == 0);

    std::memset(rwSha512->data, 0x5a, sizeof(rwSha512->data));
    std::array<unsigned char, sizeof(rwSha512->data)> preservedData{};
    std::memcpy(preservedData.data(), rwSha512->data, sizeof(rwSha512->data));
    digestWriteHookCalls = 0;
    errno = 73;
    Require(SHA512_Init_nid_postfix(rwSha512) == 1 && errno == 73 && digestWriteHookCalls > 0);
    Require(std::memcmp(rwSha512->data, preservedData.data(), sizeof(rwSha512->data)) == 0);
    const std::size_t afterSha512Init = digestWriteHookCalls;
    Require(SHA512_Update_nid_postfix(rwSha512, rwInput, 3) == 1 && errno == 73 && digestWriteHookCalls > afterSha512Init);
    const std::size_t afterSha512Update = digestWriteHookCalls;
    Require(SHA512_Final_nid_postfix(rwDigest512, rwSha512) == 1 && errno == 73 && digestWriteHookCalls > afterSha512Update);
    Require(std::memcmp(rwDigest512, expectedSha512.data(), expectedSha512.size()) == 0);

    digestWriteHookCalls = 0;
    errno = 73;
    Require(SHA256_nid_postfix(rwInput, 3, rwOneshotDigest) == rwOneshotDigest && errno == 73 && digestWriteHookCalls > 0);
    Require(std::memcmp(rwOneshotDigest, expectedSha256.data(), expectedSha256.size()) == 0);

    errno = 73;
    const unsigned char* staticDigest = SHA256_nid_postfix(rwInput, 3, nullptr);
    Require(staticDigest != nullptr && errno == 73 && std::memcmp(staticDigest, expectedSha256.data(), expectedSha256.size()) == 0);
}

}

int main() {
    InitializeHeap();
    CheckBioGuestPointers();
    CheckDigestGuestPointers();
    std::puts("LibreSSL BIO guest pointers: ok");
}
