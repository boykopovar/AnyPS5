#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libScePosixForWebKit/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#include <array>
#include <cerrno>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
extern "C" _invalid_parameter_handler _set_thread_local_invalid_parameter_handler(_invalid_parameter_handler);
#else
#include <unistd.h>
#endif

namespace {

int Failure(int error) {
    *__error_nid_postfix() = error;
    return -1;
}

#ifdef _WIN32
void IgnoreInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, std::uintptr_t) {}
#endif
}

extern "C" int APS5_VABI isatty_nid_postfix(int descriptor) {
    if (GuestSocketIsOpen_nid_no_patch(descriptor)) {
        Failure(25);
        return 0;
    }
#ifdef _WIN32
    const auto previous = _set_thread_local_invalid_parameter_handler(IgnoreInvalidParameter);
    const auto handle = reinterpret_cast<HANDLE>(::_get_osfhandle(descriptor));
    _set_thread_local_invalid_parameter_handler(previous);
    if (handle == INVALID_HANDLE_VALUE) {
        Failure(9);
        return 0;
    }
    DWORD mode = 0;
    if (::GetConsoleMode(handle, &mode)) return 1;
    Failure(25);
#else
    if (::isatty(descriptor)) return 1;
    Failure(errno == EBADF ? 9 : 25);
#endif
    return 0;
}

namespace {

struct RestoreErrno {
    int saved = *__error_nid_postfix();
    ~RestoreErrno() { *__error_nid_postfix() = saved; }
};

int TerminalName(int descriptor, char* buffer, std::size_t length, [[maybe_unused]] const char* function) {
    if (length == 0) return 34;
    if (buffer == nullptr) return 22;
    const RestoreErrno restore;
    if (!isatty_nid_postfix(descriptor)) return *__error_nid_postfix();
#ifdef _WIN32
    NotImplemented_nid_no_patch(function);
#else
    std::array<char, 1024> name{};
    if (::ttyname_r(descriptor, name.data(), name.size()) != 0) return 25;
    const std::size_t size = std::strlen(name.data()) + 1;
    if (size > length) return 34;
    if (!GuestCopyOut_nid_no_patch(buffer, name.data(), size)) return 14;
    return 0;
#endif
}

}

extern "C" int APS5_VABI ttyname_r_nid_postfix(int descriptor, char* buffer, std::size_t length) {
    return TerminalName(descriptor, buffer, length, __func__);
}

extern "C" char* APS5_VABI ttyname_nid_postfix(int descriptor) {
    thread_local std::array<char, 1024> name{};
    const int error = TerminalName(descriptor, name.data(), name.size(), __func__);
    if (error != 0) {
        *__error_nid_postfix() = error;
        return nullptr;
    }
    return name.data();
}
