#include "prx/libSceNpSpeechToText/libSceNpSpeechToText.hpp"

#include "GuardedBuffer.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool value) {
    if (!value) std::abort();
}

template <typename Callable>
bool Faults(Callable&& callable, const char* function) {
    try {
        callable();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strstr(message, function) != nullptr && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

template <typename Callable>
bool ThrowsNotImplemented(Callable&& callable, const char* expected) {
    try {
        callable();
    } catch (const std::runtime_error& error) {
        return std::strcmp(error.what(), expected) == 0;
    }
    return false;
}

} // namespace

int main() {
    constexpr int notInitialized = static_cast<int>(0x8193F000u);
    constexpr int invalidArgument = static_cast<int>(0x8193F003u);
    alignas(8) unsigned char param[0x40]{};
    Require(sceNpSpeechToTextInitialize(nullptr) == invalidArgument);
    Require(sceNpSpeechToTextInitialize(param) == invalidArgument);
    param[2] = 0x02;
    param[0] = 0x01;
    Require(sceNpSpeechToTextInitialize(param) == invalidArgument);
    param[0] = 0x00;
    param[0x3f] = 1;
    Require(sceNpSpeechToTextInitialize(param) == invalidArgument);
    param[0x3f] = 0;
    param[4] = 1;
    Require(sceNpSpeechToTextInitialize(param) == invalidArgument);
    param[4] = 0;
    errno = 71;
    Require(ThrowsNotImplemented([&] { sceNpSpeechToTextInitialize(param); }, "sceNpSpeechToTextInitialize not implemented"));
    Require(errno == 71);
    errno = 71;
    Require(Faults([] { sceNpSpeechToTextInitialize(reinterpret_cast<const void*>(std::uintptr_t{0x10})); }, "sceNpSpeechToTextInitialize"));
    Require(errno == 71);
    {
        GuardedBuffer guarded;
        auto* const header = guarded.At<std::byte>(sizeof(std::uint32_t));
        const std::uint32_t invalid = 0;
        std::memcpy(header, &invalid, sizeof(invalid));
        errno = 71;
        Require(sceNpSpeechToTextInitialize(header) == invalidArgument);
        Require(errno == 71);
    }
    {
        GuardedBuffer guarded;
        auto* const header = guarded.At<std::byte>(sizeof(std::uint32_t));
        const std::uint32_t valid = 0x20000u;
        std::memcpy(header, &valid, sizeof(valid));
        errno = 71;
        Require(Faults([&] { sceNpSpeechToTextInitialize(header); }, "sceNpSpeechToTextInitialize"));
        Require(errno == 71);
    }
    for (int call = 0; call < 2; ++call) {
        Require(sceNpSpeechToTextCreateContext() == notInitialized);
        Require(sceNpSpeechToTextDestroyContext() == notInitialized);
        Require(sceNpSpeechToTextGetEvent() == notInitialized);
        Require(sceNpSpeechToTextStart() == notInitialized);
        Require(sceNpSpeechToTextStop() == notInitialized);
        Require(sceNpSpeechToTextTerminate() == notInitialized);
    }
    return 0;
}
