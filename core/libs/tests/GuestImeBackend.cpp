#include "prx/libSceImeBackend/include/Api.hpp"
#include <array>
#include <cstddef>
#include <cstdlib>
#include <stdexcept>
#include <string_view>

#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

void Require(bool value) { if (!value) std::abort(); }

template<typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

void CheckParamInit() {
    sceImeBackendParamInit(nullptr);
    Require(Faults([] { sceImeBackendParamInit(reinterpret_cast<void*>(0x10)); }));
    for (const unsigned char fill : {static_cast<unsigned char>(0xaa), static_cast<unsigned char>(0x00), static_cast<unsigned char>(0xff)}) {
        std::array<unsigned char, 0x40> buffer{};
        buffer.fill(fill);
        sceImeBackendParamInit(buffer.data() + 8);
        for (std::size_t i = 0; i < buffer.size(); ++i) {
            const bool inside = i >= 8 && i < 8 + 0x28;
            const unsigned char expected = !inside ? fill : i < 12 ? 0xff : 0;
            Require(buffer[i] == expected);
        }
        for (std::size_t i = 8; i < 8 + 0x28; ++i) buffer[i] = 0x5Au;
        sceImeBackendParamInit(buffer.data() + 8);
        for (std::size_t i = 0; i < buffer.size(); ++i) {
            const bool inside = i >= 8 && i < 8 + 0x28;
            const unsigned char expected = !inside ? fill : i < 12 ? 0xff : 0;
            Require(buffer[i] == expected);
        }
    }
}

void CheckForTestFunction() {
    for (int call = 0; call < 3; ++call) {
        Require(sceImeBackendForTestFunction() == static_cast<int>(0x80bc10ffu));
    }
}

#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
void CheckWritableProbeFailure() {
    std::fflush(nullptr);
    const pid_t child = fork();
    Require(child >= 0);
    if (child == 0) {
        struct rlimit limit {};
        if (getrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(20);
        constexpr rlim_t Ceiling = 64;
        if (limit.rlim_cur > Ceiling) {
            limit.rlim_cur = Ceiling;
            if (setrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(21);
        }
        for (;;) {
            const int fd = open("/dev/null", O_RDONLY);
            if (fd < 0) break;
        }
        if (errno != EMFILE) _exit(22);
        SceImeBackendParam param {};
        param.mode = 0;
        param.maxLength = 4;
        param.type = 0;
        param.field18 = 0;
        if (sceImeBackendOpen(&param, nullptr) != 0) _exit(23);
        void* const readOnly = mmap(nullptr, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (readOnly == MAP_FAILED) _exit(24);
        auto* const selected = static_cast<std::uint16_t*>(readOnly);
        auto* const text = static_cast<char16_t*>(readOnly);
        try {
            if (sceImeBackendGetConvertMode(static_cast<int*>(readOnly)) != static_cast<int>(0x80bc1031u)) _exit(30);
            if (sceImeBackendGetCandidateSelect(selected) != static_cast<int>(0x80bc1031u)) _exit(31);
            if (sceImeBackendGetCandidateList(selected, text) != static_cast<int>(0x80bc1031u)) _exit(32);
            if (sceImeBackendGetString(0, text, 4) != static_cast<int>(0x80bc1031u)) _exit(33);
        } catch (const std::runtime_error&) {
            _exit(34);
        }
        _exit(0);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child);
    Require(WIFEXITED(status));
    Require(WEXITSTATUS(status) == 0);
}
#endif

}

int main() {
    CheckParamInit();
    CheckForTestFunction();
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_LEAK__) && !defined(ANYPS5_ENABLE_ASAN) && !defined(ANYPS5_ENABLE_TSAN)
    CheckWritableProbeFailure();
#endif
    return 0;
}
