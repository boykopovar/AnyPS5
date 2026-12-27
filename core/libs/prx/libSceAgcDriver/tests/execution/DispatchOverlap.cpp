#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t BufferBytes = Lanes * 4u;
constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Builds = 4;

alignas(256) constexpr std::array<std::uint32_t, 5> StoreOne{0x34020082u, 0x4a040081u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreTwo{0x34020082u, 0x4a040082u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreThree{0x34020082u, 0x4a040083u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreFour{0x34020082u, 0x4a040084u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 11> StoreThroughTableCode{0x34020082u, 0xf4080100u, 0xfa000000u, 0xf4000200u, 0xfa000010u, 0xbf8cc07fu, 0x4a020208u, 0x4a040081u, 0xe0701000u, 0x80010201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> SkippedCode{0x34020082u, 0x4a040085u, 0xe0701000u, 0x80000201u, 0xbf810000u};
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t ImageWidth = Lanes;
constexpr std::uint32_t ImageHeight = 1;

alignas(256) constexpr std::array<std::uint32_t, 7> CopyCode{0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 8> BdaReadToBufferCode{0x34020082u, 0xdc308000u, 0x02000001u, 0xbf8c3f70u, 0x4a040481u, 0xe0701000u, 0x80010201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 8> CopyToImageCode{0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0x7e020280u, 0xf0200108u, 0x00010200u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> BdaWriteCode{0x34020082u, 0x4a040089u, 0xdc708000u, 0x00000201u, 0xbf810000u};

const std::array<const std::uint32_t*, Builds> StoreCodes{StoreOne.data(), StoreTwo.data(), StoreThree.data(), StoreFour.data()};

std::array<std::uint32_t*, Builds> Targets{};
std::uint32_t* Spare = nullptr;
std::uint32_t* Copied = nullptr;
std::uint32_t* ImageMemory = nullptr;
std::uint32_t* TableMemory = nullptr;

std::uint32_t* NewBlock() {
#ifdef _WIN32
    auto* block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    auto* block = static_cast<std::uint32_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
    if (block == nullptr) throw std::runtime_error("dispatch overlap: cannot allocate a guest block");
    std::memset(block, 0, BlockBytes);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("dispatch overlap: " + what);
}

void Register(const std::uint32_t* code, std::size_t bytes) {
    Shader shader{};
    shader.file_header = 0x34333231;
    shader.version = 0x18;
    shader.header_size = sizeof(Shader);
    shader.shader_size = static_cast<std::uint32_t>(bytes);
    shader.code = code;
    AgcDriverRegisterShader_nid_postfix(&shader);
}

void AddBuffer(std::vector<std::uint32_t>& words, std::uint32_t reg, const std::uint32_t* memory, std::uint32_t bytes = BufferBytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    words.insert(words.end(), {0xc0047600u, reg, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu});
}

void AddDispatch(std::vector<std::uint32_t>& words, const std::uint32_t* code) {
    const auto codeAddress = reinterpret_cast<std::uintptr_t>(code);
    words.insert(words.end(), {0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u), 0xc0031500u, 1u, 1u, 1u, 0x8041u});
}

void AddPointer(std::vector<std::uint32_t>& words, std::uint32_t reg, const std::uint32_t* memory) {
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    words.insert(words.end(), {0xc0027600u, reg, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u)});
}

void AddImage(std::vector<std::uint32_t>& words, std::uint32_t reg, const std::uint32_t* memory) {
    const auto base = reinterpret_cast<std::uintptr_t>(memory);
    const std::uint32_t d0 = static_cast<std::uint32_t>(base >> 8u);
    const std::uint32_t d1 = static_cast<std::uint32_t>((base >> 40u) & 0xffu) | (Format32UInt << 20u) | (((ImageWidth - 1u) & 3u) << 30u);
    const std::uint32_t d2 = ((ImageWidth - 1u) >> 2u) | ((ImageHeight - 1u) << 14u);
    const std::uint32_t d3 = 0xfacu | (Type2D << 28u);
    words.insert(words.end(), {0xc0087600u, reg, d0, d1, d2, d3, 0u, 0u, 0u, 0u});
}

void AddPartialFlush(std::vector<std::uint32_t>& words) {
    words.insert(words.end(), {0xc0004600u, 0x407u});
}

void AddContextReg(std::vector<std::uint32_t>& words) {
    words.insert(words.end(), {0xc0016900u, 0x0204u, 0u});
}

void AddAcquireMem(std::vector<std::uint32_t>& words) {
    words.insert(words.end(), {0xc0065800u, 0u, 0u, 0u, 0u, 0u, 0u, 0u});
}

std::vector<std::uint32_t> Header() {
    return {0xc0037600u, 0x207u, Lanes, 1u, 1u};
}

void AddUserSgprs(std::vector<std::uint32_t>& words, std::uint32_t count) {
    words.insert(words.end(), {0xc0017600u, 0x213u, count << 1u});
}

void Submit(std::vector<std::uint32_t>& words, bool queue0 = false) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check((queue0 ? sceAgcDriverSubmitDcb(&packet) : sceAgcDriverSubmitAcb(ComputeQueue, &packet)) == 0, "submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

void Clear() {
    for (auto* target : Targets) std::memset(target, 0xff, BufferBytes);
    std::memset(Spare, 0xff, BufferBytes);
    std::memset(Copied, 0xff, BufferBytes);
}

void Expect(const std::uint32_t* memory, std::uint32_t add, const std::string& what) {
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(memory), BufferBytes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto value = std::atomic_ref<std::uint32_t>(const_cast<std::uint32_t&>(memory[lane])).load(std::memory_order_acquire);
        check(value == lane + add, what + ": lane " + std::to_string(lane) + " is " + std::to_string(value) + ", expected " + std::to_string(lane + add));
    }
}

std::uint64_t Overlapped() {
    return AgcDriver::Graphics::Recorder::OverlapCounts().overlapped;
}

std::uint64_t RunBuilds(bool ordered, bool queue0 = false, bool withContextReg = false, bool withAcquireMem = false) {
    Clear();
    auto words = Header();
    AddUserSgprs(words, 4);
    for (std::uint32_t build = 0; build < Builds; ++build) {
        if (ordered && build != 0) AddPartialFlush(words);
        if (withAcquireMem && build != 0) AddAcquireMem(words);
        if (withContextReg && build != 0) AddContextReg(words);
        AddBuffer(words, 0x240u, Targets[build]);
        AddDispatch(words, StoreCodes[build]);
    }
    AddPartialFlush(words);
    AddUserSgprs(words, 8);
    AddBuffer(words, 0x240u, Targets[Builds - 1]);
    AddBuffer(words, 0x244u, Copied);
    AddDispatch(words, CopyCode.data());
    const auto before = Overlapped();
    Submit(words, queue0);
    const auto joined = Overlapped() - before;
    const std::string kind = std::string(queue0 ? "queue 0 " : "") + (ordered ? "dispatches ordered by partial flushes" : withAcquireMem ? "dispatches ordered by acquire mem" : "unordered dispatches");
    for (std::uint32_t build = 0; build < Builds; ++build) Expect(Targets[build], build + 1, kind + ", build " + std::to_string(build + 1));
    Expect(Copied, Builds, kind + ", the ordered copy of the last result");
    return joined;
}

std::uint64_t ReadAfterWrite(bool dependent, bool queue0 = false) {
    Clear();
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Targets[3][lane] = lane + 5u;
    auto words = Header();
    AddUserSgprs(words, 4);
    AddBuffer(words, 0x240u, Targets[0]);
    AddDispatch(words, StoreCodes[0]);
    AddUserSgprs(words, 8);
    AddBuffer(words, 0x240u, dependent ? Targets[0] : Targets[3]);
    AddBuffer(words, 0x244u, Copied);
    AddDispatch(words, CopyCode.data());
    const auto before = Overlapped();
    Submit(words, queue0);
    const auto joined = Overlapped() - before;
    Expect(Targets[0], 1, dependent ? "a dispatch reading the previous one's output, the writer" : "a dispatch reading other memory, the writer");
    Expect(Copied, dependent ? 1u : 5u, dependent ? "a dispatch reading the previous unordered dispatch's output" : "a dispatch reading memory the previous one does not write");
    return joined;
}

std::uint64_t WriteAfterAccess(bool afterRead, bool queue0 = false, bool writesMeet = false) {
    Clear();
    auto* const target = afterRead ? Targets[3] : Targets[0];
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) target[lane] = lane + 5u;
    auto words = Header();
    if (afterRead) {
        AddUserSgprs(words, 8);
        AddBuffer(words, 0x240u, target);
        AddBuffer(words, 0x244u, Copied);
        AddDispatch(words, CopyCode.data());
    } else {
        AddUserSgprs(words, 4);
        AddBuffer(words, 0x240u, target);
        AddDispatch(words, StoreCodes[0]);
    }
    AddUserSgprs(words, 4);
    AddBuffer(words, 0x240u, target);
    AddDispatch(words, StoreCodes[1]);
    const auto before = Overlapped();
    Submit(words, queue0);
    const auto joined = Overlapped() - before;
    if (afterRead) Expect(Copied, 5, "a dispatch reading memory the next unordered one overwrites");
    if (writesMeet && !afterRead) {
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(target), BufferBytes);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) check(target[lane] == lane + 1u || target[lane] == lane + 2u, "two unordered writers of one buffer left a value neither wrote");
        return joined;
    }
    Expect(target, 2, afterRead ? "a dispatch overwriting what the previous unordered one read" : "a dispatch overwriting what the previous unordered one wrote");
    return joined;
}

std::uint64_t WriteAfterDispatchReadingItsOwnRange(bool queue0) {
    Clear();
    auto* const target = Targets[3];
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) target[lane] = lane + 5u;
    auto words = Header();
    AddUserSgprs(words, 8);
    AddBuffer(words, 0x240u, target);
    AddBuffer(words, 0x244u, target);
    AddDispatch(words, CopyCode.data());
    AddUserSgprs(words, 4);
    AddBuffer(words, 0x240u, target);
    AddDispatch(words, StoreCodes[1]);
    const auto before = Overlapped();
    Submit(words, queue0);
    const auto joined = Overlapped() - before;
    Expect(target, 2, "a dispatch overwriting a range the previous unordered one reads through a separate binding and writes");
    return joined;
}

std::pair<std::uint64_t, std::uint64_t> OneBuildEachWithOwnData(bool queue0) {
    constexpr std::uint32_t Repeats = 4;
    constexpr std::uint32_t TableWords = 16;
    Clear();
    auto words = Header();
    AddUserSgprs(words, 2);
    const auto address = reinterpret_cast<std::uintptr_t>(Targets[0]);
    for (std::uint32_t index = 0; index < Repeats; ++index) {
        auto* table = TableMemory + index * TableWords;
        table[0] = static_cast<std::uint32_t>(address);
        table[1] = static_cast<std::uint32_t>((address >> 32u) & 0xffffu);
        table[2] = BufferBytes * Repeats;
        table[3] = 0x31016facu;
        table[4] = index * BufferBytes;
        AddPointer(words, 0x240u, table);
        AddDispatch(words, StoreThroughTableCode.data());
    }
    const auto before = Overlapped();
    const auto ownBefore = AgcDriver::Graphics::Recorder::OverlapCounts().ownData;
    Submit(words, queue0);
    const auto joined = Overlapped() - before;
    const auto own = AgcDriver::Graphics::Recorder::OverlapCounts().ownData - ownBefore;
    for (std::uint32_t index = 0; index < Repeats; ++index) Expect(Targets[0] + index * Lanes, 1, "one build with its own data, dispatch " + std::to_string(index + 1));
    return {joined, own};
}

void SameBuildTwice(bool queue0 = false) {
    Clear();
    auto words = Header();
    AddUserSgprs(words, 4);
    AddBuffer(words, 0x240u, Targets[0]);
    AddDispatch(words, StoreCodes[0]);
    AddBuffer(words, 0x240u, Spare);
    AddDispatch(words, StoreCodes[0]);
    Submit(words, queue0);
    Expect(Targets[0], 1, "one build twice, first target");
    Expect(Spare, 1, "one build twice, second target");
}

void WarmImage() {
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Targets[1][lane] = lane + 3u;
    auto words = Header();
    AddUserSgprs(words, 12);
    AddBuffer(words, 0x240u, Targets[1]);
    AddImage(words, 0x244u, ImageMemory);
    AddDispatch(words, CopyToImageCode.data());
    Submit(words, false);
    Expect(ImageMemory, 3u, "image warm-up");
}

std::uint64_t BdaReadThenImageCopy(bool dependent, bool queue0, std::uint32_t round) {
    Clear();
    const std::uint32_t firstAdd = 11u + round * 8u;
    const std::uint32_t secondAdd = 22u + round * 8u;
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        Targets[0][lane] = lane + firstAdd;
        Targets[1][lane] = lane + secondAdd;
    }
    auto words = Header();
    AddUserSgprs(words, 8);
    AddPointer(words, 0x240u, Targets[0]);
    AddBuffer(words, 0x244u, Targets[2]);
    AddDispatch(words, BdaReadToBufferCode.data());
    AddUserSgprs(words, 12);
    AddBuffer(words, 0x240u, dependent ? Targets[2] : Targets[1]);
    AddImage(words, 0x244u, ImageMemory);
    AddDispatch(words, CopyToImageCode.data());
    const auto before = Overlapped();
    Submit(words, queue0);
    const auto joined = Overlapped() - before;
    Expect(Targets[2], firstAdd + 1u, "read-only BDA store to declared buffer");
    Expect(ImageMemory, dependent ? firstAdd + 1u : secondAdd, dependent ? "image copy reading read-only BDA declared buffer output" : "image copy reading disjoint buffer after read-only BDA");
    return joined;
}

std::uint64_t BdaReadWithBufferWrite(bool bdaFirst, bool queue0) {
    Clear();
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Targets[0][lane] = lane + 11u;
    auto words = Header();
    if (bdaFirst) {
        AddUserSgprs(words, 8);
        AddPointer(words, 0x240u, Targets[0]);
        AddBuffer(words, 0x244u, Targets[2]);
        AddDispatch(words, BdaReadToBufferCode.data());
        AddUserSgprs(words, 4);
        AddBuffer(words, 0x240u, Targets[1]);
        AddDispatch(words, StoreCodes[0]);
    } else {
        AddUserSgprs(words, 4);
        AddBuffer(words, 0x240u, Targets[1]);
        AddDispatch(words, StoreCodes[0]);
        AddUserSgprs(words, 8);
        AddPointer(words, 0x240u, Targets[0]);
        AddBuffer(words, 0x244u, Targets[2]);
        AddDispatch(words, BdaReadToBufferCode.data());
    }
    const auto before = Overlapped();
    Submit(words, queue0);
    Expect(Targets[1], 1, "buffer write paired with read-only BDA");
    Expect(Targets[2], 12, "read-only BDA paired with buffer write");
    return Overlapped() - before;
}

std::uint64_t BdaWriteThenImageCopy(bool queue0) {
    Clear();
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Targets[1][lane] = lane + 22u;
    auto words = Header();
    AddUserSgprs(words, 2);
    AddPointer(words, 0x240u, Targets[0]);
    AddDispatch(words, BdaWriteCode.data());
    AddUserSgprs(words, 12);
    AddBuffer(words, 0x240u, Targets[1]);
    AddImage(words, 0x244u, ImageMemory);
    AddDispatch(words, CopyToImageCode.data());
    const auto before = Overlapped();
    Submit(words, queue0);
    Expect(Targets[0], 9, "BDA write followed by image copy");
    Expect(ImageMemory, 22, "image copy after write-capable BDA");
    return Overlapped() - before;
}

std::uint64_t SkippedBetweenDispatches(bool afterFlush, bool queue0) {
    Clear();
    auto words = Header();
    AddUserSgprs(words, 4);
    AddBuffer(words, 0x240u, Targets[0]);
    AddDispatch(words, StoreCodes[0]);
    if (afterFlush) AddPartialFlush(words);
    AddBuffer(words, 0x240u, Targets[2]);
    AddDispatch(words, SkippedCode.data());
    AddBuffer(words, 0x240u, Targets[1]);
    AddDispatch(words, StoreCodes[1]);
    const auto before = Overlapped();
    Submit(words, queue0);
    Expect(Targets[0], 1, afterFlush ? "first dispatch before flush and skipped dispatch" : "first dispatch before unordered skipped dispatch");
    check(Targets[2][0] == 0xffffffffu, "skipped dispatch unexpectedly wrote its target");
    Expect(Targets[1], 2, afterFlush ? "second dispatch after flush and skipped dispatch" : "second dispatch after unordered skipped dispatch");
    return Overlapped() - before;
}

std::array<std::uint64_t, 3> MovedDispatchInRun(bool movedFirst, bool conflict, bool queue0) {
    Clear();
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Spare[lane] = lane + 7u;
    auto words = Header();
    if (movedFirst) {
        AddUserSgprs(words, 8);
        AddBuffer(words, 0x240u, Spare);
        AddBuffer(words, 0x244u, Copied);
        AddDispatch(words, CopyCode.data());
        AddUserSgprs(words, 4);
        AddBuffer(words, 0x240u, conflict ? Spare : Targets[2]);
        AddDispatch(words, StoreCodes[0]);
    } else {
        AddUserSgprs(words, 4);
        AddBuffer(words, 0x240u, Targets[2]);
        AddDispatch(words, StoreCodes[0]);
        AddUserSgprs(words, 8);
        AddBuffer(words, 0x240u, Spare);
        AddBuffer(words, 0x244u, Copied);
        AddDispatch(words, CopyCode.data());
    }
    const auto moveBefore = AgcDriver::VulkanDevice::DispatchMoveCounts();
    const auto before = Overlapped();
    Submit(words, queue0);
    const auto joined = Overlapped() - before;
    const auto moveAfter = AgcDriver::VulkanDevice::DispatchMoveCounts();
    Expect(Copied, 7, "moved dispatch read result");
    Expect(conflict ? Spare : Targets[2], 1, "dispatch paired with moved dispatch");
    return {joined, moveAfter.moved - moveBefore.moved, moveAfter.checked - moveBefore.checked};
}

void OrderedTemplateRefreshHostVisible(bool queue0) {
    Clear();
    auto words = Header();
    AddUserSgprs(words, 4);
    for (std::uint32_t build = 0; build < Builds; ++build) {
        if (build != 0) AddPartialFlush(words);
        AddBuffer(words, 0x240u, Targets[build]);
        AddDispatch(words, StoreCodes[0]);
    }
    Submit(words, queue0);
    for (std::uint32_t build = 0; build < Builds; ++build) Expect(Targets[build], 1, "ordered refreshed template dispatch, target " + std::to_string(build + 1));
}

}

