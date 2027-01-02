#include "prx/libSceAudiodec.native/include/Api.hpp"
#include "prx/libSceAudiodec/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceAjm.native/include/Api.hpp"
#include "prx/libSceAjmi/include/InventoryExports.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include <algorithm>
#include <array>
#include "prx/libc/include/general/VabiMacros.hpp"
#include "tests/ExportLookup.hpp"
#include "tests/CommandLineArgument.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int ErrorInvalidType = static_cast<int>(0x807F0001u);
constexpr int ErrorArgument = static_cast<int>(0x807F0002u);
constexpr int ErrorInvalidParamSize = static_cast<int>(0x807F0004u);
constexpr int ErrorInvalidBsiInfoSize = static_cast<int>(0x807F0005u);
constexpr int ErrorInvalidAuInfoSize = static_cast<int>(0x807F0006u);
constexpr int ErrorInvalidPcmItemSize = static_cast<int>(0x807F0007u);
constexpr int ErrorInvalidCtrlPointer = static_cast<int>(0x807F0008u);
constexpr int ErrorInvalidParamPointer = static_cast<int>(0x807F0009u);
constexpr int ErrorInvalidBsiInfoPointer = static_cast<int>(0x807F000Au);
constexpr int ErrorInvalidAuInfoPointer = static_cast<int>(0x807F000Bu);
constexpr int ErrorInvalidPcmItemPointer = static_cast<int>(0x807F000Cu);
constexpr int ErrorInvalidAuPointer = static_cast<int>(0x807F000Du);
constexpr int ErrorInvalidPcmPointer = static_cast<int>(0x807F000Eu);
constexpr int ErrorInvalidHandle = static_cast<int>(0x807F000Fu);
constexpr int ErrorInvalidAuSize = static_cast<int>(0x807F0011u);
constexpr int ErrorInvalidPcmSize = static_cast<int>(0x807F0012u);
constexpr int ErrorInvalidPriority = static_cast<int>(0x807FF000u);
constexpr int ErrorAlreadyRegistered = static_cast<int>(0x80930009u);
constexpr int ErrorNotRegistered = static_cast<int>(0x8093000Au);

const std::uint8_t AAC_ADTS[] = {
    0xFF, 0xF1, 0x4C, 0x80, 0x0F, 0x9F, 0xFC, 0xDC, 0x00, 0x4C, 0x61, 0x76, 0x63, 0x36, 0x33, 0x2E, 0x31, 0x2E, 0x31, 0x30, 0x32, 0x00, 0x42, 0x4D,
    0x9F, 0xFF, 0xFF, 0xE1, 0x40, 0xC9, 0xA1, 0xA2, 0xF4, 0x44, 0x23, 0x8E, 0xEA, 0x91, 0x95, 0xA9, 0x2E, 0xE5, 0xDC, 0x92, 0x3B, 0x65, 0xC0, 0xCE,
    0xCF, 0x8E, 0x0C, 0xEC, 0xEC, 0xEC, 0xEC, 0xED, 0x59, 0x49, 0x61, 0xBC, 0xA3, 0x44, 0xEA, 0x53, 0xA7, 0x08, 0x22, 0x06, 0x36, 0x6C, 0xD9, 0xB0,
    0x64, 0x48, 0xA5, 0x06, 0x36, 0x6C, 0x18, 0x19, 0x10, 0x30, 0x31, 0xB3, 0x66, 0xCD, 0x83, 0x22, 0x45, 0x29, 0xB3, 0x72, 0xCB, 0x14, 0x51, 0x45,
    0x14, 0x51, 0x45, 0x14, 0x51, 0x45, 0x40, 0x37, 0xD1, 0x78, 0x8E, 0x3B, 0xAA, 0x46, 0x56, 0xA4, 0xBB, 0x97, 0x72, 0x48, 0xED, 0x80, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x0E, 0xFF, 0xF1, 0x4C, 0x80, 0x18, 0xFF, 0xFC, 0x21, 0x48, 0x6C, 0xFE, 0x7E, 0x7E, 0x7E, 0x47, 0x51, 0x4B, 0xAA, 0xC9, 0x71,
    0x64, 0xB8, 0xB2, 0x5C, 0x3F, 0xFE, 0xD7, 0xFD, 0xFE, 0xB8, 0xD3, 0xBF, 0x5D, 0x7F, 0xFD, 0xFF, 0xFA, 0xFD, 0xFA, 0xE3, 0x8D, 0x7C, 0x7F, 0xFE,
    0x4F, 0xFA, 0xFD, 0xFA, 0xE3, 0x8D, 0x7E, 0xFF, 0xFF, 0x5F, 0xFD, 0xBE, 0xFD, 0x71, 0xD7, 0x01, 0xB7, 0x49, 0xCD, 0xA0, 0x90, 0x90, 0x96, 0xAF,
    0x1B, 0x1C, 0xBC, 0xFB, 0x50, 0x49, 0xFB, 0x71, 0x11, 0x44, 0x26, 0x28, 0x81, 0xA2, 0x53, 0x71, 0x2B, 0xE9, 0x11, 0x4E, 0x3E, 0x9C, 0xF1, 0x14,
    0xE3, 0xE9, 0xF4, 0x88, 0xA7, 0x1F, 0x4F, 0xA5, 0x8B, 0x0C, 0x9E, 0x62, 0x69, 0x10, 0xD3, 0x20, 0xBE, 0x58, 0x4A, 0x6D, 0x72, 0x38, 0xAE, 0x2C,
    0x4C, 0x51, 0x03, 0x44, 0xA6, 0xE2, 0x57, 0xD2, 0x22, 0x9C, 0x7D, 0x39, 0xE2, 0x29, 0xC7, 0xD3, 0xE9, 0x11, 0x4E, 0x3E, 0x9F, 0x42, 0x38, 0x42,
    0x93, 0xE5, 0x39, 0x62, 0x28, 0xA2, 0x88, 0xA2, 0x8A, 0x28, 0xA3, 0x87, 0x6A, 0x1D, 0xE8, 0x77, 0xA1, 0xDE, 0x9F, 0xFF, 0x6B, 0xFE, 0xFF, 0x5C,
    0x69, 0xDF, 0xAE, 0xBF, 0xFE, 0xFF, 0xFD, 0x7E, 0xFD, 0x70, 0x7F, 0x8F, 0xFF, 0xC9, 0xFF, 0x5F, 0xBF, 0x5C, 0x1F, 0xF3, 0xFF, 0xF5, 0xFF, 0xDB,
    0xEF, 0xD7, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0xFF, 0xF1, 0x4C, 0x80, 0x0B, 0xFF, 0xFC, 0x21, 0x77, 0x4F, 0xFF, 0xFF, 0xF0,
    0x24, 0x0A, 0xFA, 0x67, 0x34, 0xD7, 0x8E, 0xF7, 0xBC, 0xFF, 0xB7, 0xFE, 0xFA, 0xFA, 0x74, 0xD5, 0xAE, 0xE3, 0xBE, 0x4B, 0x40, 0xEF, 0xBF, 0xBF,
    0xBC, 0x2F, 0xFC, 0x7C, 0x7C, 0x66, 0x40, 0xF8, 0xF8, 0xF8, 0x03, 0xDF, 0xDE, 0x11, 0xF1, 0xF0, 0xD8, 0xCF, 0xEF, 0xA0, 0x64, 0xF8, 0x6C, 0x67,
    0xF7, 0x84, 0x64, 0xF8, 0x6C, 0x67, 0xF7, 0x29, 0x01, 0xBE, 0x99, 0xCD, 0x35, 0xE3, 0xBD, 0xEF, 0x3F, 0xED, 0xFF, 0xBE, 0xBE, 0x9D, 0x35, 0x6B,
    0xB8, 0xEF, 0x92, 0xD0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0xFF, 0xF1, 0x4C, 0x80, 0x0C, 0xFF, 0xFC, 0x21, 0x17, 0x4F, 0xFF, 0xFF, 0xF8, 0x26,
    0x0A, 0x88, 0x5D, 0x20, 0xA5, 0x56, 0x67, 0x3F, 0xF6, 0xFF, 0xDF, 0xAE, 0x2E, 0xE5, 0xC9, 0x72, 0x48, 0xE9, 0x90, 0x31, 0xAF, 0x1A, 0xF1, 0xAF,
    0xBA, 0xBE, 0xE5, 0xE0, 0x23, 0x2A, 0xCA, 0xBC, 0x6B, 0xC6, 0xBC, 0x6B, 0xC6, 0xBC, 0x6B, 0xC6, 0xBC, 0x6B, 0xC6, 0xB4, 0x69, 0x28, 0xA4, 0x46,
    0x92, 0x8A, 0x44, 0x69, 0x28, 0xA4, 0x46, 0x91, 0x1D, 0x24, 0x69, 0x11, 0xA4, 0x47, 0x30, 0x38, 0xF0, 0xE9, 0x05, 0x2A, 0xB3, 0x39, 0xFF, 0xB7,
    0xFE, 0xFD, 0x71, 0x77, 0x2E, 0x4B, 0x92, 0x1D, 0x32, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x80, 0xFF, 0xF1, 0x4C, 0x80, 0x0C, 0xFF, 0xFC,
    0x21, 0x17, 0x4F, 0xFF, 0xFF, 0xF8, 0x28, 0x59, 0xC4, 0xAD, 0x28, 0x99, 0x29, 0xAE, 0xF7, 0xF5, 0x6A, 0xB9, 0x2D, 0x25, 0xC7, 0x5C, 0x92, 0x02,
    0x13, 0x42, 0x16, 0x62, 0x16, 0x67, 0x76, 0x6D, 0xDA, 0xA9, 0x9A, 0xBF, 0xE3, 0xC9, 0x27, 0x5E, 0x8A, 0xE4, 0xA6, 0x6A, 0xE4, 0xA5, 0x1C, 0x73,
    0x35, 0x9B, 0x46, 0x6D, 0x19, 0xB4, 0x39, 0xA3, 0x36, 0x8C, 0xCD, 0x38, 0xD3, 0x8D, 0x66, 0x69, 0xC6, 0xB3, 0x68, 0xCD, 0xA3, 0x36, 0x8C, 0xDA,
    0x33, 0x50, 0x8E, 0x34, 0xA2, 0x64, 0xA6, 0xBB, 0xDF, 0xD5, 0xAA, 0xE4, 0xB4, 0x97, 0x1D, 0x72, 0x48, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1C,
};

