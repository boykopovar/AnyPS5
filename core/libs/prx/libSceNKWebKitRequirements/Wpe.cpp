#include "prx/libSceNKWebKitRequirements/include/Identified.hpp"
#include "prx/libSceNKWebKitRequirements/include/InventoryExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <wpe/input.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>

namespace {

class PreservedErrno {
public:
    PreservedErrno() : saved(errno) {}
    ~PreservedErrno() { errno = saved; }
    PreservedErrno(const PreservedErrno&) = delete;
    PreservedErrno& operator=(const PreservedErrno&) = delete;

private:
    int saved;
};

bool CopyInPreservingErrno(void* destination, const void* source, std::size_t bytes) {
    const PreservedErrno guard;
    return GuestCopyIn_nid_no_patch(destination, source, bytes);
}

bool CopyOutPreservingErrno(void* destination, const void* source, std::size_t bytes) {
    const PreservedErrno guard;
    return GuestCopyOut_nid_no_patch(destination, source, bytes);
}

bool AccessibleSpanPreservingErrno(void* pointer, std::size_t bytes) {
    const PreservedErrno guard;
    if (!GuestReadable_nid_no_patch(pointer, bytes)) return false;
    const GuestArena::HostWrite writeGuard(pointer, bytes);
    return writeGuard.Open() && GuestWritable_nid_no_patch(pointer, bytes);
}

} // namespace

extern "C" {

std::uint32_t APS5_VABI wpe_key_code_to_unicode_nid_postfix(std::uint32_t keyCode) {
    return wpe_key_code_to_unicode(keyCode);
}

std::uint32_t APS5_VABI wpe_unicode_to_key_code_nid_postfix(std::uint32_t character) {
    return wpe_unicode_to_key_code(character);
}

void APS5_VABI wpe_pasteboard_string_initialize(NKWebKit::WpePasteboardString* string, const char* contents, std::uint64_t length) {
    NKWebKit::WpePasteboardString current{};
    if (!CopyInPreservingErrno(&current, string, sizeof(current))) {
        throw std::invalid_argument("wpe_pasteboard_string_initialize: unreadable string");
    }
    if (current.data) return;
    if (length >= std::numeric_limits<std::size_t>::max()) throw std::bad_alloc();

    std::unique_ptr<char[]> staging(new char[length]);
    if (length && !CopyInPreservingErrno(staging.get(), contents, length)) {
        throw std::invalid_argument("wpe_pasteboard_string_initialize: unreadable contents");
    }

    std::unique_ptr<void, decltype(&free_nid_postfix)> allocation(calloc_nid_postfix(length + 1, 1), free_nid_postfix);
    if (!allocation) throw std::bad_alloc();
    if (length && !CopyOutPreservingErrno(allocation.get(), staging.get(), length)) {
        throw std::invalid_argument("wpe_pasteboard_string_initialize: unwritable string data");
    }

    const NKWebKit::WpePasteboardString result{static_cast<char*>(allocation.get()), length};
    if (!CopyOutPreservingErrno(string, &result, sizeof(result))) {
        throw std::invalid_argument("wpe_pasteboard_string_initialize: unwritable string");
    }
    allocation.release();
}

void APS5_VABI wpe_pasteboard_string_free(NKWebKit::WpePasteboardString* string) {
    NKWebKit::WpePasteboardString current{};
    if (!CopyInPreservingErrno(&current, string, sizeof(current))) {
        throw std::invalid_argument("wpe_pasteboard_string_free: unreadable string");
    }
    const NKWebKit::WpePasteboardString empty{};
    if (!CopyOutPreservingErrno(string, &empty, sizeof(empty))) {
        throw std::invalid_argument("wpe_pasteboard_string_free: unwritable string");
    }
    free_nid_postfix(current.data);
}

void APS5_VABI wpe_pasteboard_string_vector_free(NKWebKit::WpePasteboardStringVector* vector) {
    NKWebKit::WpePasteboardStringVector current{};
    if (!CopyInPreservingErrno(&current, vector, sizeof(current))) {
        GuestFault_nid_no_patch(__func__);
    }
    if (!AccessibleSpanPreservingErrno(vector, sizeof(*vector))) {
        GuestFault_nid_no_patch(__func__);
    }
    if (current.strings) {
        if (current.length > std::numeric_limits<std::size_t>::max() / sizeof(NKWebKit::WpePasteboardString)) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::size_t elementBytes = static_cast<std::size_t>(current.length) * sizeof(NKWebKit::WpePasteboardString);
        if (elementBytes > 0 && !AccessibleSpanPreservingErrno(current.strings, elementBytes)) {
            GuestFault_nid_no_patch(__func__);
        }
        for (std::uint64_t index = 0; index < current.length; ++index) {
            wpe_pasteboard_string_free(current.strings + index);
        }
    }
    const NKWebKit::WpePasteboardStringVector empty{};
    if (!CopyOutPreservingErrno(vector, &empty, sizeof(empty))) {
        GuestFault_nid_no_patch(__func__);
    }
    free_nid_postfix(current.strings);
}

}
