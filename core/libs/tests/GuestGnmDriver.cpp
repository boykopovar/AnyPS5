#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceGnmDriver/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int InvalidArgument = static_cast<int>(0x80d11000u);
constexpr std::uint32_t Filler = 0x80000000u;

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("GnmDriver: " + what);
}

constexpr std::uint32_t Header(std::uint32_t opcode, std::uint32_t bodyWords) {
    return 0xc0000000u | ((bodyWords - 1) << 16) | (opcode << 8);
}

bool WholePackets(const std::uint32_t* words, std::size_t count) {
    std::size_t at = 0;
    while (at < count) {
        if ((words[at] >> 30) != 3) return false;
        at += ((words[at] >> 16) & 0x3fffu) + 2;
    }
    return at == count;
}

template <typename TFunction>
bool ThrowsRuntimeError(TFunction function) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

using ColorMarkerWriter = int (APS5_VABI*)(std::uint32_t*, std::uint32_t, const char*, std::uint32_t);

void TestColorMarker(ColorMarkerWriter write, std::uint32_t kind, const std::string& name) {
    struct Case {
        std::string text;
        std::uint32_t size;
    };
    const std::array<Case, 11> cases{{{"", 9}, {"a", 9}, {"ab", 9}, {"abc", 9}, {"abcd", 10}, {"abcdefg", 10}, {"abcdefgh", 13}, {"abcdefghijk", 13},
        {"abcdefghijkl", 14}, {std::string(15, 'x'), 14}, {std::string(40, 'y'), 29}}};
    constexpr std::uint32_t color = 0x11223344u;
    std::array<std::uint32_t, 32> words{};
    words.fill(0xdeadbeefu);
    const auto unchanged = words;
    check(write(nullptr, 9, "ab", color) == -1, "a " + name + " marker without a buffer was accepted");
    check(write(words.data(), 9, nullptr, color) == -1 && words == unchanged, "a " + name + " marker without text was accepted");
    for (const auto& [text, size] : cases) {
        const auto what = " " + name + " marker of " + std::to_string(text.size()) + " characters";
        words = unchanged;
        for (const auto wrong : {0u, 2u, size - 1, size + 1, 0xffffffffu})
            check(write(words.data(), wrong, text.c_str(), color) == -1 && words == unchanged, "the wrong size was accepted for a" + what);
        auto expected = unchanged;
        expected[0] = Header(0x10, size - 1);
        expected[1] = kind;
        std::memset(&expected[2], 0, (size - 2) * sizeof(std::uint32_t));
        auto* payload = reinterpret_cast<char*>(&expected[2]);
        std::memcpy(payload, text.c_str(), text.size() + 1);
        std::memcpy(payload + text.size() + 1, &color, sizeof(color));
        check(write(words.data(), size, text.c_str(), color) == 0, "nothing was written for a" + what);
        check(words == expected && WholePackets(words.data(), size), "the packet is wrong for a" + what);
    }
}

class GuardedPage {
public:
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        DWORD previous = 0;
        check(base && VirtualProtect(base + size, size, PAGE_NOACCESS, &previous), "cannot map a guarded page");
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* const mapped = mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        check(mapped != MAP_FAILED, "cannot map a guarded page");
        base = static_cast<std::uint8_t*>(mapped);
        check(mprotect(base + size, size, PROT_NONE) == 0, "cannot guard a page");
#endif
    }
    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size * 2);
#endif
    }
    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;
    std::uint8_t* End() const { return base + size; }
    void MakeReadOnly() const {
#ifdef _WIN32
        DWORD previous = 0;
        check(VirtualProtect(base, size, PAGE_READONLY, &previous) != 0, "cannot make a page read-only");
#else
        check(mprotect(base, size, PROT_READ) == 0, "cannot make a page read-only");
#endif
    }

private:
    std::uint8_t* base = nullptr;
    std::size_t size = 0;
};

