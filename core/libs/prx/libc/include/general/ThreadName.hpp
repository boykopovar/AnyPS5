#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GENERAL_THREADNAME_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GENERAL_THREADNAME_HPP

#ifdef _WIN32
#include <cstddef>
#include <cstring>
#include <string>
#include <windows.h>

namespace ThreadName {

template<typename TFunction>
inline TFunction Resolve(const char* name) {
    TFunction function = nullptr;
    const auto kernel = GetModuleHandleW(L"Kernel32.dll");
    if (kernel == nullptr) return function;
    const FARPROC address = GetProcAddress(kernel, name);
    static_assert(sizeof(function) == sizeof(address));
    std::memcpy(&function, &address, sizeof(function));
    return function;
}

inline HRESULT SetCurrent(const char* name) {
    if (name == nullptr) return E_INVALIDARG;
    using SetThreadDescriptionFunction = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    const auto setThreadDescription = Resolve<SetThreadDescriptionFunction>("SetThreadDescription");
    if (setThreadDescription == nullptr) return S_FALSE;
    if (name[0] == '\0') return setThreadDescription(GetCurrentThread(), L"");
    std::wstring wideName;
    const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, nullptr, 0);
    if (required > 0) {
        wideName.resize(static_cast<std::size_t>(required));
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, wideName.data(), required) > 0) {
            wideName.pop_back();
            return setThreadDescription(GetCurrentThread(), wideName.c_str());
        }
    }
    const DWORD error = GetLastError();
    if (error != ERROR_NO_UNICODE_TRANSLATION) {
        return error != 0 ? HRESULT_FROM_WIN32(error) : E_FAIL;
    }
    wideName.clear();
    wideName.reserve(std::strlen(name));
    for (const char* cursor = name; *cursor != '\0'; ++cursor) {
        wideName.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*cursor)));
    }
    return setThreadDescription(GetCurrentThread(), wideName.c_str());
}

}
#elif defined(__linux__)
#include <cerrno>
#include <cstddef>
#include <fcntl.h>
#include <pthread.h>
#include <string>
#include <unistd.h>

namespace ThreadName {

inline constexpr std::size_t HostNameBytes = 15;

inline std::string HostName(const char* name) {
    std::string text(name);
    if (text.size() > HostNameBytes) std::erase(text, ' ');
    if (text.size() > HostNameBytes) {
        std::size_t end = HostNameBytes;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0u) == 0x80u) --end;
        text.resize(end);
    }
    return text;
}

inline int SetCurrent(const char* name) {
    if (name == nullptr) return EINVAL;
    return pthread_setname_np(pthread_self(), HostName(name).c_str());
}

inline int SetTask(int tid, const char* name) {
    if (name == nullptr || tid <= 0) return EINVAL;
    const auto path = "/proc/self/task/" + std::to_string(tid) + "/comm";
    const int file = open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (file < 0) return errno;
    const auto text = HostName(name);
    const auto writeSize = text.size() + 1;
    const auto written = write(file, text.c_str(), writeSize);
    const int error = written == static_cast<ssize_t>(writeSize) ? 0 : written < 0 ? errno : EIO;
    close(file);
    return error;
}

}
#endif

#endif
