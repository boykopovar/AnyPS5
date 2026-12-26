#include "prx/libSceAgcDriver/Execution/include/PipelineVariantTrace.hpp"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace AgcDriver {

std::FILE* PipelineVariantTrace::CreateBootFile(const std::filesystem::path& path) {
#ifdef _WIN32
    const HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return nullptr;
    const int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_WRONLY | _O_BINARY);
    if (descriptor < 0) {
        CloseHandle(handle);
        return nullptr;
    }
    std::FILE* file = _fdopen(descriptor, "wb");
    if (file == nullptr) _close(descriptor);
    return file;
#else
    const int descriptor = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (descriptor < 0) return nullptr;
    std::FILE* file = ::fdopen(descriptor, "wb");
    if (file == nullptr) ::close(descriptor);
    return file;
#endif
}

PipelineVariantTrace::Input PipelineVariantTrace::OpenBootInput(const std::filesystem::path& path, std::FILE*& file) {
    file = nullptr;
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) return Input::Special;
    const HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return Input::Failed;
    if (GetFileType(handle) != FILE_TYPE_DISK) {
        CloseHandle(handle);
        return Input::Special;
    }
    const int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_RDONLY | _O_BINARY);
    if (descriptor < 0) {
        CloseHandle(handle);
        return Input::Failed;
    }
    file = _fdopen(descriptor, "rb");
    if (file == nullptr) {
        _close(descriptor);
        return Input::Failed;
    }
    return Input::Opened;
#else
    const int descriptor = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    if (descriptor < 0) return Input::Failed;
    struct stat status {};
    if (::fstat(descriptor, &status) != 0) {
        ::close(descriptor);
        return Input::Failed;
    }
    if (!S_ISREG(status.st_mode)) {
        ::close(descriptor);
        return Input::Special;
    }
    file = ::fdopen(descriptor, "rb");
    if (file == nullptr) {
        ::close(descriptor);
        return Input::Failed;
    }
    return Input::Opened;
#endif
}

std::filesystem::path PipelineVariantTrace::TemporaryPath(const std::filesystem::path& path, std::uint32_t attempt) {
#ifdef _WIN32
    const auto process = static_cast<unsigned long long>(GetCurrentProcessId());
#else
    const auto process = static_cast<unsigned long long>(::getpid());
#endif
    return std::filesystem::path(path).concat("." + std::to_string(process) + "." + std::to_string(attempt) + ".tmp");
}

bool PipelineVariantTrace::ReplaceBootFile(const std::filesystem::path& from, const std::filesystem::path& to) {
#ifdef _WIN32
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}

}