template <typename TWrite>
void TestMarkerMemory(TWrite write, std::size_t colorBytes, const std::string& name) {
    const auto sizeOf = [colorBytes](std::size_t length) {
        const auto bytes = length + colorBytes;
        return static_cast<std::uint32_t>(((bytes + 8) >> 2) + ((bytes + 12) >> 3) * 2 + 2);
    };
    const GuardedPage page;
    std::vector<std::uint32_t> words(1024, 0xdeadbeefu);
    const auto unchanged = words;
    const auto* const unmapped = reinterpret_cast<const char*>(0x10);
    check(write(words.data(), sizeOf(2), unmapped) == -1 && words == unchanged, "an unmapped text was accepted for a " + name + " marker");
    check(write(words.data(), sizeOf(2), reinterpret_cast<const char*>(page.End())) == -1 && words == unchanged, "an unreadable text was accepted for a " + name + " marker");
    for (const std::size_t length : {0u, 2u, 255u, 256u, 300u, 1000u}) {
        const auto what = " " + name + " marker of " + std::to_string(length) + " characters";
        const std::string text(length, 'x');
        auto* const last = reinterpret_cast<char*>(page.End()) - length - 1;
        std::memcpy(last, text.c_str(), length + 1);
        const auto size = sizeOf(length);
        auto expected = unchanged;
        check(write(expected.data(), size, text.c_str()) == 0, "nothing was written for a" + what);
        words = unchanged;
        check(write(words.data(), size, last) == 0 && words == expected, "the packet is wrong for a page-end" + what);

        auto* const before = reinterpret_cast<std::uint32_t*>(page.End()) - size;
        std::memset(before, 0, size * sizeof(std::uint32_t));
        check(write(before, size, text.c_str()) == 0 && std::memcmp(before, expected.data(), size * sizeof(std::uint32_t)) == 0, "the packet is wrong in a page-end buffer for a" + what);
        const std::vector<std::uint32_t> kept(before + 1, before + size);
        check(write(before + 1, size, text.c_str()) == -1, "a buffer one dword short was accepted for a" + what);
        check(std::equal(kept.begin(), kept.end(), before + 1), "the writable part of a buffer one dword short changed for a" + what);

        std::memset(page.End() - length - 1, 'x', length + 1);
        words = unchanged;
        check(write(words.data(), size, last) == -1 && words == unchanged, "a text without an end was accepted for a" + what);
    }
    check(write(reinterpret_cast<std::uint32_t*>(0x10), sizeOf(2), "ab") == -1, "an unmapped buffer was accepted for a " + name + " marker");
    page.MakeReadOnly();
    check(write(reinterpret_cast<std::uint32_t*>(page.End()) - 64, sizeOf(2), "ab") == -1, "a read-only buffer was accepted for a " + name + " marker");
}

template <typename TWrite>
void TestMarkerLimit(TWrite write, std::uint32_t kind, std::size_t colorBytes, const std::string& name, const char* exportName) {
    struct Case {
        std::size_t payload;
        std::uint32_t size;
        bool fits;
    };
    constexpr std::array<Case, 9> cases{{{32748, 16381, true}, {32752, 16382, true}, {32755, 16382, true}, {32756, 16385, true}, {32759, 16385, true},
        {32760, 16386, false}, {32763, 16386, false}, {32764, 16389, false}, {65536, 32774, false}}};
    std::vector<std::uint32_t> words(32776, 0xdeadbeefu);
    const auto unchanged = words;
    for (const auto& [payload, size, fits] : cases) {
        const std::string text(payload - colorBytes, 'x');
        const auto what = " " + name + " marker of " + std::to_string(text.size()) + " characters";
        std::fill(words.begin(), words.end(), 0xdeadbeefu);
        check(write(words.data(), size - 1, text.c_str()) == -1 && write(words.data(), size + 1, text.c_str()) == -1 && words == unchanged,
            "the wrong size was accepted for a" + what);
        if (!fits) {
            bool refused = false;
            try {
                write(words.data(), size, text.c_str());
            } catch (const std::runtime_error& error) {
                refused = std::string(error.what()).find(exportName) != std::string::npos;
            }
            check(refused, "the refusal of a" + what + " does not name " + exportName);
            check(words == unchanged, "a refused packet was written for a" + what);
            continue;
        }
        check(write(words.data(), size, text.c_str()) == 0, "nothing was written for a" + what);
        check(words[0] == Header(0x10, size - 1) && words[1] == kind && words[size - 1] == 0 && words[size] == 0xdeadbeefu
            && std::memcmp(&words[2], text.c_str(), text.size() + 1) == 0, "the packet is wrong for a" + what);
        check(WholePackets(words.data(), size), "the packet is not whole for a" + what);
    }
}