bool HasNonZeroPcm(const std::vector<std::int16_t>& pcm, std::size_t bytes) {
    const std::size_t samples = bytes / sizeof(std::int16_t);
    for (std::size_t i = 0; i < samples; ++i) {
        if (pcm[i] != 0) return true;
    }
    return false;
}

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "GuestAudiodecNative: %s\n", message);
    std::abort();
}

std::uintptr_t g_expectedAddressA = 0;
std::size_t g_expectedSizeA = 0;
std::size_t g_hitsA = 0;
std::uintptr_t g_expectedAddressB = 0;
std::size_t g_expectedSizeB = 0;
std::size_t g_hitsB = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (g_expectedSizeA != 0 && address == g_expectedAddressA && bytes == g_expectedSizeA) ++g_hitsA;
    if (g_expectedSizeB != 0 && address == g_expectedAddressB && bytes == g_expectedSizeB) ++g_hitsB;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void CheckHostWriteGuards(const std::array<unsigned char, 32>& reference) {
    const ScopedHostWriteHook hook;

    auto* const unmapped = reinterpret_cast<void*>(std::uintptr_t{0x10});
    g_expectedAddressA = reinterpret_cast<std::uintptr_t>(unmapped);
    g_expectedSizeA = 32;
    g_hitsA = 0;
    g_expectedAddressB = 0;
    g_expectedSizeB = 0;
    g_hitsB = 0;
    errno = 37;
    Require(sceAudiodecGetContext(unmapped) == ErrorArgument, "GetContext unmapped rejects");
    Require(g_hitsA == 1, "GetContext unmapped opens HostWrite");
    Require(errno == 37, "GetContext unmapped preserves errno");

    g_expectedAddressA = 0;
    g_expectedSizeA = 32;
    g_hitsA = 0;
    errno = 38;
    Require(sceAudiodecGetContext(nullptr) == ErrorArgument, "GetContext null rejects");
    Require(g_hitsA == 0, "GetContext null skips HostWrite");
    Require(errno == 38, "GetContext null preserves errno");

    std::array<unsigned char, 32> output{};
    g_expectedAddressA = reinterpret_cast<std::uintptr_t>(output.data());
    g_expectedSizeA = 32;
    g_hitsA = 0;
    errno = 39;
    Require(sceAudiodecGetContext(output.data()) == 0, "GetContext valid succeeds");
    Require(g_hitsA >= 2, "GetContext valid opens HostWrite for check and copy");
    Require(errno == 39, "GetContext valid preserves errno");
    Require(std::memcmp(output.data(), reference.data(), 32) == 0, "GetContext valid copies module data");

    alignas(8) unsigned char context[64]{};
    auto* const lock = reinterpret_cast<unsigned char*>((reinterpret_cast<std::uintptr_t>(context) + 0xFu) & ~static_cast<std::uintptr_t>(7u));
    std::uint32_t flagVal = 1;
    std::memcpy(lock + 0xC, &flagVal, sizeof(flagVal));
    g_expectedAddressA = reinterpret_cast<std::uintptr_t>(lock);
    g_expectedSizeA = sizeof(PthreadRwlock);
    g_hitsA = 0;
    g_expectedAddressB = reinterpret_cast<std::uintptr_t>(lock + 8);
    g_expectedSizeB = sizeof(std::uint32_t);
    g_hitsB = 0;
    errno = 41;
    Require(sceAudiodecRegisterCodec(context, 11) == 0, "RegisterCodec 11 writable succeeds");
    Require(g_hitsA >= 1, "RegisterCodec 11 opens HostWrite for lock check");
    Require(g_hitsB >= 2, "RegisterCodec 11 opens HostWrite for flag check and write");
    Require(errno == 41, "RegisterCodec 11 writable preserves errno");

#ifdef _WIN32
    SYSTEM_INFO sysInfo{};
    GetSystemInfo(&sysInfo);
    const std::size_t pageSize = sysInfo.dwPageSize;
    void* const roPage = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(roPage != nullptr, "allocate readonly page");
#else
    const long page = sysconf(_SC_PAGESIZE);
    Require(page > 0, "page size");
    const std::size_t pageSize = static_cast<std::size_t>(page);
    void* const roPage = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(roPage != MAP_FAILED, "allocate readonly page");
#endif
    std::memset(roPage, 0, 64);
    auto* const roLock = reinterpret_cast<unsigned char*>((reinterpret_cast<std::uintptr_t>(roPage) + 0xFu) & ~static_cast<std::uintptr_t>(7u));
    std::memcpy(roLock + 0xC, &flagVal, sizeof(flagVal));
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(roPage, pageSize, PAGE_READONLY, &oldProtect) != 0, "protect readonly page");
#else
    Require(mprotect(roPage, pageSize, PROT_READ) == 0, "protect readonly page");
