#include "Ngs2Test.hpp"
#include "../src/Ngs2Internal.hpp"

#include <cstring>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

static Ngs2ContextBufferInfo MapBuffer(std::size_t size) {
    Ngs2ContextBufferInfo info{};
#ifdef _WIN32
    info.host_buffer = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(info.host_buffer != nullptr);
#else
    info.host_buffer = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(info.host_buffer != MAP_FAILED);
#endif
    info.host_buffer_size = size;
    return info;
}

static void UnmapBuffer(const Ngs2ContextBufferInfo& info) {
#ifdef _WIN32
    Require(VirtualFree(info.host_buffer, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(info.host_buffer, info.host_buffer_size) == 0);
#endif
}

static uintptr_t PlaceRack(uintptr_t system, const Ngs2ContextBufferInfo& info) {
    uintptr_t rack = 0;
    Require(sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SAMPLER, nullptr, &info, &rack) == SCE_NGS2_OK && rack != 0);
    return rack;
}

static std::size_t RackBytes() {
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_SAMPLER, nullptr, &query) == SCE_NGS2_OK);
    return query.host_buffer_size;
}

static void TestReleasedBuffer() {
    const auto first = CreateSystem();
    const auto kept = CreateRack(first, SCE_NGS2_RACK_ID_SAMPLER);
    const auto buffer = MapBuffer(RackBytes());
    PlaceRack(first, buffer);
    Require(sceNgs2SystemDestroy(first, nullptr) == SCE_NGS2_OK);
    UnmapBuffer(buffer);
    const auto second = CreateSystem();
    const auto rack = CreateRack(second, SCE_NGS2_RACK_ID_SAMPLER);
    Require(Flags(Voice(rack)) == 0);
    std::uint32_t flags = 0;
    Require(sceNgs2VoiceGetStateFlags(1, &flags) == SCE_NGS2_ERROR_INVALID_VOICE_HANDLE);
    Require(Voice(kept) != 0);
    Require(sceNgs2RackDestroy(kept, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2SystemDestroy(second, nullptr) == SCE_NGS2_OK);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
}

static void TestReusedBuffer() {
    const auto first = CreateSystem();
    const auto buffer = MapBuffer(RackBytes());
    const auto oldVoice = Voice(PlaceRack(first, buffer));
    Require(sceNgs2SystemDestroy(first, nullptr) == SCE_NGS2_OK);
    std::memset(buffer.host_buffer, 0xa5, buffer.host_buffer_size);
    const auto second = CreateSystem();
    const auto rack = PlaceRack(second, buffer);
    const auto voice = Voice(rack);
    std::uint32_t flags = 0;
    Require(Flags(voice) == 0);
    Require(sceNgs2VoiceGetStateFlags(oldVoice, &flags) == SCE_NGS2_ERROR_INVALID_VOICE_HANDLE);
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    std::memset(buffer.host_buffer, 0xa5, buffer.host_buffer_size);
    uintptr_t handle = 0;
    Require(sceNgs2RackGetVoiceHandle(rack, 0, &handle) == SCE_NGS2_ERROR_INVALID_RACK_HANDLE);
    Require(sceNgs2VoiceGetStateFlags(voice, &flags) == SCE_NGS2_ERROR_INVALID_VOICE_HANDLE);
    Require(sceNgs2SystemDestroy(second, nullptr) == SCE_NGS2_OK);
    UnmapBuffer(buffer);
}

int main(int argc, char** argv) {
    if (argc > 1) {
        if (std::string(argv[1]) == "released") TestReleasedBuffer();
        else TestReusedBuffer();
        std::puts("NGS2 detached rack buffer passed");
        return 0;
    }
    const auto system = CreateSystem();
    const auto rack = CreateRack(system, SCE_NGS2_RACK_ID_SAMPLER);
    const auto handle = Voice(rack);
    Control(handle, SCE_NGS2_SAMPLER_VOICE_PARAM_SETUP, Ngs2SamplerVoiceSetupParam{{}, {SCE_NGS2_WAVEFORM_TYPE_PCM_I16L, 2, 48000, 0, 0, 0}});
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
    Ngs2SamplerVoiceFilterParam parameter{{sizeof(parameter), 0, SCE_NGS2_SAMPLER_VOICE_PARAM_FILTER}, 0, 1, 2, 1, 1000.0f, 0.75f, 0.5f, {}};
    Require(sceNgs2VoiceControl(handle, &parameter.header) == SCE_NGS2_OK);
    const auto& voice = *reinterpret_cast<const Ngs2Voice*>(handle);
    Require(voice.rack->system == nullptr && voice.filters.size() == 1);
    const auto& filter = voice.filters.front();
    Require(filter.enabled && filter.pending && filter.bypassMask == 2);
    Require(filter.parameter.frequency == 1000.0f && filter.parameter.q == 0.75f && filter.parameter.level == 0.5f);
    parameter.frequency = 2000.0f;
    parameter.q = 1.0f;
    Require(filter.parameter.frequency == 1000.0f && filter.parameter.q == 0.75f);
    Require(sceNgs2VoiceControl(handle, &parameter.header) == SCE_NGS2_OK);
    Require(filter.parameter.frequency == 2000.0f && filter.parameter.q == 1.0f && filter.pending);
    parameter.type = 0;
    Require(sceNgs2VoiceControl(handle, &parameter.header) == SCE_NGS2_OK);
    Require(!filter.enabled && !filter.pending && filter.history.empty());
    Require(sceNgs2RackDestroy(rack, nullptr) == SCE_NGS2_OK);
    std::puts("NGS2 detached filter parameter ownership passed");
    return 0;
}