void TestWriters() {
    check(sceGnmGetOffChipTessellationBufferSize_nid_disambig1() == 0x800000, "the off-chip tessellation buffer size is not 8 MiB");
    check(!sceGnmDriverTraceInProgress_nid_disambig1(), "a retail driver trace was reported in progress");
    std::array<std::uint32_t, 0x100> words{};
    words.fill(0xdeadbeefu);
    check(sceGnmDrawInitDefaultHardwareState175(words.data(), 0xff) == 0 && words[0] == 0xdeadbeefu, "the draw default state wrote into a short buffer");
    check(sceGnmDrawInitDefaultHardwareState175(words.data(), 0x100) == 0x100, "the draw default state is not 256 dwords");
    check(words[0] == Header(0x28, 2) && words[1] == 0x80000000u && words[2] == 0x80000000u && words[3] == Header(0x12, 1) && words[5] == Header(0x58, 6), "the draw default state does not start with CONTEXT_CONTROL, CLEAR_STATE and ACQUIRE_MEM");
    check(WholePackets(words.data(), words.size()), "the draw default state is not whole PM4 packets");

    std::array<std::uint32_t, 0x101> baseWords{};
    baseWords.fill(0xdeadbeefu);
    check(sceGnmDrawInitDefaultHardwareState_nid_disambig1(baseWords.data(), 0xff) == 0, "the base draw default state accepted a short buffer");
    for (const auto word : baseWords) check(word == 0xdeadbeefu, "the base draw default state wrote into a short buffer");
    check(sceGnmDrawInitDefaultHardwareState_nid_disambig1(baseWords.data(), 0x101) == 0x100, "the base draw default state is not 256 dwords");
    check(baseWords[0x100] == 0xdeadbeefu, "the base draw default state wrote after 256 dwords");
    check(baseWords[0] == Header(0x28, 2) && baseWords[1] == 0x80000000u && baseWords[2] == 0x80000000u && baseWords[3] == Header(0x12, 1) && baseWords[5] == Header(0x58, 6), "the base draw default state has the wrong opening packets");
    check(WholePackets(baseWords.data(), 0x100), "the base draw default state is not whole PM4 packets");
    std::size_t modeIndex = 0x100;
    for (std::size_t at = 0; at < 0x100; at += ((baseWords[at] >> 16) & 0x3fffu) + 2) {
        if (baseWords[at] == Header(0x69, 2) && baseWords[at + 1] == 0x293) {
            check(modeIndex == 0x100, "the base draw default state writes the mode twice");
            modeIndex = at + 2;
        }
    }
    check(modeIndex < 0x100 && baseWords[modeIndex] == 0x6000000 && words[modeIndex] == 0x6020000, "the draw modes do not write their expected SC_MODE_CNTL_1 values");
    for (std::size_t i = 0; i < 0x100; ++i) check(i == modeIndex || baseWords[i] == words[i], "the base and 175 draw states differ outside SC_MODE_CNTL_1");

    words.fill(0xdeadbeefu);
    check(sceGnmDispatchInitDefaultHardwareState(words.data(), 0x100) == 0x100, "the dispatch default state is not 256 dwords");
    check(words[0] == (Header(0x76, 2) | 2u) && words[1] == 0x216 && words[2] == 0xffffffffu, "the dispatch default state does not start with a compute SET_SH_REG");
    check(WholePackets(words.data(), words.size()), "the dispatch default state is not whole PM4 packets");

    const std::uint32_t regs[7] = {0x1000, 0, 0x11, 0x22, 64, 1, 1};
    const std::uint32_t highAddress[7] = {0x1000, 1, 0x11, 0x22, 64, 1, 1};
    words.fill(0);
    check(sceGnmSetCsShader(words.data(), 0x18, regs) == -1, "a compute shader was written into 24 dwords");
    check(sceGnmSetCsShader(words.data(), 0x19, highAddress) == -1, "a compute shader with a nonzero high address word was accepted");
    check(sceGnmSetCsShader(words.data(), 0x19, regs) == 0, "the compute shader was not written");
    const std::uint32_t shader[] = {Header(0x76, 3), 0x20c, 0x1000, 0, Header(0x76, 3), 0x212, 0x11, 0x22, Header(0x76, 4), 0x207, 64, 1, 1, Header(0x10, 11)};
    check(std::memcmp(words.data(), shader, sizeof(shader)) == 0 && WholePackets(words.data(), 0x19), "the compute shader packets are wrong");

    words.fill(0xdeadbeefu);
    check(sceGnmInsertPushMarker(words.data(), 5, "ab") == -1, "a push marker was written into the wrong size");
    check(sceGnmInsertPushMarker(words.data(), 6, "ab") == 0, "the push marker was not written");
    check(words[0] == Header(0x10, 5) && words[1] == 0x68750001u && std::memcmp(&words[2], "ab", 3) == 0 && WholePackets(words.data(), 6), "the push marker packet is wrong");
    check(sceGnmInsertPopMarker(words.data(), 5) == -1, "a pop marker was written into 5 dwords");
    check(sceGnmInsertPopMarker(words.data(), 6) == 0 && words[0] == Header(0x10, 5) && words[1] == 0x68750002u && WholePackets(words.data(), 6), "the pop marker packet is wrong");

    words.fill(0xdeadbeefu);
    auto unchanged = words;
    check(sceGnmInsertSetMarker(words.data(), 6, nullptr) == -1 && sceGnmInsertSetMarker(nullptr, 6, "ab") == -1, "a set marker without a buffer or text was accepted");
    check(sceGnmInsertSetMarker(words.data(), 5, "ab") == -1 && sceGnmInsertSetMarker(words.data(), 7, "ab") == -1 && words == unchanged, "a set marker was written into the wrong size");
    check(sceGnmInsertSetMarker(words.data(), 6, "ab") == 0, "the set marker was not written");
    check(words[0] == Header(0x10, 5) && words[1] == 0x68750003u && std::memcmp(&words[2], "ab\0\0", 4) == 0 && words[3] == 0 && words[4] == 0 && words[5] == 0
        && words[6] == 0xdeadbeefu && WholePackets(words.data(), 6), "the set marker packet is wrong");

    TestColorMarker(sceGnmInsertPushColorMarker, 0x6875000eu, "push color");
    TestColorMarker(sceGnmInsertSetColorMarker, 0x6875000fu, "set color");
    const auto pushColor = [](std::uint32_t* cmd, std::uint32_t size, const char* text) { return sceGnmInsertPushColorMarker(cmd, size, text, 0x11223344u); };
    const auto setColor = [](std::uint32_t* cmd, std::uint32_t size, const char* text) { return sceGnmInsertSetColorMarker(cmd, size, text, 0x11223344u); };
    TestMarkerLimit(sceGnmInsertPushMarker, 0x68750001u, 0, "push", "sceGnmInsertPushMarker");
    TestMarkerLimit(sceGnmInsertSetMarker, 0x68750003u, 0, "set", "sceGnmInsertSetMarker");
    TestMarkerLimit(pushColor, 0x6875000eu, 4, "push color", "sceGnmInsertPushColorMarker");
    TestMarkerLimit(setColor, 0x6875000fu, 4, "set color", "sceGnmInsertSetColorMarker");
    TestMarkerMemory(sceGnmInsertPushMarker, 0, "push");
    TestMarkerMemory(sceGnmInsertSetMarker, 0, "set");
    TestMarkerMemory(pushColor, 4, "push color");
    TestMarkerMemory(setColor, 4, "set color");

    words.fill(0xdeadbeefu);
    unchanged = words;
    check(sceGnmInsertWaitFlipDone(words.data(), 6, 0, 0) == -1 && sceGnmInsertWaitFlipDone(words.data(), 8, 0, 0) == -1 && words == unchanged, "a flip wait was written into the wrong size");

    words.fill(0xdeadbeefu);
    const auto untouched = words;
    check(sceGnmInsertDingDongMarker_nid_disambig1(nullptr, 4) == -1, "a null ding dong buffer was accepted");
    check(sceGnmInsertDingDongMarker_nid_disambig1(words.data(), 3) == -1 && words == untouched, "a ding dong marker was written into 3 dwords");
    check(sceGnmInsertDingDongMarker_nid_disambig1(words.data(), 5) == -1 && words == untouched, "a ding dong marker was written into 5 dwords");
    check(sceGnmInsertDingDongMarker_nid_disambig1(words.data(), 4) == 0, "the ding dong marker was not written");
    check(words[0] == Header(0x10, 3) && words[1] == 0 && words[2] == 0 && words[3] == 0 && words[4] == 0xdeadbeefu && WholePackets(words.data(), 4),
        "the ding dong marker packet is wrong");
}

