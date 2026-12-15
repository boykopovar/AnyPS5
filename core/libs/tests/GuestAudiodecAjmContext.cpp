#include "prx/libSceAudiodec.native/include/Api.hpp"
#include "SceTypes.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

constexpr int InvalidArgument = static_cast<int>(0x807F0002u);
constexpr int InvalidType = static_cast<int>(0x807F0001u);
constexpr int NotRegistered = static_cast<int>(0x8093000Au);
constexpr std::uint32_t Untouched = 0x5a5a5a5au;

using GetAjmContextFn = int (APS5_VABI*)(const void*, std::uint32_t*, std::uint32_t*);
using RegisterCodecFn = int (APS5_VABI*)(void*, std::uint32_t);
using UnregisterCodecFn = int (APS5_VABI*)(const void*, std::uint32_t);
using LifetimeFn = int (APS5_VABI*)(void*);

template <typename Function>
Function Resolve(const char* name) {
#ifdef _WIN32
    void* symbol = reinterpret_cast<void*>(GetProcAddress(LoadLibraryA("libSceAudiodec.native.prx"), name));
#else
    void* symbol = dlsym(RTLD_DEFAULT, name);
#endif
    if (!symbol) {
        std::fprintf(stderr, "%s is not exported by libSceAudiodec.native\n", name);
        std::abort();
    }
    return reinterpret_cast<Function>(symbol);
}

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "Audiodec GetAjmContext: %s\n", message);
    std::abort();
}

}

