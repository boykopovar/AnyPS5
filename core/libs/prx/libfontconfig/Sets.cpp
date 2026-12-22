#include "prx/libfontconfig/include/Sets.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstdarg>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string>

namespace {

bool ReadGuestBytes(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

bool ReadGuestCString(const char* source, std::string& destination) {
    destination.clear();
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    std::size_t offset = 0;
    for (;;) {
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base) return false;
        const auto current = base + offset;
        const std::size_t toPageEnd = 4096u - (current % 4096u);
        const std::size_t chunk = toPageEnd < 256u ? toPageEnd : 256u;
        char buffer[256];
        if (!ReadGuestBytes(buffer, reinterpret_cast<const void*>(current), chunk)) return false;
        if (const auto* end = static_cast<const char*>(std::memchr(buffer, '\0', chunk))) {
            destination.append(buffer, static_cast<std::size_t>(end - buffer));
            return true;
        }
        destination.append(buffer, chunk);
        offset += chunk;
    }
}

char* CopyObject(const char* object, const char* caller) {
    std::string text;
    try {
        if (!ReadGuestCString(object, text)) GuestFault_nid_no_patch(caller);
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
    char* copy = static_cast<char*>(std::malloc(text.size() + 1));
    if (!copy) return nullptr;
    std::memcpy(copy, text.c_str(), text.size() + 1);
    return copy;
}

bool WriteGuestBytes(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return ok;
}

}

extern "C" {

FcFontSet* APS5_VABI FcFontSetCreate() {
    return static_cast<FcFontSet*>(std::calloc(1, sizeof(FcFontSet)));
}

int APS5_VABI FcFontSetAdd(FcFontSet* set, FcPattern* pattern) {
    if (!set || !pattern) return 0;
    FcFontSet record{};
    if (!ReadGuestBytes(&record, set, sizeof(record))) GuestFault_nid_no_patch(__func__);
    if (record.nfont < 0 || record.sfont < 0 || record.nfont >= 1024)
        return 0;
    if (record.nfont > 0 && !record.fonts) return 0;
    const auto existing = static_cast<std::size_t>(record.nfont) * sizeof(FcPattern*);
    const auto required = existing + sizeof(FcPattern*);
    const bool grows = required > static_cast<std::size_t>(record.sfont);
    FcFontSet updated = record;
    void* grown = nullptr;
    if (grows) {
        if (record.sfont >= 8192 || required > 8192) return 0;
        constexpr std::size_t increment = 16 * sizeof(FcPattern*);
        const auto base = std::max(static_cast<std::size_t>(record.sfont), existing);
        const auto next = std::min<std::size_t>(8192, base + increment);
        if (next < required) return 0;
        grown = std::malloc(next);
        if (!grown) return 0;
        if (existing && !ReadGuestBytes(grown, record.fonts, existing)) {
            std::free(grown);
            GuestFault_nid_no_patch(__func__);
        }
        updated.fonts = static_cast<FcPattern**>(grown);
        updated.sfont = static_cast<int>(next);
    } else if (!record.fonts) {
        return 0;
    }
    FcPattern* duplicate = FcPatternDuplicate_nid_postfix(pattern);
    if (!duplicate) {
        if (grown) std::free(grown);
        return 0;
    }
    if (!WriteGuestBytes(&updated.fonts[updated.nfont], &duplicate, sizeof(duplicate))) {
        if (grown) std::free(grown);
        FcPatternDestroy_nid_postfix(duplicate);
        GuestFault_nid_no_patch(__func__);
    }
    ++updated.nfont;
    if (!WriteGuestBytes(set, &updated, sizeof(updated))) {
        if (grown) std::free(grown);
        FcPatternDestroy_nid_postfix(duplicate);
        GuestFault_nid_no_patch(__func__);
    }
    if (grown) std::free(record.fonts);
    return 1;
}

void APS5_VABI FcFontSetDestroy(FcFontSet* set) {
    if (!set) return;
    FcFontSet record{};
    if (!ReadGuestBytes(&record, set, sizeof(record))) GuestFault_nid_no_patch(__func__);
    for (int i = 0; i < record.nfont; ++i) {
        FcPattern* pattern = nullptr;
        if (!ReadGuestBytes(&pattern, &record.fonts[i], sizeof(pattern))) GuestFault_nid_no_patch(__func__);
        FcPatternDestroy_nid_postfix(pattern);
    }
    std::free(record.fonts);
    std::free(set);
}

FcObjectSet* APS5_VABI FcObjectSetBuild(const char* first, ...) {
    std::size_t count = first ? 1 : 0;
#ifdef _WIN32
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, first);
#else
    va_list args;
    va_start(args, first);
#endif
    if (first) {
        for (const char* object = va_arg(args, const char*); object;
             object = va_arg(args, const char*)) {
            if (count >= static_cast<std::size_t>(std::numeric_limits<int>::max() / 8)) {
#ifdef _WIN32
                __builtin_sysv_va_end(args);
#else
                va_end(args);
#endif
                return nullptr;
            }
            ++count;
        }
    }
#ifdef _WIN32
    __builtin_sysv_va_end(args);
#else
    va_end(args);
#endif
    if (count > (std::numeric_limits<std::size_t>::max() - sizeof(FcObjectSet)) / sizeof(const char*))
        return nullptr;
    auto* set = static_cast<FcObjectSet*>(std::malloc(sizeof(FcObjectSet) + count * sizeof(const char*)));
    if (!set) return nullptr;
    set->nobject = 0;
    set->sobject = static_cast<int>(count * sizeof(const char*));
    set->objects = reinterpret_cast<const char**>(set + 1);
    if (!first) return set;

#ifdef _WIN32
    __builtin_sysv_va_start(args, first);
#else
    va_start(args, first);
#endif
    bool ok = true;
    try {
        for (const char* object = first; object; object = va_arg(args, const char*)) {
            char* copy = CopyObject(object, __func__);
            if (!copy) {
                ok = false;
                break;
            }
            set->objects[set->nobject++] = copy;
        }
    } catch (...) {
#ifdef _WIN32
        __builtin_sysv_va_end(args);
#else
        va_end(args);
#endif
        FcObjectSetDestroy(set);
        throw;
    }
#ifdef _WIN32
    __builtin_sysv_va_end(args);
#else
    va_end(args);
#endif
    if (!ok) {
        FcObjectSetDestroy(set);
        return nullptr;
    }
    return set;
}

void APS5_VABI FcObjectSetDestroy(FcObjectSet* set) {
    if (!set) return;
    FcObjectSet record{};
    if (!ReadGuestBytes(&record, set, sizeof(record))) GuestFault_nid_no_patch(__func__);
    for (int i = 0; i < record.nobject; ++i) {
        const char* object = nullptr;
        if (!ReadGuestBytes(&object, &record.objects[i], sizeof(object))) GuestFault_nid_no_patch(__func__);
        std::free(const_cast<char*>(object));
    }
    std::free(set);
}

}