void TestWorkloads() {

    const char name[] = "workloads";
    const auto nameAddress = reinterpret_cast<std::uint64_t>(name);
    std::uint32_t stream = 0xdeadbeefu;
    check(sceGnmCreateWorkloadStream_nid_disambig1(0, &stream) == 3 && stream == 0xdeadbeefu, "a workload stream without a name did not return 3 untouched");
    check(sceGnmCreateWorkloadStream_nid_disambig1(nameAddress, nullptr) == 3, "a workload stream without an output did not return 3");
    check(sceGnmCreateWorkloadStream_nid_disambig1(nameAddress, reinterpret_cast<std::uint32_t*>(1)) == 3, "an invalid workload stream output was accepted");
    check(sceGnmCreateWorkloadStream_nid_disambig1(0, nullptr) == 3, "a workload stream without a name and an output did not return 3");
    check(sceGnmCreateWorkloadStream_nid_disambig1(nameAddress, &stream) == 0 && stream == 1, "the created workload stream is not 1");
    stream = 0xdeadbeefu;
    check(sceGnmCreateWorkloadStream_nid_disambig1(1, &stream) == 0 && stream == 1, "a second workload stream is not 1");

    check(sceGnmBeginWorkload_nid_disambig1(0, nullptr) == 3, "a workload without an output did not return 3");
    check(sceGnmBeginWorkload_nid_disambig1(0x10, nullptr) == 3, "the workload output is not checked before the stream");
    check(sceGnmBeginWorkload_nid_disambig1(1, reinterpret_cast<std::uint64_t*>(1)) == 3, "an invalid workload output was accepted");
    check(sceGnmBeginWorkload_nid_disambig1(0x10, reinterpret_cast<std::uint64_t*>(1)) == 3, "the invalid workload output was not checked before the stream");
    for (const std::uint32_t known : {0u, 1u, 0xfu}) {
        std::uint64_t workload = ~0ull;
        check(sceGnmBeginWorkload_nid_disambig1(known, &workload) == 0 && workload == 1, "stream " + std::to_string(known) + " did not begin workload 1");
        check(sceGnmEndWorkload_nid_disambig1(workload) == 0, "the workload begun on stream " + std::to_string(known) + " did not end");
    }
    for (const std::uint32_t unknown : {0x10u, 0x11u, 0x80000000u, 0xffffffffu}) {
        std::uint64_t workload = ~0ull;
        check(sceGnmBeginWorkload_nid_disambig1(unknown, &workload) == 1 && workload == 0, "stream " + std::to_string(unknown) + " did not return 1 with workload 0");
        check(sceGnmEndWorkload_nid_disambig1(workload) == 2, "workload 0 ended");
    }

    for (const std::uint64_t accepted : {1ull, 0x00ffffffffffffffull, 0x0100000000000000ull, 0x0f00000000000000ull, 0x0fffffffffffffffull}) {
        check(sceGnmEndWorkload_nid_disambig1(accepted) == 0, "workload " + std::to_string(accepted) + " did not end");
    }
    for (const std::uint64_t refused : {0ull, 0x1000000000000000ull, 0x1000000000000001ull, 0x8000000000000000ull, 0xff00000000000000ull, ~0ull}) {
        check(sceGnmEndWorkload_nid_disambig1(refused) == 2, "workload " + std::to_string(refused) + " did not return 2");
    }
}