#endif

    g_expectedAddressA = reinterpret_cast<std::uintptr_t>(roLock);
    g_expectedSizeA = sizeof(PthreadRwlock);
    g_hitsA = 0;
    g_expectedAddressB = reinterpret_cast<std::uintptr_t>(roLock + 8);
    g_expectedSizeB = sizeof(std::uint32_t);
    g_hitsB = 0;
    errno = 42;
    Require(sceAudiodecRegisterCodec(roPage, 11) == ErrorArgument, "RegisterCodec 11 readonly rejects");
    Require(g_hitsA == 1, "RegisterCodec 11 readonly opens HostWrite for lock check");
    Require(g_hitsB == 0, "RegisterCodec 11 readonly stops after lock check");
    Require(errno == 42, "RegisterCodec 11 readonly preserves errno");

#ifdef _WIN32
    Require(VirtualFree(roPage, 0, MEM_RELEASE) != 0, "release readonly page");
#else
    Require(munmap(roPage, pageSize) == 0, "release readonly page");
#endif
}

void CheckDecoderRelease(void* context, std::uint32_t ajmi, std::uint32_t ajm) {
    for (std::uint32_t codec : {0u, 1u, 2u, 24u, 3u, 4u, 12u, 23u}) {
        const bool native = codec == 0 || codec == 1 || codec == 2 || codec == 24;
        const std::uint32_t owner = native ? ajm : ajmi;
        Require(sceAjmModuleRegister(owner, codec, 0) == 0, "register decoder codec");
        std::uint32_t instance = 0;
        const int created = native ? sceAjmInstanceCreate(owner, codec, 0, &instance) :
                                     sceAjmiInstanceCreate(owner, codec, 0, &instance);
        Require(created == 0 && sceAjmInstanceCodecType(instance) == codec, "live decoder");
        std::uint32_t swapped[] = {ajm, ajmi};
        Require(sceAudiodecDeleteDecoderEx(swapped, instance) == static_cast<int>(0x807f000fu),
                "wrong owner preserves live decoder");
        Require(sceAudiodecDeleteDecoderEx(context, instance) == 0, "delete using selected service");
        Require(sceAjmInstanceDestroy(owner, instance) == static_cast<int>(0x80930003u), "backend released decoder");
        Require(sceAudiodecDeleteDecoderEx(context, instance) == static_cast<int>(0x807f000fu), "map missing instance");
        Require(sceAjmModuleUnregister(owner, codec) == 0, "unregister decoder codec");
    }
    for (std::uint32_t codec : {6u, 9u, 20u, 25u, 0x3ffffu}) {
        std::uint32_t onlyAjm[] = {0, ajm};
        Require(sceAudiodecDeleteDecoderEx(onlyAjm, codec << 14) == static_cast<int>(0x80930002u),
                "other codec ids select the Ajmi context");
    }
}

}

struct AacStream {
    AudiodecParamM4aac param{sizeof(AudiodecParamM4aac), 1, 0, 3, 2, 0};
    AudiodecM4aacInfo info{};
    AudiodecAuInfo au{};
    AudiodecPcmItem pcm{};
    AudiodecCtrl ctrl{&param, &info, &au, &pcm};
    void* context;
    std::uint32_t handle;

    AacStream(void* context, std::uint32_t configNumber) : context(context) {
        param.ui_config_number = configNumber;
        info.ui_size = sizeof(info);
        au.ui_size = sizeof(au);
        pcm.ui_size = sizeof(pcm);
        const int created = sceAudiodecCreateDecoderEx(context, &ctrl, 3);
        Require(created > 0, "create an AAC decoder for a large input");
        handle = static_cast<std::uint32_t>(created);
    }

    ~AacStream() { sceAudiodecDeleteDecoderEx(context, handle); }

    template <typename Decode>
    int Run(Decode decode, const std::uint8_t* input, std::size_t inputBytes, std::uint8_t* output, std::size_t outputBytes) {
        au.p_au_addr = const_cast<std::uint8_t*>(input);
        au.ui_au_size = static_cast<std::uint32_t>(inputBytes);
        pcm.p_pcm_addr = output;
        pcm.ui_pcm_size = static_cast<std::uint32_t>(outputBytes);
        return decode(context, handle, &ctrl);
    }
};