int main(int argc, char** argv) {
    try {
        {
            const auto probe = OpenVulkanTestDevice();
            if (!probe) return VulkanTestSkipped;
        }
        const bool off = argc > 1 && std::string(argv[1]) == "--off";
        const bool writes = argc > 1 && std::string(argv[1]) == "--writes";
        char skippedHex[32];
        std::snprintf(skippedHex, sizeof(skippedHex), "%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(SkippedCode.data())));
#ifdef _WIN32
        _putenv_s("APS5_SKIP_SHADER", skippedHex);
#else
        setenv("APS5_SKIP_SHADER", skippedHex, 1);
#endif
        for (const auto* code : StoreCodes) Register(code, sizeof(StoreOne));
        Register(SkippedCode.data(), sizeof(SkippedCode));
        Register(StoreThroughTableCode.data(), sizeof(StoreThroughTableCode));
        Register(CopyCode.data(), sizeof(CopyCode));
        Register(BdaReadToBufferCode.data(), sizeof(BdaReadToBufferCode));
        Register(CopyToImageCode.data(), sizeof(CopyToImageCode));
        Register(BdaWriteCode.data(), sizeof(BdaWriteCode));
        for (auto& target : Targets) target = NewBlock();
        Spare = NewBlock();
        Copied = NewBlock();
        ImageMemory = NewBlock();
        TableMemory = NewBlock();
        WarmImage();

        std::uint64_t movedChecked = 0;
        std::uint64_t movedTried = 0;
        for (const bool queue0 : {false, true}) {
            const std::string where = queue0 ? "queue 0: " : "compute ring: ";
            for (int round = 0; round < 3; ++round) {
                const auto joined = RunBuilds(false, queue0);
                const std::uint64_t expected = off ? 0 : Builds - 1;
                check(joined == expected, where + "unordered dispatches of " + std::to_string(Builds) + " builds, round " + std::to_string(round + 1) + ": " + std::to_string(joined) + " joined a run, expected " + std::to_string(expected));
                if (queue0) {
                    const auto withState = RunBuilds(false, true, true, false);
                    check(withState == expected, where + "unordered dispatches with context register writes, round " + std::to_string(round + 1) + ": " + std::to_string(withState) + " joined a run, expected " + std::to_string(expected));
                    const auto acquired = RunBuilds(false, true, false, true);
                    check(acquired == 0, where + "dispatches ordered by acquire mem, round " + std::to_string(round + 1) + ": " + std::to_string(acquired) + " joined a run, expected 0");
                }
                const auto ordered = RunBuilds(true, queue0);
                check(ordered == 0, where + "dispatches ordered by partial flushes, round " + std::to_string(round + 1) + ": " + std::to_string(ordered) + " joined a run, expected 0");
                SameBuildTwice(queue0);
                OrderedTemplateRefreshHostVisible(queue0);
                const auto dependent = ReadAfterWrite(true, queue0);
                check(dependent == 0, where + "a dispatch reading what the previous unordered one wrote, round " + std::to_string(round + 1) + ": " + std::to_string(dependent) + " joined a run, expected 0");
                const auto afterRead = WriteAfterAccess(true, queue0);
                check(afterRead == 0, where + "a dispatch overwriting what the previous unordered one read, round " + std::to_string(round + 1) + ": " + std::to_string(afterRead) + " joined a run, expected 0");
                const auto afterWrite = WriteAfterAccess(false, queue0, writes);
                const std::uint64_t afterWriteExpected = writes ? 1 : 0;
                check(afterWrite == afterWriteExpected, where + "a dispatch overwriting what the previous unordered one wrote, round " + std::to_string(round + 1) + ": " + std::to_string(afterWrite) + " joined a run, expected " + std::to_string(afterWriteExpected));
                const auto afterOwnRead = WriteAfterDispatchReadingItsOwnRange(queue0);
                check(afterOwnRead == 0, where + "a dispatch overwriting a range the previous unordered one reads through a separate binding and writes, round " + std::to_string(round + 1) + ": " + std::to_string(afterOwnRead) + " joined a run, expected 0");
                const auto [ownJoined, ownUsed] = OneBuildEachWithOwnData(queue0);
                const std::uint64_t ownExpected = writes ? 3 : 0;
                check(ownJoined == ownExpected && ownUsed == ownExpected, where + "one cached build dispatched four times, round " + std::to_string(round + 1) + ": " + std::to_string(ownJoined) + " joined a run and " + std::to_string(ownUsed) + " took data of their own, expected " + std::to_string(ownExpected));
                const auto disjoint = ReadAfterWrite(false, queue0);
                const std::uint64_t disjointExpected = off ? 0 : 1;
                check(disjoint == disjointExpected, where + "a dispatch reading memory the previous unordered one does not write, round " + std::to_string(round + 1) + ": " + std::to_string(disjoint) + " joined a run, expected " + std::to_string(disjointExpected));
                const auto bdaDisjoint = BdaReadThenImageCopy(false, queue0, static_cast<std::uint32_t>(round));
                check(bdaDisjoint == disjointExpected, where + "image copy reading disjoint buffer after read-only BDA, round " + std::to_string(round + 1) + ": " + std::to_string(bdaDisjoint) + " joined a run, expected " + std::to_string(disjointExpected));
                const auto bdaDependent = BdaReadThenImageCopy(true, queue0, static_cast<std::uint32_t>(round));
                check(bdaDependent == 0, where + "image copy reading read-only BDA declared buffer output, round " + std::to_string(round + 1) + ": " + std::to_string(bdaDependent) + " joined a run, expected 0");
                const auto bdaWar = BdaReadWithBufferWrite(true, queue0);
                check(bdaWar == 0, where + "a buffer write after a read-only BDA dispatch, round " + std::to_string(round + 1) + ": " + std::to_string(bdaWar) + " joined a run, expected 0");
                const auto bdaRaw = BdaReadWithBufferWrite(false, queue0);
                check(bdaRaw == 0, where + "a read-only BDA dispatch after a buffer write, round " + std::to_string(round + 1) + ": " + std::to_string(bdaRaw) + " joined a run, expected 0");
                const auto bdaWrite = BdaWriteThenImageCopy(queue0);
                check(bdaWrite == 0, where + "image copy after a write-capable BDA dispatch, round " + std::to_string(round + 1) + ": " + std::to_string(bdaWrite) + " joined a run, expected 0");
                const auto skippedAfterFlush = SkippedBetweenDispatches(true, queue0);
                check(skippedAfterFlush == 0, where + "skipped dispatch after partial flush, round " + std::to_string(round + 1) + ": " + std::to_string(skippedAfterFlush) + " joined a run, expected 0");
                const auto skippedUnordered = SkippedBetweenDispatches(false, queue0);
                check(skippedUnordered == disjointExpected, where + "skipped dispatch without flush, round " + std::to_string(round + 1) + ": " + std::to_string(skippedUnordered) + " joined a run, expected " + std::to_string(disjointExpected));
                for (const auto [movedFirst, conflict] : std::array<std::pair<bool, bool>, 3>{{{true, true}, {true, false}, {false, false}}}) {
                    const auto [movedJoined, movedHits, movedAttempts] = MovedDispatchInRun(movedFirst, conflict, queue0);
                    movedChecked += movedHits;
                    movedTried += movedAttempts;
                    const auto movedExpected = conflict ? 0u : disjointExpected;
                    if (conflict || movedHits != 0) check(movedJoined == movedExpected, where + (conflict ? "dispatch over a moved dispatch's buffer" : "dispatch disjoint from a moved dispatch") + ", round " + std::to_string(round + 1) + ": " + std::to_string(movedJoined) + " joined a run, expected " + std::to_string(movedExpected));
                }
            }
        }
        if (movedTried != 0) check(movedChecked != 0, "moved dispatch overlap test did not exercise a moved dispatch");
        std::printf("dispatch overlap: %s\n", writes ? "unordered dispatches writing one buffer ran in one run, each keeping its own data" : off ? "no unordered dispatch joined a run with APS5_NO_DISPATCH_OVERLAP" : "unordered dispatches of distinct builds ran in one run, results kept");

        LibcRunShutdown_nid_postfix();
        std::puts("dispatch overlap tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