void TestSubmitValidation() {
    std::uint32_t draw[] = {Header(0x10, 1), 0};
    std::uint32_t* dcbs[] = {draw};
    std::uint32_t* nullDcbs[] = {nullptr};
    std::uint32_t* nullCcbs[] = {nullptr};
    const std::uint32_t bytes[] = {sizeof(draw)};
    const std::uint32_t empty[] = {0};
    const std::uint32_t unaligned[] = {6};
    const std::uint32_t tooLarge[] = {0x400000};
    check(sceGnmSubmitCommandBuffers(1, nullptr, bytes, nullptr, nullptr) == InvalidArgument, "a submission without draw buffers was accepted");
    check(sceGnmSubmitCommandBuffers(1, dcbs, nullptr, nullptr, nullptr) == InvalidArgument, "a submission without draw sizes was accepted");
    check(sceGnmSubmitCommandBuffers(1, nullDcbs, bytes, nullptr, nullptr) == InvalidArgument, "a null draw buffer was accepted");
    check(sceGnmSubmitCommandBuffers(1, dcbs, empty, nullptr, nullptr) == InvalidArgument, "an empty draw buffer was accepted");
    check(sceGnmSubmitCommandBuffers(1, dcbs, unaligned, nullptr, nullptr) == InvalidArgument, "a draw buffer of 6 bytes was accepted");
    check(sceGnmSubmitCommandBuffers(1, dcbs, tooLarge, nullptr, nullptr) == InvalidArgument, "a draw buffer over the size limit was accepted");
    check(sceGnmSubmitCommandBuffers(1, dcbs, bytes, nullptr, bytes) == InvalidArgument, "a constant buffer size without constant buffers was accepted");
    check(sceGnmSubmitCommandBuffers(1, dcbs, bytes, nullCcbs, bytes) == InvalidArgument, "a null constant buffer with a size was accepted");
    check(sceGnmSubmitCommandBuffers(1, dcbs, bytes, dcbs, unaligned) == InvalidArgument, "a constant buffer of 6 bytes was accepted");
    check(sceGnmSubmitCommandBuffers(1, dcbs, bytes, dcbs, tooLarge) == InvalidArgument, "a constant buffer over the size limit was accepted");
    check(sceGnmSubmitAndFlipCommandBuffers(0, dcbs, bytes, nullptr, nullptr, 0, 0, 0, 0) == InvalidArgument, "a flip without command buffers was accepted");
    std::uint32_t typeZero[] = {0, 0};
    std::uint32_t* typeZeroDcbs[] = {typeZero};
    const std::uint32_t typeZeroBytes[] = {sizeof(typeZero)};
    check(ThrowsRuntimeError([&] { sceGnmSubmitCommandBuffers(1, typeZeroDcbs, typeZeroBytes, nullptr, nullptr); }), "a type-0 packet was accepted");
}