void CheckLargeInput(void* context) {
    constexpr std::size_t largeInput = 1024 * 1024 + 1;
    constexpr std::size_t frameBytes = 1024 * 2 * sizeof(std::int16_t);
    std::vector<std::uint8_t> stream;
    while (stream.size() < largeInput) stream.insert(stream.end(), std::begin(AAC_ADTS), std::end(AAC_ADTS));

    std::vector<std::uint8_t> expected;
    {
        AacStream single(context, 0);
        std::vector<std::uint8_t> frame(frameBytes);
        for (std::size_t offset = 0; offset < stream.size(); offset += single.au.ui_au_size) {
            Require(single.Run(sceAudiodecDecodeEx, stream.data() + offset, stream.size() - offset, frame.data(), frame.size()) == 0 &&
                        single.au.ui_au_size != 0,
                    "DecodeEx takes one frame from more than 1 MiB of input");
            expected.insert(expected.end(), frame.begin(), frame.begin() + single.pcm.ui_pcm_size);
        }
    }

    std::vector<std::uint8_t> output(expected.size() + frameBytes);
    {
        AacStream whole(context, 0);
        Require(whole.Run(sceAudiodecDecode2Ex, stream.data(), stream.size(), output.data(), output.size()) == 0,
                "Decode2Ex accepts more than 1 MiB of input");
        Require(whole.au.ui_au_size == stream.size() && whole.pcm.ui_pcm_size == expected.size(), "Decode2Ex consumes the whole large input");
        Require(std::equal(expected.begin(), expected.end(), output.begin()), "Decode2Ex decodes a large input as DecodeEx does frame by frame");
    }

    std::fill(output.begin(), output.end(), std::uint8_t{});
    {
        AacStream limited(context, 0);
        std::size_t consumed = 0;
        std::size_t produced = 0;
        while (consumed < stream.size()) {
            const std::size_t room = std::min(output.size() - produced, 100 * frameBytes + 1);
            Require(limited.Run(sceAudiodecDecode2Ex, stream.data() + consumed, stream.size() - consumed, output.data() + produced, room) == 0 &&
                        limited.au.ui_au_size != 0,
                    "Decode2Ex continues a large input after a full PCM buffer");
            consumed += limited.au.ui_au_size;
            produced += limited.pcm.ui_pcm_size;
        }
        Require(consumed == stream.size() && produced == expected.size() && std::equal(expected.begin(), expected.end(), output.begin()),
                "a large input decoded in parts gives the same audio");
    }

    constexpr std::size_t headerBytes = 7;
    const std::size_t firstFrame = static_cast<std::size_t>((AAC_ADTS[3] & 3) << 11 | AAC_ADTS[4] << 3 | AAC_ADTS[5] >> 5);
    std::vector<std::uint8_t> raw(largeInput);
    std::copy(AAC_ADTS + headerBytes, AAC_ADTS + firstFrame, raw.begin());
    const auto checkRaw = [&](auto decode) {
        AacStream padded(context, 1);
        std::fill(output.begin(), output.end(), std::uint8_t{});
        Require(padded.Run(decode, raw.data(), raw.size(), output.data(), output.size()) == 0, "a raw AAC access unit above 1 MiB decodes");
        Require(padded.au.ui_au_size == raw.size() && padded.pcm.ui_pcm_size == frameBytes, "a raw AAC access unit above 1 MiB gives one frame");
        Require(std::equal(expected.begin(), expected.begin() + frameBytes, output.begin()), "a raw AAC access unit above 1 MiB keeps its audio");
    };
    checkRaw(sceAudiodecDecodeEx);
    checkRaw(sceAudiodecDecode2Ex);
}

