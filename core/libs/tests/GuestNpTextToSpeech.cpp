#include "prx/libSceNpTextToSpeech/libSceNpTextToSpeech.hpp"

#include <cerrno>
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
    constexpr int notInitialized = static_cast<int>(0x8194F009u);
    constexpr int invalidArgument = static_cast<int>(0x8194F004u);
    alignas(8) unsigned char param[0x40]{};
    Require(sceNpTextToSpeechInitialize(nullptr) == invalidArgument);
    Require(sceNpTextToSpeechInitialize(param) == invalidArgument);
    param[2] = 0x02;
    param[0] = 0x01;
    Require(sceNpTextToSpeechInitialize(param) == invalidArgument);
    param[0] = 0x00;
    errno = 71;
    Require(ThrowsNotImplemented([&] { sceNpTextToSpeechInitialize(param); }, "sceNpTextToSpeechInitialize not implemented"));
    Require(errno == 71);
    errno = 71;
    Require(Faults([] { sceNpTextToSpeechInitialize(reinterpret_cast<const void*>(std::uintptr_t{0x10})); }, "sceNpTextToSpeechInitialize"));
    Require(errno == 71);
    for (int call = 0; call < 2; ++call) {
        Require(sceNpTextToSpeechCreateContext() == notInitialized);
        Require(sceNpTextToSpeechDestroyContext() == notInitialized);
        Require(sceNpTextToSpeechGetEvent() == notInitialized);
        Require(sceNpTextToSpeechTerminate() == notInitialized);
        Require(libSceNpTextToSpeechUnknown__minus_wGjkwcjXWs_nid_no_patch() == notInitialized);
        Require(libSceNpTextToSpeechUnknown_APYz0RAIugo_nid_no_patch() == notInitialized);
        Require(libSceNpTextToSpeechUnknown_Fp7i5mx3JWM_nid_no_patch() == notInitialized);
        Require(libSceNpTextToSpeechUnknown_i3MidGD_minus_Zfk_nid_no_patch() == notInitialized);
        Require(libSceNpTextToSpeechUnknown_oIMRm6q4pUM_nid_no_patch() == notInitialized);
        Require(libSceNpTextToSpeechUnknown_rIXr2WILhUE_nid_no_patch() == notInitialized);
    }
    return 0;
}