void TestFlipReservations() {
    constexpr int InvalidReservation = static_cast<int>(0x80d11080u);
    constexpr int FlipRequestFailed = static_cast<int>(0x8029000au);
    std::array<std::uint32_t, 64> reserve{};
    reserve[0] = 0xc03e1000u;
    std::uint32_t* dcbs[] = {reserve.data()};
    const std::uint32_t bytes[] = {static_cast<std::uint32_t>(sizeof(reserve))};
    const auto refuse = [&](std::uint32_t kind, int expected, const char* what) {
        reserve[1] = kind;
        const auto before = reserve;
        check(sceGnmSubmitAndFlipCommandBuffers(1, dcbs, bytes, nullptr, nullptr, 0, 0, 0, 0) == expected, what);
        check(reserve == before, std::string(what) + " wrote the command buffer");
    };
    refuse(0x68750779u, InvalidReservation, "an unknown flip reservation kind was accepted");
    refuse(0x68750777u, FlipRequestFailed, "a flip reservation without a registered display buffer was accepted");
    refuse(0x68750778u, FlipRequestFailed, "a labeled flip reservation without a registered display buffer was accepted");
    refuse(0x68750780u, FlipRequestFailed, "an interrupt flip reservation without a registered display buffer was accepted");
    refuse(0x68750781u, FlipRequestFailed, "a labeled interrupt flip reservation without a registered display buffer was accepted");
}

alignas(256) std::array<std::uint32_t, 4> Label{};

void TestFillerSubmit() {
    const auto label = reinterpret_cast<std::uintptr_t>(Label.data());
    const auto low = static_cast<std::uint32_t>(label);
    const auto high = static_cast<std::uint32_t>(label >> 32);
    std::uint32_t draw[] = {Filler, Header(0x86, 1), 0, Header(0x85, 1), 0, Filler, Header(0x37, 4), 0x500, low, high, 0x1234, Filler};
    std::uint32_t constant[] = {Filler, Header(0x84, 1), 0, Filler};
    std::uint32_t* dcbs[] = {draw};
    std::uint32_t* ccbs[] = {constant};
    const std::uint32_t drawBytes[] = {sizeof(draw)};
    const std::uint32_t constantBytes[] = {sizeof(constant)};
    check(sceGnmSubmitCommandBuffers(1, dcbs, drawBytes, ccbs, constantBytes) == 0, "the submission with filler packets failed");
    AgcDriverWaitIdle_nid_postfix();
    check(Label[0] == 0x1234, "the WRITE_DATA between filler packets did not land");

    std::uint32_t second[] = {Header(0x37, 4), 0x500, low, high, 0x5678, Filler};
    std::uint32_t* secondDcbs[] = {second};
    const std::uint32_t secondBytes[] = {sizeof(second)};
    const std::uint32_t noConstant[] = {0};
    check(sceGnmSubmitCommandBuffers(1, secondDcbs, secondBytes, nullptr, noConstant) == 0, "a submission with zero-sized constant buffers failed");
    AgcDriverWaitIdle_nid_postfix();
    check(Label[0] == 0x5678, "the WRITE_DATA before a trailing filler packet did not land");
    check(sceGnmSubmitDone() == 0, "sceGnmSubmitDone failed");
}

void TestQueries() {
    check(sceGnmGetTheTessellationFactorRingBufferBaseAddress() == 0xff0000000ull, "the tessellation factor ring base address is not 0xff0000000");
    check(sceGnmLogicalCuMaskToPhysicalCuMask(0, 0x1fu) == 0x1fu, "the CU mask with a first argument of 0 was changed");
    check(sceGnmLogicalCuMaskToPhysicalCuMask(1, 0xabcdu) == 0xabcdu, "the CU mask with a first argument of 1 was changed");
    check(sceGnmLogicalCuMaskToPhysicalCuMask(0xffffffffu, 0xffffffffu) == 0xffffffffu, "the CU mask with a first argument of 0xffffffff was changed");
    check(sceGnmLogicalCuMaskToPhysicalCuMask(7, 0) == 0, "an empty CU mask was changed");
    check(sceGnmLogicalCuIndexToPhysicalCuIndex(0, 0) == -1, "the CU index with engine 0 and cuIndex 0 was not -1");
    check(sceGnmLogicalCuIndexToPhysicalCuIndex(1, 8) == -1, "the CU index with engine 1 and cuIndex 8 was not -1");
    check(sceGnmLogicalCuIndexToPhysicalCuIndex(2, 0) == 0, "the CU index with engine 2 was not 0");
    check(sceGnmLogicalCuIndexToPhysicalCuIndex(0, 9) == 0, "the CU index with cuIndex 9 was not 0");
    check(sceGnmLogicalCuIndexToPhysicalCuIndex(0xffffffffu, 0xffffffffu) == 0, "the CU index with engine and cuIndex 0xffffffff was not 0");
}

