#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace {

constexpr int SslLibrary = 20;
constexpr int AnyFunction = 0xfff;
constexpr int NoCipherMatch = 185;
constexpr std::uint64_t Unsupported = 0;

constexpr std::array<std::pair<std::string_view, std::uint64_t>, 10> CipherSuites{{
    {"TLS_AES_128_GCM_SHA256", 0x03001301u},
    {"AEAD-AES128-GCM-SHA256", 0x03001301u},
    {"TLS_AES_256_GCM_SHA384", 0x03001302u},
    {"AEAD-AES256-GCM-SHA384", 0x03001302u},
    {"TLS_CHACHA20_POLY1305_SHA256", 0x03001303u},
    {"AEAD-CHACHA20-POLY1305-SHA256", 0x03001303u},
    {"TLS_AES_128_CCM_SHA256", Unsupported},
    {"AEAD-AES128-CCM-SHA256", Unsupported},
    {"TLS_AES_128_CCM_8_SHA256", Unsupported},
    {"AEAD-AES128-CCM-8-SHA256", Unsupported}
}};

const std::uint64_t* FindCipherSuite(std::string_view name) {
    for (const auto& suite : CipherSuites)
        if (suite.first == name) return &suite.second;
    return nullptr;
}

int NoMatch(LibreSslStack* stack) {
    sk_free_nid_postfix(stack);
    LibreSslPutError_nid_no_patch(SslLibrary, AnyFunction, NoCipherMatch, __FILE__, __LINE__);
    return 0;
}

void* CipherIdPointer(std::uint64_t id) {
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(id));
}

bool ReadGuestText(const char* text, std::string& copied, const char* caller) {
    const int savedErrno = errno;
    std::size_t limit = 65536;
    int error = CopyGuestString_nid_no_patch(text, limit, copied);
    while (error == 63 && limit <= std::numeric_limits<std::size_t>::max() / 2) {
        limit *= 2;
        error = CopyGuestString_nid_no_patch(text, limit, copied);
    }
    errno = savedErrno;
    if (error == 14) GuestFault_nid_no_patch(caller);
    return error == 0;
}

bool ParentContext(const LibreSsl3SslCtx* context, const char* caller) {
    const void* method = nullptr;
    const int savedErrno = errno;
    const bool read = GuestCopyIn_nid_no_patch(&method, reinterpret_cast<const unsigned char*>(context) + offsetof(LibreSsl3SslCtx, method), sizeof(method));
    errno = savedErrno;
    if (!read) GuestFault_nid_no_patch(caller);
    return method == TLS_client_method_nid_postfix() || method == SSLv23_server_method_nid_postfix() ||
           method == DTLSv1_client_method_nid_postfix() || method == DTLSv1_server_method_nid_postfix();
}

LibreSsl3SslCtx ValidateWritableContext(LibreSsl3SslCtx* context, const char* caller) {
    LibreSsl3SslCtx copy{};
    const int savedErrno = errno;
    bool valid = GuestCopyIn_nid_no_patch(&copy, context, sizeof(copy));
    if (valid) {
        const GuestArena::HostWrite write(&context->cipherListTls13, sizeof(context->cipherListTls13));
        valid = write.Open() && GuestWritable_nid_no_patch(&context->cipherListTls13, sizeof(context->cipherListTls13));
    }
    errno = savedErrno;
    if (!valid) GuestFault_nid_no_patch(caller);
    return copy;
}

void WriteCipherList(LibreSsl3SslCtx* context, LibreSslStack* stack, const char* caller) {
    const int savedErrno = errno;
    const bool written = GuestCopyOut_nid_no_patch(&context->cipherListTls13, &stack, sizeof(stack));
    errno = savedErrno;
    if (!written) {
        sk_free_nid_postfix(stack);
        GuestFault_nid_no_patch(caller);
    }
}

}

extern "C" int APS5_VABI SSL_CTX_set_ciphersuites_nid_postfix(LibreSsl3SslCtx* context, const char* ciphersuites) {
    if (!context || !ciphersuites) return 0;
    std::string guestText;
    if (!ReadGuestText(ciphersuites, guestText, __func__)) return NoMatch(nullptr);
    auto* const stack = sk_new_nid_postfix(nullptr);
    if (!stack) return NoMatch(nullptr);
    bool selected = false;
    if (!guestText.empty()) {
        std::string_view remaining(guestText);
        for (;;) {
            const std::size_t separator = remaining.find(':');
            const std::uint64_t* const id = FindCipherSuite(remaining.substr(0, separator));
            if (!id) return NoMatch(stack);
            if (*id != Unsupported && !sk_push_nid_postfix(stack, CipherIdPointer(*id))) return NoMatch(stack);
            selected = selected || *id != Unsupported;
            if (separator == std::string_view::npos) break;
            remaining.remove_prefix(separator + 1);
        }
    }
    LibreSsl3SslCtx guestContext{};
    bool parent = false;
    try {
        parent = ParentContext(context, __func__);
        if (!parent) guestContext = ValidateWritableContext(context, __func__);
    } catch (...) {
        sk_free_nid_postfix(stack);
        throw;
    }
    if (parent) {
        sk_free_nid_postfix(stack);
        if (selected) NotImplemented_nid_no_patch("SSL_CTX_set_ciphersuites with TLS 1.3 suites on a libSceLibreSsl context");
        return 1;
    }
    WriteCipherList(context, stack, __func__);
    sk_free_nid_postfix(static_cast<LibreSslStack*>(guestContext.cipherListTls13));
    return 1;
}