int main() {
    const auto getAjmContext = Resolve<GetAjmContextFn>("sceAudiodecGetAjmContext");
    const auto registerCodec = Resolve<RegisterCodecFn>("sceAudiodecRegisterCodec");
    const auto unregisterCodec = Resolve<UnregisterCodecFn>("sceAudiodecUnregisterCodec");
    const auto initialize = Resolve<LifetimeFn>("sceAudiodecInitialize");
    const auto terminate = Resolve<LifetimeFn>("sceAudiodecTerminate");
    alignas(8) unsigned char context[0x40];
    std::memset(context, 0xee, sizeof(context));
    const std::uint32_t ids[2] = {0x12345678u, 0x9abcdef0u};
    std::memcpy(context, ids, sizeof(ids));

    std::uint32_t ajmi = Untouched;
    std::uint32_t ajm = Untouched;
    Require(getAjmContext(nullptr, &ajmi, &ajm) == InvalidArgument && ajmi == Untouched && ajm == Untouched, "a null context was taken");
    Require(getAjmContext(context, &ajmi, &ajm) == 0 && ajmi == ids[0] && ajm == ids[1], "the two ids were not read from offsets 0 and 4");

    ajmi = Untouched;
    ajm = Untouched;
    Require(getAjmContext(context, nullptr, &ajm) == 0 && ajm == ids[1], "a null Ajmi output was not skipped");
    Require(getAjmContext(context, &ajmi, nullptr) == 0 && ajmi == ids[0], "a null Ajm output was not skipped");
    Require(getAjmContext(context, nullptr, nullptr) == 0, "two null outputs were not skipped");

    unsigned char before[sizeof(context)];
    std::memcpy(before, context, sizeof(context));
    Require(getAjmContext(context, &ajmi, &ajm) == 0 && std::memcmp(before, context, sizeof(context)) == 0, "the context was written");

    Require(unregisterCodec(nullptr, 0) == InvalidArgument, "a null context was not rejected");
    Require(unregisterCodec(nullptr, 3) == InvalidArgument, "a null context with a codec type was not rejected");
    Require(unregisterCodec(context, 0) == InvalidType, "codec type 0 was not rejected");
    Require(unregisterCodec(context, 5) == InvalidType, "codec type 5 was not rejected");
    Require(unregisterCodec(context, 13) == InvalidType, "codec type 13 was not rejected");
    for (const auto invalid : {7u, 8u, 9u, 14u, 100u, 0xFFFFFFFFu}) {
        Require(unregisterCodec(context, invalid) == InvalidType, "invalid codec type was not rejected");
    }
    Require(std::memcmp(before, context, sizeof(context)) == 0, "the rejected-type calls wrote the context");

    alignas(8) unsigned char live[sizeof(context)];
    std::memset(live, 0, sizeof(live));
    Require(initialize(live) == 0, "a live context was not opened");

    alignas(8) unsigned char idle[sizeof(context)];
    std::memset(idle, 0, sizeof(idle));
    std::memcpy(idle, live, 8);
    unsigned char idleBefore[sizeof(idle)];
    std::memcpy(idleBefore, idle, sizeof(idle));
    Require(unregisterCodec(idle, 11) == NotRegistered, "codec type 11 with a clear flag was not rejected");
    Require(unregisterCodec(idle, 12) == NotRegistered, "codec type 12 with a clear flag was not rejected");
    Require(std::memcmp(idleBefore, idle, sizeof(idle)) == 0, "the clear-flag calls wrote the context");

    Require(registerCodec(nullptr, 0) == InvalidArgument, "register null context rejected");
    Require(registerCodec(nullptr, 1) == InvalidArgument, "register null context with valid type rejected");
    Require(registerCodec(context, 0) == InvalidType, "register codec type 0 rejected");
    Require(registerCodec(context, 5) == InvalidType, "register codec type 5 rejected");
    Require(registerCodec(context, 13) == InvalidType, "register codec type 13 rejected");
    for (const auto invalid : {7u, 8u, 9u, 14u, 100u, 0xFFFFFFFFu}) {
        Require(registerCodec(context, invalid) == InvalidType, "register invalid codec type rejected");
    }

    for (const auto codec : {1u, 2u, 3u, 6u}) {
        Require(registerCodec(live, codec) == 0, "register backend codec succeeds");
        Require(unregisterCodec(live, codec) == 0, "unregister backend codec succeeds");
    }
    for (const auto codec : {4u, 10u}) {
        Require(registerCodec(live, codec) == InvalidType, "register of a codec Ajmi refuses was not rejected");
        Require(unregisterCodec(live, codec) == InvalidType, "unregister of a codec Ajmi refuses was not rejected");
    }

    Require(registerCodec(idle, 11) == 0, "register first opus codec 11");
    Require(registerCodec(idle, 11) == static_cast<int>(0x80930009u), "repeat register opus codec 11 rejected");
    Require(registerCodec(idle, 12) == 0, "register second opus codec 12 when 11 is set");
    Require(registerCodec(idle, 12) == static_cast<int>(0x80930009u), "repeat register opus codec 12 rejected");
    Require(unregisterCodec(idle, 11) == 0, "unregister opus codec 11 when 12 is still set");
    Require(unregisterCodec(idle, 11) == NotRegistered, "unregister already cleared opus codec 11");
    Require(unregisterCodec(idle, 12) == 0, "unregister remaining opus codec 12");
    Require(unregisterCodec(idle, 12) == NotRegistered, "unregister already cleared opus codec 12");

    Require(registerCodec(idle, 12) == 0, "register first opus codec 12");
    Require(registerCodec(idle, 12) == static_cast<int>(0x80930009u), "repeat register opus codec 12 rejected");
    Require(registerCodec(idle, 11) == 0, "register second opus codec 11 when 12 is set");
    Require(registerCodec(idle, 11) == static_cast<int>(0x80930009u), "repeat register opus codec 11 rejected");
    Require(unregisterCodec(idle, 12) == 0, "unregister opus codec 12 when 11 is still set");
    Require(unregisterCodec(idle, 12) == NotRegistered, "unregister already cleared opus codec 12");
    Require(unregisterCodec(idle, 11) == 0, "unregister remaining opus codec 11");
    Require(unregisterCodec(idle, 11) == NotRegistered, "unregister already cleared opus codec 11");
    Require(terminate(live) == 0, "the live context was not released");

    std::puts("Audiodec GetAjmContext tests passed");
    return 0;
}