void TestCaptureState() {
    constexpr int ValidationNotEnabled = static_cast<int>(0x80d13fffu);
    constexpr int RazorNotLoaded = static_cast<int>(0x80d15001u);
    constexpr int CaptureFailedInternal = static_cast<int>(0x80d1500fu);
    check(sceGnmAreSubmitsAllowed() == 1, "submits are not allowed by default");
    check(!sceGnmIsUserPaEnabled(), "user PA is enabled by default");
    check(!sceGnmDriverCaptureInProgress(), "capture is in progress by default");
    sceGnmFlushGarlic();
    check(sceGnmDriverTriggerCapture() == RazorNotLoaded, "capture trigger without Razor");
    check(sceGnmValidateCommandBuffers() == ValidationNotEnabled, "validation without the debug toggle");
    check(!sceRazorIsLoaded(), "Razor is loaded by default");
    for (const auto call : {sceRazorCaptureImmediate, sceRazorCaptureSinceLastFlip,
            sceRazorCaptureCommandBuffersOnlyImmediate, sceRazorCaptureCommandBuffersOnlySinceLastFlip}) {
        check(call() == CaptureFailedInternal, "Razor capture without Razor");
    }
}

void TestResourceRegistration() {
    constexpr int Failure = static_cast<int>(0x8EEE00FFu);
    check(sceGnmRegisterOwner_nid_disambig1(nullptr, "owner") == Failure, "a resource owner was registered on retail firmware");
    for (const auto call : {sceGnmSetResourceRegistrationUserMemory_nid_disambig1, sceGnmGetResourceShaderGuid_nid_disambig1, sceGnmGetResourceName_nid_disambig1, sceGnmGetResourceType_nid_disambig1, sceGnmRegisterGdsResource_nid_disambig1, sceGnmGetOwnerName_nid_disambig1, sceGnmRegisterResource_nid_disambig1, sceGnmUnregisterAllResourcesForOwner_nid_disambig1, sceGnmUnregisterResource_nid_disambig1, sceGnmSetResourceUserData_nid_disambig1, sceGnmQueryResourceRegistrationUserMemoryRequirements_nid_disambig1, sceGnmGetResourceBaseAddressAndSizeInBytes_nid_disambig1, sceGnmFindResourcesPublic_nid_disambig1, sceGnmGetResourceUserData_nid_disambig1, sceGnmUnregisterOwnerAndResources_nid_disambig1, sceGnmRegisterOwnerForSystem_nid_disambig1}) {
        check(call() == Failure, "a resource registration call did not fail on retail firmware");
    }
}

void TestEmbeddedShaders() {
    std::array<std::uint32_t, 0x100> words{};
    check(sceGnmSetEmbeddedPsShader_nid_disambig1(nullptr, 0x100, 0, 0) == -1, "a null embedded pixel shader buffer was accepted");
    check(sceGnmSetEmbeddedPsShader_nid_disambig1(words.data(), 0x100, 2, 0) == static_cast<int>(0x8EEE00FFu), "an unknown embedded pixel shader id was accepted");

    words.fill(0xdeadbeefu);
    check(sceGnmSetEmbeddedPsShader_nid_disambig1(words.data(), 0x100, 0, 0) == 0, "the black embedded pixel shader failed");
    check(words[0] == Header(0x76, 3) && words[1] == 8, "the black embedded pixel shader does not start with SET_SH_REG 8");
    check(WholePackets(words.data(), 28), "the black embedded pixel shader is not whole PM4 packets");
    check(words[28] == 0xc00a1000u && words[29] == 0, "the black embedded pixel shader does not end with the NOP packet");

    words.fill(0xdeadbeefu);
    check(sceGnmSetEmbeddedPsShader_nid_disambig1(words.data(), 0x100, 1, 0) == 0, "the depth-only embedded pixel shader failed");
    check(words[0] == Header(0x76, 3) && words[1] == 8, "the depth-only embedded pixel shader does not start with SET_SH_REG 8");
    check(WholePackets(words.data(), 28), "the depth-only embedded pixel shader is not whole PM4 packets");

    check(sceGnmSetEmbeddedVsShader_nid_disambig1(nullptr, 0x100, 0, 0) == -1, "a null embedded vertex shader buffer was accepted");
    check(sceGnmSetEmbeddedVsShader_nid_disambig1(words.data(), 0x100, 1, 0) == static_cast<int>(0x8EEE00FFu), "an unknown embedded vertex shader id was accepted");

    words.fill(0xdeadbeefu);
    check(sceGnmSetEmbeddedVsShader_nid_disambig1(words.data(), 0x100, 0, 0) == 0, "the fullscreen embedded vertex shader failed");
    check(words[0] == Header(0x76, 3) && words[1] == 0x48, "the fullscreen embedded vertex shader does not start with SET_SH_REG 0x48");
    check(WholePackets(words.data(), 17), "the fullscreen embedded vertex shader is not whole PM4 packets");
    check(words[17] == 0xc00a1000u && words[18] == 0, "the fullscreen embedded vertex shader does not end with the NOP packet");
}

