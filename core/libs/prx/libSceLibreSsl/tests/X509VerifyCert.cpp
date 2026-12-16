#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

template <typename TAction>
void RequireThrows(TAction action, const char* message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    Require(false, message);
}

template <typename TAction>
void RequireFault(TAction action, const char* function, const char* message) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        if (std::strncmp(error.what(), function, std::strlen(function)) == 0 && std::strstr(error.what(), "faults on")) return;
    }
    Require(false, message);
}

constexpr std::uint64_t ErrorCode(int library, int reason) {
    return (static_cast<std::uint64_t>(library) << 24) | (static_cast<std::uint64_t>(0xfff) << 12) |
           static_cast<std::uint64_t>(reason);
}

void NullContext() {
    RequireFault([] { X509_verify_cert_nid_postfix(nullptr); }, "X509_verify_cert_nid_postfix",
        "a null context faults");
}

void NoCertificate() {
    LibreSslStack chain{};
    LibreSslX509StoreContext context{};
    context.cert = nullptr;
    context.chain = &chain;
    context.error = 0;
    ERR_clear_error_nid_postfix();
    Require(X509_verify_cert_nid_postfix(&context) == -1, "a missing certificate returns -1");
    Require(context.error == 65, "a missing certificate sets the invalid call error");
    Require(ERR_get_error_nid_postfix() == ErrorCode(11, 105), "a missing certificate queues the X509 error");
    Require(ERR_get_error_nid_postfix() == 0, "a missing certificate queues no other error");

    context.cert = nullptr;
    context.chain = nullptr;
    context.error = 7;
    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(8, 0xfff, 101);
    Require(X509_verify_cert_nid_postfix(&context) == -1, "a missing certificate keeps the queue");
    Require(context.error == 65, "a missing certificate replaces the previous error");
    Require(ERR_get_error_nid_postfix() == ErrorCode(8, 101), "a missing certificate preserves the oldest error");
    Require(ERR_get_error_nid_postfix() == ErrorCode(11, 105), "a missing certificate appends the X509 error");
    Require(ERR_get_error_nid_postfix() == 0, "a missing certificate appends no other error");
}

void ChainAlreadySet() {
    LibreSslX509 certificate{};
    LibreSslStack chain{};
    LibreSslX509StoreContext context{};
    context.cert = &certificate;
    context.chain = &chain;
    context.error = 0;
    ERR_clear_error_nid_postfix();
    Require(X509_verify_cert_nid_postfix(&context) == -1, "a set chain returns -1");
    Require(context.error == 65, "a set chain sets the invalid call error");
    Require(ERR_get_error_nid_postfix() == ErrorCode(11, 66), "a set chain queues the X509 error");
    Require(ERR_get_error_nid_postfix() == 0, "a set chain queues no other error");
}

void NotInitialized() {
    LibreSslX509 certificate{};
    LibreSslX509StoreContext context{};
    context.cert = &certificate;
    context.chain = nullptr;
    context.error = 0;
    ERR_clear_error_nid_postfix();
    Require(X509_verify_cert_nid_postfix(&context) == -1, "an uninitialized context returns -1");
    Require(context.error == 65, "an uninitialized context sets the invalid call error");
    Require(ERR_get_error_nid_postfix() == ErrorCode(11, 66), "an uninitialized context queues the X509 error");
    Require(ERR_get_error_nid_postfix() == 0, "an uninitialized context queues no other error");

    context.error = 64;
    ERR_clear_error_nid_postfix();
    Require(X509_verify_cert_nid_postfix(&context) == -1, "another error value returns -1");
    Require(context.error == 65, "another error value sets the invalid call error");
    Require(ERR_get_error_nid_postfix() == ErrorCode(11, 66), "another error value queues the X509 error");
    Require(ERR_get_error_nid_postfix() == 0, "another error value queues no other error");
}

void UnreadableContext() {
    auto* const context = reinterpret_cast<LibreSslX509StoreContext*>(std::uintptr_t{0x10});
    ERR_clear_error_nid_postfix();
    RequireThrows([&] { X509_verify_cert_nid_postfix(context); }, "an unreadable context throws");
    Require(ERR_peek_error_nid_postfix() == 0, "an unreadable context queues no error");
}

LibreSslX509StoreContext* ReadOnlyContext() {
#ifdef _WIN32
    void* const memory = VirtualAlloc(nullptr, sizeof(LibreSslX509StoreContext), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(memory != nullptr, "read-only context allocation");
    std::memset(memory, 0, sizeof(LibreSslX509StoreContext));
    DWORD previous = 0;
    Require(VirtualProtect(memory, sizeof(LibreSslX509StoreContext), PAGE_READONLY, &previous) != 0,
        "read-only context protection");
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0, "page size");
    const auto size = static_cast<std::size_t>(pageSize);
    void* const memory = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memory != MAP_FAILED, "read-only context allocation");
    std::memset(memory, 0, sizeof(LibreSslX509StoreContext));
    Require(mprotect(memory, size, PROT_READ) == 0, "read-only context protection");
#endif
    return static_cast<LibreSslX509StoreContext*>(memory);
}

void UnwritableContext() {
    auto* const context = ReadOnlyContext();
    ERR_clear_error_nid_postfix();
    RequireThrows([&] { X509_verify_cert_nid_postfix(context); }, "an unwritable context throws");
    Require(context->error == 0, "an unwritable context keeps its error field");
    Require(ERR_peek_error_nid_postfix() == 0, "an unwritable context queues no error");
}

void ValidContext() {
    LibreSslX509 certificate{};
    LibreSslX509StoreContext context{};
    context.cert = &certificate;
    context.chain = nullptr;
    context.error = 65;
    ERR_clear_error_nid_postfix();
    RequireThrows([&] { X509_verify_cert_nid_postfix(&context); }, "a valid context throws");
    Require(context.error == 0, "a valid context resets the error to OK");
    Require(ERR_peek_error_nid_postfix() == 0, "a valid context queues no error before throwing");
}

}

int main() {
    std::array<void*, 10> api{};
    ApplicationHeapRegister_nid_no_patch(api.data());

    NullContext();
    NoCertificate();
    ChainAlreadySet();
    NotInitialized();
    UnreadableContext();
    UnwritableContext();
    ValidContext();

    std::puts("libSceLibreSsl X509_verify_cert tests passed");
    return 0;
}