int main(int argc, char** argv) {
    const char* libraryPath = argc > 1 ? argv[1] : nullptr;
    if (libraryPath != nullptr) {
        struct ExportEntry {
            const char* name;
        };
        const ExportEntry exports[] = {
            {"sceAudiodecClearContextEx"},
            {"sceAudiodecCreateDecoderEx"},
            {"sceAudiodecDecode2"},
            {"sceAudiodecDecode2Ex"},
            {"sceAudiodecDecode2WithPriority"},
            {"sceAudiodecDecode2WithPriorityEx"},
            {"sceAudiodecDecodeEx"},
            {"sceAudiodecDecodeWithPriority"},
            {"sceAudiodecDecodeWithPriorityEx"},
            {"sceAudiodecDeleteDecoderEx"},
            {"sceAudiodecGetContext"},
            {"sceAudiodecInitialize"},
            {"sceAudiodecRegisterCodec"},
            {"sceAudiodecTerminate"},
        };
#ifdef _WIN32
        void* library = LoadLibraryW(ArgumentPath(argv, 1).c_str());
#else
        void* library = dlopen(libraryPath, RTLD_NOW | RTLD_LOCAL);
#endif
        Require(library != nullptr, "failed to load module library");
        for (const auto& entry : exports) {
            Require(LibraryExportsName(library, entry.name), entry.name);
        }
        Require(!LibraryExportsName(library, "sceAudiodecNotExported"), "absent export resolved");
    }

    alignas(8) unsigned char context[64];
    std::memset(context, 0, sizeof(context));

    Require(sceAudiodecGetContext(nullptr) == ErrorArgument, "GetContext null out");
    std::array<unsigned char, 32> reference{};
    Require(sceAudiodecGetContext(reference.data()) == 0, "module context");
    for (unsigned displacement = 0; displacement < 8; ++displacement) {
        alignas(8) std::array<unsigned char, 48> output;
        output.fill(0xa5);
        auto* snapshot = output.data() + displacement;
        Require(sceAudiodecGetContext(snapshot) == 0 && std::memcmp(reference.data(), snapshot, 32) == 0,
                "stable 32-byte snapshot at every alignment");
        Require(std::all_of(output.data(), snapshot, [](auto b) { return b == 0xa5; }) &&
                std::all_of(snapshot + 32, output.data() + output.size(), [](auto b) { return b == 0xa5; }),
                "copy preserves surrounding bytes");
    }
    std::uint32_t moduleAjmi = 0, moduleAjm = 0;
    Require(sceAudiodecGetAjmContext(reference.data(), &moduleAjmi, &moduleAjm) == 0 &&
            moduleAjmi && moduleAjm && moduleAjmi != moduleAjm, "module service ids");
    PthreadRwlock moduleLock = nullptr;
    std::memcpy(&moduleLock, reference.data() + 12, sizeof(moduleLock));
    Require(moduleLock && scePthreadRwlockTryrdlock(&moduleLock) == 0 && scePthreadRwlockUnlock(&moduleLock) == 0,
            "module lock lies at firmware offset");
    Require(std::all_of(reference.begin() + 20, reference.end(), [](auto b) { return b == 0; }),
            "module flags and trailing bytes");
    CheckDecoderRelease(reference.data(), moduleAjmi, moduleAjm);

    Require(sceAudiodecInitialize(nullptr) == ErrorArgument, "Initialize null context");
    alignas(8) unsigned char fresh[64];
    std::memset(fresh, 0xa5, sizeof(fresh));
    Require(sceAudiodecInitialize(fresh) == 0, "Initialize caller context");
    std::uint32_t freshAjmi = 0, freshAjm = 0;
    Require(sceAudiodecGetAjmContext(fresh, &freshAjmi, &freshAjm) == 0 && freshAjmi && freshAjm &&
            freshAjmi != freshAjm && freshAjmi != moduleAjmi && freshAjm != moduleAjm, "Initialize opens both services");
    auto* freshLock = reinterpret_cast<unsigned char*>((reinterpret_cast<std::uintptr_t>(fresh) + 0xFu) & ~static_cast<std::uintptr_t>(7u));
    PthreadRwlock freshRwlock = nullptr;
    std::memcpy(&freshRwlock, freshLock, sizeof(freshRwlock));
    Require(freshRwlock && scePthreadRwlockTryrdlock(&freshRwlock) == 0 && scePthreadRwlockUnlock(&freshRwlock) == 0,
            "Initialize creates the lock");
    Require(std::all_of(freshLock + 8, freshLock + 16, [](auto b) { return b == 0; }), "Initialize clears both codec flags");
    Require(std::all_of(freshLock + 16, fresh + sizeof(fresh), [](auto b) { return b == 0xa5; }), "Initialize writes nothing past the flags");
    Require(sceAudiodecTerminate(fresh) == 0, "release the caller context");
    const auto initializeFaults = [](void* value) {
        try {
            sceAudiodecInitialize(value);
        } catch (const std::runtime_error& error) {
            const char* message = error.what();
            constexpr const char* name = "sceAudiodecInitialize";
            return std::strncmp(message, name, std::strlen(name)) == 0 && std::strstr(message, "faults on") != nullptr;
        }
        return false;
    };
    Require(initializeFaults(reinterpret_cast<void*>(0x10)), "Initialize unwritable context faults");
    Require(initializeFaults(reinterpret_cast<void*>(UINTPTR_MAX - 0xFu)), "Initialize wrapping context faults");

    bool termNullCaught = false;
    try {
        static_cast<void>(sceAudiodecTerminate(nullptr));
    } catch (const std::runtime_error&) {
        termNullCaught = true;
    }
    Require(!termNullCaught, "Terminate null context returns before service");

    Require(sceAudiodecRegisterCodec(nullptr, 1) == ErrorArgument, "RegisterCodec null context");
    for (std::uint32_t invalidType : {0u, 5u, 7u, 8u, 9u, 13u, 100u}) {
        Require(sceAudiodecRegisterCodec(context, invalidType) == ErrorInvalidType, "RegisterCodec invalid type");
    }

    auto* lock = reinterpret_cast<unsigned char*>((reinterpret_cast<std::uintptr_t>(context) + 0xFu) & ~static_cast<std::uintptr_t>(7u));
    std::uint32_t flagVal = 1;
    std::memcpy(lock + 8, &flagVal, sizeof(flagVal));
    Require(sceAudiodecRegisterCodec(context, 11) == ErrorAlreadyRegistered, "RegisterCodec 11 self flag");
    std::memset(lock, 0, 16);
    std::memcpy(lock + 0xC, &flagVal, sizeof(flagVal));
    Require(sceAudiodecRegisterCodec(context, 11) == 0, "RegisterCodec 11 other flag");
    std::memcpy(&flagVal, lock + 8, sizeof(flagVal));
    Require(flagVal == 1, "RegisterCodec 11 flag written");

    std::memset(lock, 0, 16);
    flagVal = 1;
    std::memcpy(lock + 0xC, &flagVal, sizeof(flagVal));
    Require(sceAudiodecRegisterCodec(context, 12) == ErrorAlreadyRegistered, "RegisterCodec 12 self flag");
    std::memset(lock, 0, 16);
    std::memcpy(lock + 8, &flagVal, sizeof(flagVal));
    Require(sceAudiodecRegisterCodec(context, 12) == 0, "RegisterCodec 12 other flag");
    std::memcpy(&flagVal, lock + 0xC, sizeof(flagVal));
    Require(flagVal == 1, "RegisterCodec 12 flag written");

    AudiodecCtrl ctrl{};
    std::uint32_t paramBuffer[8]{};
    std::uint32_t bsiInfoBuffer[16]{};
    AudiodecAuInfo auInfo{};
    AudiodecPcmItem pcmItem{};
    unsigned char auData[64]{};
    unsigned char pcmData[64]{};

    Require(sceAudiodecCreateDecoderEx(nullptr, &ctrl, 1) == ErrorArgument, "CreateDecoderEx null context");
    Require(sceAudiodecCreateDecoderEx(context, nullptr, 1) == ErrorInvalidCtrlPointer, "CreateDecoderEx null ctrl");
    errno = 71;
    Require(sceAudiodecCreateDecoderEx(context, reinterpret_cast<AudiodecCtrl*>(0x10), 1) == ErrorInvalidCtrlPointer && errno == 71, "CreateDecoderEx unreadable ctrl");
    Require(sceAudiodecCreateDecoderEx(context, &ctrl, 1) == ErrorInvalidParamPointer, "CreateDecoderEx null param");
    ctrl.pParam = reinterpret_cast<void*>(0x10);
    ctrl.pBsiInfo = bsiInfoBuffer;
    errno = 71;
    Require(sceAudiodecCreateDecoderEx(context, &ctrl, 1) == ErrorInvalidParamPointer && errno == 71, "CreateDecoderEx unreadable param");
    ctrl.pParam = paramBuffer;
    ctrl.pBsiInfo = nullptr;
    Require(sceAudiodecCreateDecoderEx(context, &ctrl, 1) == ErrorInvalidBsiInfoPointer, "CreateDecoderEx null bsi");
    ctrl.pBsiInfo = reinterpret_cast<void*>(0x10);
    paramBuffer[0] = 0xC;
    errno = 71;
    Require(sceAudiodecCreateDecoderEx(context, &ctrl, 1) == ErrorInvalidBsiInfoPointer && errno == 71, "CreateDecoderEx unreadable bsi");
    ctrl.pBsiInfo = bsiInfoBuffer;
    for (std::uint32_t invalidType : {0u, 5u, 7u, 8u, 9u, 13u, 20u}) {
        Require(sceAudiodecCreateDecoderEx(context, &ctrl, invalidType) == ErrorInvalidType, "CreateDecoderEx invalid type");
    }
    paramBuffer[0] = 8;
    bsiInfoBuffer[0] = 0x24;
    Require(sceAudiodecCreateDecoderEx(context, &ctrl, 1) == ErrorInvalidParamSize, "CreateDecoderEx bad param size");
    paramBuffer[0] = 0xC;
    bsiInfoBuffer[0] = 16;
    Require(sceAudiodecCreateDecoderEx(context, &ctrl, 1) == ErrorInvalidBsiInfoSize, "CreateDecoderEx bad bsi size");

    Require(sceAudiodecDeleteDecoderEx(nullptr, 1) == ErrorArgument, "DeleteDecoderEx null context");
    Require(sceAudiodecClearContextEx(nullptr, 1) == ErrorArgument, "ClearContextEx null context");

    auto testDecodeChecks = [&](auto decodeFn, auto isExTag, auto hasPriorityTag) {
        constexpr bool isEx = decltype(isExTag)::value;
        constexpr bool hasPriority = decltype(hasPriorityTag)::value;

        AudiodecCtrl c{};
        std::uint32_t pBuf[8]{};
        std::uint32_t bBuf[16]{};
        AudiodecAuInfo au{};
        AudiodecPcmItem pcm{};
        unsigned char aData[32]{};
        unsigned char pData[32]{};

        auto call = [&](AudiodecCtrl* targetCtrl, std::int32_t priority = 40) {
            if constexpr (isEx && hasPriority) {
                return decodeFn(context, 1u, targetCtrl, priority);
            } else if constexpr (isEx && !hasPriority) {
                return decodeFn(context, 1u, targetCtrl);
            } else if constexpr (!isEx && hasPriority) {
                return decodeFn(1u, targetCtrl, priority);
            } else {
                return decodeFn(1u, targetCtrl);
            }
        };

        if constexpr (isEx) {
            if constexpr (hasPriority) {
                Require(decodeFn(nullptr, 1u, &c, 40) == ErrorArgument, "Decode null context");
            } else {
                Require(decodeFn(nullptr, 1u, &c) == ErrorArgument, "Decode null context");
            }
        }
        Require(call(nullptr) == ErrorInvalidCtrlPointer, "Decode null ctrl");
        Require(call(&c) == ErrorInvalidParamPointer, "Decode null pParam");
        c.pParam = pBuf;
        Require(call(&c) == ErrorInvalidBsiInfoPointer, "Decode null pBsiInfo");
        c.pBsiInfo = bBuf;
        Require(call(&c) == ErrorInvalidAuInfoPointer, "Decode null pAuInfo");
        c.pAuInfo = &au;
        Require(call(&c) == ErrorInvalidAuPointer, "Decode null p_au_addr");
        au.p_au_addr = aData;
        Require(call(&c) == ErrorInvalidPcmItemPointer, "Decode null pPcmItem");
        c.pPcmItem = &pcm;
        Require(call(&c) == ErrorInvalidPcmPointer, "Decode null p_pcm_addr");
        pcm.p_pcm_addr = pData;

        au.ui_au_size = 0;
        pcm.ui_pcm_size = 100;
        Require(call(&c) == ErrorInvalidAuSize, "Decode zero au size");
        au.ui_au_size = 0xFFFFFFFFu;
        Require(call(&c) == ErrorInvalidAuSize, "Decode max au size");
        au.ui_au_size = 100;

        pcm.ui_pcm_size = 0;
        Require(call(&c) == ErrorInvalidPcmSize, "Decode zero pcm size");
        pcm.ui_pcm_size = 0xFFFFFFFFu;
        Require(call(&c) == ErrorInvalidPcmSize, "Decode max pcm size");
        pcm.ui_pcm_size = 100;

        au.ui_size = 0x10;
        pcm.ui_size = 0x18;
        Require(call(&c) == ErrorInvalidAuInfoSize, "Decode bad au ui_size");
        au.ui_size = 0x18;

        pcm.ui_size = 0x14;
        Require(call(&c) == ErrorInvalidPcmItemSize, "Decode bad pcm ui_size");
        pcm.ui_size = 0x18;

        if constexpr (hasPriority) {
            Require(call(&c, 19) == ErrorInvalidPriority, "Decode priority 19");
            Require(call(&c, 101) == ErrorInvalidPriority, "Decode priority 101");
            Require(call(&c, -1) == ErrorInvalidPriority, "Decode priority -1");
        }

        Require(call(&c) == ErrorInvalidHandle, "Decode unknown handle returns INVALID_HANDLE");
    };

    testDecodeChecks(sceAudiodecDecode2, std::false_type{}, std::false_type{});
    testDecodeChecks(sceAudiodecDecode2Ex, std::true_type{}, std::false_type{});
    testDecodeChecks(sceAudiodecDecode2WithPriority, std::false_type{}, std::true_type{});
    testDecodeChecks(sceAudiodecDecode2WithPriorityEx, std::true_type{}, std::true_type{});
    testDecodeChecks(sceAudiodecDecodeEx, std::true_type{}, std::false_type{});
    testDecodeChecks(sceAudiodecDecodeWithPriority, std::false_type{}, std::true_type{});
    testDecodeChecks(sceAudiodecDecodeWithPriorityEx, std::true_type{}, std::true_type{});

    Require(sceAudiodecClearContextEx(context, 1) == ErrorInvalidHandle, "ClearContextEx unknown handle");

    std::uint32_t noServices[2]{};
    Require(sceAudiodecDeleteDecoderEx(noServices, 1) == static_cast<int>(0x80930002u), "propagate invalid service context");

    bool unverifiedCreateCaught = false;
    try {
        sceAudiodecCreateDecoderEx(context, &ctrl, 4);
    } catch (const std::runtime_error&) {
        unverifiedCreateCaught = true;
    }
    Require(unverifiedCreateCaught, "CreateDecoderEx throws on unverified codec type");

    alignas(8) unsigned char liveCtx[64]{};
    Require(sceAudiodecInitialize(liveCtx) == 0, "Initialize live context");
    Require(sceAudiodecRegisterCodec(liveCtx, 3) == 0, "Register M4AAC");

    AudiodecParamM4aac aacParam{};
    aacParam.ui_size = sizeof(aacParam);
    aacParam.i_bw_pcm = 1;
    aacParam.ui_config_number = 0;
    aacParam.ui_sampling_freq_index = 3;
    aacParam.ui_max_channels = 2;
    aacParam.ui_enable_heaac = 0;
    AudiodecM4aacInfo aacInfo{};
    aacInfo.ui_size = sizeof(aacInfo);
    AudiodecCtrl aacCtrl{};
    aacCtrl.pParam = &aacParam;
    aacCtrl.pBsiInfo = &aacInfo;

    int handle = sceAudiodecCreateDecoderEx(liveCtx, &aacCtrl, 3);
    Require(handle > 0, "CreateDecoderEx M4AAC succeeds");

    std::vector<std::int16_t> pcmOut(16384, 0);
    AudiodecAuInfo au{};
    au.ui_size = sizeof(au);
    au.p_au_addr = const_cast<std::uint8_t*>(AAC_ADTS);
    au.ui_au_size = sizeof(AAC_ADTS);
    AudiodecPcmItem pcm{};
    pcm.ui_size = sizeof(pcm);
    pcm.p_pcm_addr = pcmOut.data();
    pcm.ui_pcm_size = static_cast<std::uint32_t>(pcmOut.size() * sizeof(std::int16_t));
    aacCtrl.pAuInfo = &au;
    aacCtrl.pPcmItem = &pcm;

    Require(sceAudiodecDeleteDecoderEx(reference.data(), static_cast<std::uint32_t>(handle)) == ErrorInvalidHandle,
            "DeleteDecoderEx preserves a native decoder owned by another context");
    au.p_au_addr = reinterpret_cast<void*>(0x10);
    errno = 71;
    Require(sceAudiodecDecode2Ex(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl) == ErrorInvalidAuPointer && errno == 71,
            "Decode2Ex rejects unreadable AU input and preserves errno");
    au.p_au_addr = const_cast<std::uint8_t*>(AAC_ADTS);
    au.ui_au_size = sizeof(AAC_ADTS);
    CheckLargeInput(liveCtx);

    Require(sceAudiodecDecodeEx(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl) == 0, "DecodeEx M4AAC succeeds");
    Require(au.ui_au_size > 0 && pcm.ui_pcm_size > 0, "DecodeEx consumes input and produces PCM");

    au.p_au_addr = const_cast<std::uint8_t*>(AAC_ADTS) + au.ui_au_size;
    au.ui_au_size = static_cast<std::uint32_t>(sizeof(AAC_ADTS) - au.ui_au_size);
    pcm.ui_pcm_size = static_cast<std::uint32_t>(pcmOut.size() * sizeof(std::int16_t));
    Require(sceAudiodecDecodeWithPriorityEx(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl, 50) == 0, "DecodeWithPriorityEx succeeds");
    Require(pcm.ui_pcm_size > 0 && HasNonZeroPcm(pcmOut, pcm.ui_pcm_size), "DecodeWithPriorityEx produces non-zero PCM");

    Require(sceAudiodecClearContextEx(liveCtx, static_cast<std::uint32_t>(handle)) == 0, "ClearContextEx succeeds");
    au.p_au_addr = const_cast<std::uint8_t*>(AAC_ADTS);
    au.ui_au_size = sizeof(AAC_ADTS);
    pcm.ui_pcm_size = static_cast<std::uint32_t>(pcmOut.size() * sizeof(std::int16_t));
    Require(sceAudiodecDecode2WithPriorityEx(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl, 60) == 0, "Decode2WithPriorityEx succeeds");
    Require(au.ui_au_size == sizeof(AAC_ADTS) && pcm.ui_pcm_size >= 4096 * 2, "Decode2WithPriorityEx decodes multiple frames");

    auto recreateDecoder = [&] {
        Require(sceAudiodecDeleteDecoderEx(liveCtx, static_cast<std::uint32_t>(handle)) == 0, "delete AAC decoder before comparison");
        handle = sceAudiodecCreateDecoderEx(liveCtx, &aacCtrl, 3);
        Require(handle > 0, "create fresh AAC decoder for comparison");
        au.p_au_addr = const_cast<std::uint8_t*>(AAC_ADTS);
        au.ui_au_size = sizeof(AAC_ADTS);
        pcm.ui_pcm_size = static_cast<std::uint32_t>(pcmOut.size() * sizeof(std::int16_t));
    };
    recreateDecoder();
    Require(sceAudiodecDecode2Ex(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl) == 0, "decode AAC reference in one call");
    const auto expectedBytes = pcm.ui_pcm_size;
    const auto expectedPcm = pcmOut;
    recreateDecoder();
    std::vector<std::int16_t> recoveredPcm(pcmOut.size(), -1);
    pcm.p_pcm_addr = reinterpret_cast<void*>(std::uintptr_t{1});
    Require(sceAudiodecDecode2Ex(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl) == ErrorInvalidPcmPointer,
            "Decode2Ex rejects an unwritable PCM buffer");
    Require(au.ui_au_size == sizeof(AAC_ADTS), "unwritable output does not report consumed input");
    pcm.p_pcm_addr = recoveredPcm.data();
    Require(sceAudiodecDecode2Ex(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl) == 0,
            "Decode2Ex retries the same input after replacing an unwritable output");
    Require(pcm.ui_pcm_size == expectedBytes && std::memcmp(recoveredPcm.data(), expectedPcm.data(), expectedBytes) == 0,
            "retry after an unwritable output preserves the decoded audio");

    recreateDecoder();
    std::vector<std::int16_t> retryPcm(pcmOut.size(), -1);
    pcm.p_pcm_addr = retryPcm.data();
    au.ui_au_size = sizeof(AAC_ADTS);
    pcm.ui_pcm_size = 6144;
    Require(sceAudiodecDecode2Ex(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl) == 0,
            "Decode2Ex succeeds with capacity for only the first AAC frame");
    const auto firstAuBytes = au.ui_au_size;
    const auto firstPcmBytes = pcm.ui_pcm_size;
    Require(firstAuBytes > 0 && firstAuBytes < sizeof(AAC_ADTS) && firstPcmBytes == 4096,
            "Decode2Ex reports only the first frame consumed and produced");
    au.p_au_addr = const_cast<std::uint8_t*>(AAC_ADTS) + firstAuBytes;
    au.ui_au_size = sizeof(AAC_ADTS) - firstAuBytes;
    pcm.p_pcm_addr = retryPcm.data() + firstPcmBytes / sizeof(std::int16_t);
    pcm.ui_pcm_size = static_cast<std::uint32_t>(pcmOut.size() * sizeof(std::int16_t)) - firstPcmBytes;
    Require(sceAudiodecDecode2Ex(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl) == 0,
            "Decode2Ex retries the remaining AAC input");
    Require(firstAuBytes + au.ui_au_size == sizeof(AAC_ADTS) && firstPcmBytes + pcm.ui_pcm_size == expectedBytes,
            "retry reports the same totals as a single Decode2Ex call");
    Require(std::memcmp(retryPcm.data(), expectedPcm.data(), expectedBytes) == 0,
            "the capacity-limited retry produces identical AAC samples");
    pcm.p_pcm_addr = pcmOut.data();

    recreateDecoder();
    pcm.ui_pcm_size = 6144;
    Require(sceAudiodecDecode2Ex(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl) == 0 && au.ui_au_size == firstAuBytes,
            "Decode2Ex leaves the second AAC frame pending");
    au.ui_au_size = sizeof(AAC_ADTS);
    pcm.ui_pcm_size = static_cast<std::uint32_t>(pcmOut.size() * sizeof(std::int16_t));
    Require(sceAudiodecDecode2Ex(liveCtx, static_cast<std::uint32_t>(handle), &aacCtrl) == 0,
            "Decode2Ex decodes a restarted stream while a frame is pending");
    Require(au.ui_au_size == sizeof(AAC_ADTS) && pcm.ui_pcm_size == expectedBytes,
            "the restarted stream is consumed and produced in full");

    Require(sceAudiodecDeleteDecoderEx(liveCtx, static_cast<std::uint32_t>(handle)) == 0, "DeleteDecoderEx succeeds");
    Require(sceAudiodecDeleteDecoderEx(liveCtx, static_cast<std::uint32_t>(handle)) == ErrorInvalidHandle, "Double DeleteDecoderEx fails");
    Require(sceAudiodecUnregisterCodec(liveCtx, 3) == 0, "Unregister M4AAC");

    Require(sceAudiodecRegisterCodec(liveCtx, 2) == 0, "Register MP3");
    AudiodecParamMp3 mp3Param{sizeof(mp3Param), 1};
    AudiodecMp3Info mp3Info{};
    mp3Info.ui_size = sizeof(mp3Info);
    AudiodecCtrl mp3Ctrl{&mp3Param, &mp3Info, &au, &pcm};
    const int mp3Handle = sceAudiodecCreateDecoderEx(liveCtx, &mp3Ctrl, 2);
    Require(mp3Handle >= 0, "CreateDecoderEx MP3 succeeds");
    constexpr std::uint32_t mp3FrameBytes = 96;
    std::array<std::uint8_t, mp3FrameBytes + 1> mp3Frame{0xFF, 0xFB, 0x14, 0xC4};
    mp3Frame.back() = 0xFF;
    au.p_au_addr = mp3Frame.data();
    au.ui_au_size = static_cast<std::uint32_t>(mp3Frame.size());
    pcm.ui_pcm_size = static_cast<std::uint32_t>(pcmOut.size() * sizeof(std::int16_t));
    Require(sceAudiodecDecode2Ex(liveCtx, static_cast<std::uint32_t>(mp3Handle), &mp3Ctrl) == 0,
            "Decode2Ex accepts a valid MP3 frame followed by an incomplete header");
    Require(au.ui_au_size == mp3FrameBytes && pcm.ui_pcm_size == 1152 * sizeof(std::int16_t),
            "Decode2Ex consumes only the complete MP3 frame and returns its PCM");
    Require(mp3Info.ui_header == 0xFFFB14C4u && mp3Info.uc_mode == 3,
            "Decode2Ex preserves metadata from the complete MP3 frame");

    std::uint32_t liveAjmContext = 0;
    Require(sceAudiodecGetAjmContext(liveCtx, nullptr, &liveAjmContext) == 0, "Get live AJM context");
    alignas(8) unsigned char savedContext[sizeof(liveCtx)];
    std::memcpy(savedContext, liveCtx, sizeof(savedContext));
    Require(sceAudiodecTerminate(liveCtx) == 0, "Terminate live context");
    Require(sceAjmInstanceDestroy(liveAjmContext, static_cast<std::uint32_t>(mp3Handle)) == static_cast<int>(0x80930003u),
            "Terminate releases the live decoder's AJM instance");
    Require(sceAudiodecCreateDecoderEx(savedContext, &mp3Ctrl, 2) == static_cast<int>(0x80930002u),
            "CreateDecoderEx rejects a copy of the terminated context");
    Require(sceAudiodecTerminate(savedContext) == 0, "Repeated termination leaves the context retired");

    Require(sceAudiodecRegisterCodec(reference.data(), 3) == 0, "Register M4AAC on module context");
    const int modHandle = sceAudiodecCreateDecoderEx(reference.data(), &aacCtrl, 3);
    Require(modHandle > 0, "CreateDecoderEx on module context");
    au.p_au_addr = const_cast<std::uint8_t*>(AAC_ADTS);
    au.ui_au_size = sizeof(AAC_ADTS);
    pcm.ui_pcm_size = static_cast<std::uint32_t>(pcmOut.size() * sizeof(std::int16_t));
    Require(sceAudiodecDecode2(static_cast<std::uint32_t>(modHandle), &aacCtrl) == 0, "Decode2 on module context succeeds");
    Require(pcm.ui_pcm_size > 0 && HasNonZeroPcm(pcmOut, pcm.ui_pcm_size), "Decode2 produces non-zero PCM");
    Require(sceAudiodecDeleteDecoderEx(reference.data(), static_cast<std::uint32_t>(modHandle)) == 0, "DeleteDecoderEx module context");
    Require(sceAudiodecUnregisterCodec(reference.data(), 3) == 0, "Unregister M4AAC on module context");

    std::memset(lock, 0, 16);
    Require(sceAudiodecRegisterCodec(reference.data(), 1) == 0, "RegisterCodec succeeds");
    Require(sceAudiodecUnregisterCodec(reference.data(), 1) == 0, "UnregisterCodec succeeds");

    CheckHostWriteGuards(reference);

    std::puts("libSceAudiodec.native tests passed");
    return 0;
}