void TestUnwritableBuffers() {
    static constexpr std::array<std::uint32_t, 0x100> readOnly{0xdeadbeefu};
    check(sceGnmDrawInitDefaultHardwareState_nid_disambig1(nullptr, 0x100) == static_cast<std::uint32_t>(-1), "a null base draw default state buffer was accepted");
    check(sceGnmDrawInitDefaultHardwareState175(nullptr, 0x100) == static_cast<std::uint32_t>(-1), "a null 175 draw default state buffer was accepted");
    for (auto* cmd : {reinterpret_cast<std::uint32_t*>(0x10), const_cast<std::uint32_t*>(readOnly.data())}) {
        check(sceGnmDrawInitDefaultHardwareState_nid_disambig1(cmd, 0x100) == static_cast<std::uint32_t>(-1), "an unwritable base draw default state buffer was accepted");
        check(sceGnmDrawInitDefaultHardwareState175(cmd, 0x100) == static_cast<std::uint32_t>(-1), "an unwritable 175 draw default state buffer was accepted");
        check(sceGnmInsertPopMarker(cmd, 6) == -1, "an unwritable pop marker buffer was accepted");
        check(sceGnmInsertDingDongMarker_nid_disambig1(cmd, 4) == -1, "an unwritable ding dong marker buffer was accepted");
        check(sceGnmSetEmbeddedPsShader_nid_disambig1(cmd, 0x100, 0, 0) == -1, "an unwritable embedded pixel shader buffer was accepted");
        check(sceGnmSetEmbeddedVsShader_nid_disambig1(cmd, 0x100, 0, 0) == -1, "an unwritable embedded vertex shader buffer was accepted");
    }
    check(readOnly[0] == 0xdeadbeefu, "a read-only command buffer was written");

    auto throwsGuestFault = [](auto&& call) {
        try {
            call();
        } catch (const GuestFaultError&) {
            return true;
        }
        return false;
    };
    std::array<std::uint32_t, 64> validWords{};
    std::uint32_t* const validDcbs[1] = {validWords.data()};
    std::uint32_t* const badDcbs[1] = {reinterpret_cast<std::uint32_t*>(0x10)};
    const std::uint32_t validBytes[1] = {static_cast<std::uint32_t>(validWords.size() * sizeof(std::uint32_t))};
    auto* const unmappedPtrs = reinterpret_cast<std::uint32_t* const*>(0x10);
    auto* const unmappedBytes = reinterpret_cast<const std::uint32_t*>(0x10);
    check(throwsGuestFault([&] { sceGnmSubmitCommandBuffers(1, unmappedPtrs, validBytes, nullptr, nullptr); }), "unreadable dcbs did not fault in sceGnmSubmitCommandBuffers");
    check(throwsGuestFault([&] { sceGnmSubmitCommandBuffers(1, validDcbs, unmappedBytes, nullptr, nullptr); }), "unreadable dcbBytes did not fault in sceGnmSubmitCommandBuffers");
    check(throwsGuestFault([&] { sceGnmSubmitCommandBuffers(1, validDcbs, validBytes, validDcbs, unmappedBytes); }), "unreadable ccbBytes did not fault in sceGnmSubmitCommandBuffers");
    check(throwsGuestFault([&] { sceGnmSubmitCommandBuffers(1, validDcbs, validBytes, unmappedPtrs, validBytes); }), "unreadable ccbs did not fault in sceGnmSubmitCommandBuffers");
    check(throwsGuestFault([&] { sceGnmSubmitCommandBuffers(1, badDcbs, validBytes, nullptr, nullptr); }), "unreadable draw command buffer did not fault in sceGnmSubmitCommandBuffers");
    check(throwsGuestFault([&] { sceGnmSubmitAndFlipCommandBuffers(1, unmappedPtrs, validBytes, nullptr, nullptr, 1, 0, 0, 0); }), "unreadable dcbs did not fault in sceGnmSubmitAndFlipCommandBuffers");
    check(throwsGuestFault([&] { sceGnmSubmitAndFlipCommandBuffers(1, validDcbs, unmappedBytes, nullptr, nullptr, 1, 0, 0, 0); }), "unreadable dcbBytes did not fault in sceGnmSubmitAndFlipCommandBuffers");
    check(throwsGuestFault([&] { sceGnmSubmitAndFlipCommandBuffers(1, badDcbs, validBytes, nullptr, nullptr, 1, 0, 0, 0); }), "unreadable flip reservation did not fault in sceGnmSubmitAndFlipCommandBuffers");
}

}

int main() {
    try {
        TestQueries();
        TestCaptureState();
        TestWriters();
        TestEmbeddedShaders();
        TestUnwritableBuffers();
        TestResourceRegistration();
        TestSubmitValidation();
        TestFlipReservations();
        TestWorkloads();
        TestFillerSubmit();
        LibcRunShutdown_nid_postfix();
        std::puts("gnm driver tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
