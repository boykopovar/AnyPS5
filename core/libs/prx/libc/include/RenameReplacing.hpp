#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_RENAMEREPLACING_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_RENAMEREPLACING_HPP

#include <chrono>
#include <filesystem>
#include <system_error>
#include <thread>

namespace File {

inline void RenameReplacing(const std::filesystem::path& from, const std::filesystem::path& to) {
#ifdef _WIN32
    std::error_code error;
    for (int attempt = 0; attempt < 20; ++attempt) {
        std::filesystem::rename(from, to, error);
        if (error != std::errc::permission_denied) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!error) return;
#endif
    std::filesystem::rename(from, to);
}

}

#endif
