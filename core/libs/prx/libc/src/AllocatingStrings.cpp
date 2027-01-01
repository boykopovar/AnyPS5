#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostErrno.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdarg>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
extern "C" _invalid_parameter_handler _set_thread_local_invalid_parameter_handler(_invalid_parameter_handler);
#else
#include <unistd.h>
#endif

namespace {
std::atomic<GuestWriteHook_nid_no_patch> g_guestWriteHook{nullptr};

char* DuplicateString(const char* source, std::size_t limit, const char* function) {
    if (!source && limit != 0) GuestFault_nid_no_patch(function);
    const int savedErrno = errno;
    try {
        std::string text;
        const auto base = reinterpret_cast<std::uintptr_t>(source);
        for (std::size_t offset = 0; offset < limit;) {
            if (offset > std::numeric_limits<std::uintptr_t>::max() - base) {
                errno = savedErrno;
                GuestFault_nid_no_patch(function);
            }
            const auto current = base + offset;
            char buffer[256];
            const auto toPageEnd = 4096 - static_cast<std::size_t>(current % 4096);
            const std::size_t chunk = limit - offset < sizeof(buffer) ? limit - offset : sizeof(buffer);
            const std::size_t copied = toPageEnd < chunk ? toPageEnd : chunk;
            if (!GuestCopyIn_nid_no_patch(buffer, reinterpret_cast<const void*>(current), copied)) {
                errno = savedErrno;
                GuestFault_nid_no_patch(function);
            }
            if (const auto* end = static_cast<const char*>(std::memchr(buffer, '\0', copied))) {
                text.append(buffer, static_cast<std::size_t>(end - buffer));
                break;
            }
            text.append(buffer, copied);
            offset += copied;
        }
        errno = savedErrno;
        auto* result = static_cast<char*>(ApplicationHeapAllocate_nid_no_patch(text.size() + 1));
        if (!result) { errno = 12; return nullptr; }
        std::memcpy(result, text.data(), text.size());
        result[text.size()] = '\0';
        return result;
    } catch (const std::bad_alloc&) {
        errno = 12;
        return nullptr;
    }
}
}

extern "C" {

void LibcSetGuestWriteHook_nid_no_patch(GuestWriteHook_nid_no_patch hook) {
    g_guestWriteHook.store(hook, std::memory_order_release);
}

GuestWriteHook_nid_no_patch LibcGetGuestWriteHook_nid_no_patch() {
    return g_guestWriteHook.load(std::memory_order_acquire);
}

char* APS5_VABI strndup_nid_postfix(const char* source, std::size_t limit) {
    return DuplicateString(source, limit, __func__);
}

char* APS5_VABI strdup_nid_postfix(const char* source) {
    return DuplicateString(source, static_cast<std::size_t>(-1), __func__);
}

int APS5_VABI asprintf_nid_postfix(char** destination, const char* format, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
#else
    std::va_list args;
    va_start(args, format);
#endif
    const int result = vasprintf_nid_postfix(destination, format, reinterpret_cast<VaList*>(args));
#ifdef _WIN32
    __builtin_sysv_va_end(args);
#else
    va_end(args);
#endif
    return result;
}

int APS5_VABI vdprintf_nid_postfix(int descriptor, const char* format, VaList* args) {
    if (descriptor > SHRT_MAX) {
        errno = 24;
        return -1;
    }
    const int savedCallerErrno = errno;
    char* text = nullptr;
    const int count = vasprintf_nid_postfix(&text, format, args);
    if (count < 0) return -1;
    std::unique_ptr<char, decltype(&ApplicationHeapFree_nid_no_patch)> owner(text, ApplicationHeapFree_nid_no_patch);
    std::size_t remaining = static_cast<std::size_t>(count);
    const char* ptr = text;
    int writeError = 0;
    while (remaining > 0) {
        std::int64_t written = 0;
        if (const auto hook = g_guestWriteHook.load(std::memory_order_acquire)) {
            written = hook(descriptor, ptr, remaining);
            if (written <= 0) {
                writeError = errno;
                break;
            }
        } else {
#ifdef _WIN32
            const auto ignore = +[](const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, std::uintptr_t) {};
            const auto previous = _set_thread_local_invalid_parameter_handler(ignore);
            written = ::_write(descriptor, ptr, static_cast<unsigned int>(remaining));
            const int nativeError = errno;
            _set_thread_local_invalid_parameter_handler(previous);
#else
            written = ::write(descriptor, ptr, remaining);
            const int nativeError = errno;
#endif
            if (written <= 0) {
                writeError = written < 0 ? GuestErrnoFromHost_nid_no_patch(nativeError) : nativeError;
                break;
            }
        }
        ptr += written;
        remaining -= static_cast<std::size_t>(written);
    }
    owner.reset();
    if (remaining > 0) {
        if (writeError != 0) errno = writeError;
        return -1;
    }
    errno = savedCallerErrno;
    return count;
}

int APS5_VABI dprintf_nid_postfix(int descriptor, const char* format, ...) {
#ifdef _WIN32
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
#else
    std::va_list args;
    va_start(args, format);
#endif
    const int result = vdprintf_nid_postfix(descriptor, format, reinterpret_cast<VaList*>(args));
#ifdef _WIN32
    __builtin_sysv_va_end(args);
#else
    va_end(args);
#endif
    return result;
}

}
