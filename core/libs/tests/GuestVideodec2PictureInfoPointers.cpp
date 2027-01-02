#include "prx/libSceVideodec2/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "H264Fixture.hpp"
#include "HevcFixture.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace SceVideodec2;

static_assert(offsetof(AvcPictureInfo, isValid) == 8);
static_assert(offsetof(OutputInfo, frameBuffer) == 0x20 && offsetof(OutputInfo, frameBufferSize) == 0x28);

namespace {

constexpr int PointerError = static_cast<int>(0x811D0102u);
constexpr int SizeError = static_cast<int>(0x811D0101u);
constexpr int BufferError = static_cast<int>(0x811D0107u);
constexpr int AlignmentError = static_cast<int>(0x811D0108u);
constexpr int CountError = static_cast<int>(0x811D010Fu);

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<typename TCall>
void RequireGuestFault(TCall call, const char* name) {
    errno = 71;
    try {
        call();
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        Require(message.starts_with(name) && message.find("faults on") != std::string::npos, "picture getter fault message");
        Require(errno == 71, "picture getter fault mutated errno");
        return;
    }
    throw std::runtime_error("picture getter accepted an unreadable or unwritable pointer");
}

OutputInfo ValidOutput() {
    OutputInfo output{sizeof(OutputInfo)};
    output.frameBuffer = reinterpret_cast<void*>(0x100000);
    output.frameBufferSize = 0x10000;
    output.pictureCount = 0;
    return output;
}

void CheckNullAndMappedErrors() {
    AvcPictureInfo avc{sizeof(AvcPictureInfo)};
    avc.isValid = true;
    auto output = ValidOutput();
    Require(sceVideodec2GetPictureInfo_nid_postfix(nullptr, &avc, nullptr) == PointerError && !avc.isValid, "null generic output");
    avc.isValid = true;
    Require(sceVideodec2GetAvcPictureInfo_nid_postfix(&output, nullptr, nullptr) == PointerError, "null AVC destination");
    avc.isValid = true;
    Require(sceVideodec2GetAvcPictureInfo_nid_postfix(&output, &avc, nullptr) == CountError && !avc.isValid, "mapped AVC count error");
    OutputInfo shortOutput{0x30};
    shortOutput.frameBuffer = output.frameBuffer;
    shortOutput.frameBufferSize = output.frameBufferSize;
    shortOutput.pictureCount = 0;
    avc = {sizeof(AvcPictureInfo)};
    avc.isValid = true;
    Require(sceVideodec2GetHevcPictureInfo_nid_postfix(&shortOutput, reinterpret_cast<HevcPictureInfo*>(&avc)) == CountError && !avc.isValid, "0x30 HEVC output");
    Vp9PictureInfo vp9{sizeof(Vp9PictureInfo)};
    vp9.isValid = true;
    Require(sceVideodec2GetVp9PictureInfo_nid_postfix(&output, &vp9) == CountError && !vp9.isValid, "mapped VP9 count error");
    output.thisSize = 0x28;
    avc.isValid = true;
    Require(sceVideodec2GetPictureInfo_nid_postfix(&output, &avc, nullptr) == SizeError && !avc.isValid, "undersized generic output");
}

void CheckUnmappedPointers() {
    auto output = ValidOutput();
    AvcPictureInfo avc{sizeof(AvcPictureInfo)};
    HevcPictureInfo hevc{sizeof(HevcPictureInfo)};
    Vp9PictureInfo vp9{sizeof(Vp9PictureInfo)};
    auto* unmappedOutput = reinterpret_cast<OutputInfo*>(std::uintptr_t{0x10});
    auto* unmappedAvc = reinterpret_cast<AvcPictureInfo*>(std::uintptr_t{0x10});
    auto* unmappedHevc = reinterpret_cast<HevcPictureInfo*>(std::uintptr_t{0x10});
    auto* unmappedVp9 = reinterpret_cast<Vp9PictureInfo*>(std::uintptr_t{0x10});
    RequireGuestFault([&] { sceVideodec2GetPictureInfo_nid_postfix(unmappedOutput, &avc, nullptr); }, "sceVideodec2GetPictureInfo_nid_postfix");
    RequireGuestFault([&] { sceVideodec2GetAvcPictureInfo_nid_postfix(unmappedOutput, &avc, nullptr); }, "sceVideodec2GetAvcPictureInfo_nid_postfix");
    RequireGuestFault([&] { sceVideodec2GetHevcPictureInfo_nid_postfix(unmappedOutput, &hevc); }, "sceVideodec2GetHevcPictureInfo_nid_postfix");
    RequireGuestFault([&] { sceVideodec2GetVp9PictureInfo_nid_postfix(unmappedOutput, &vp9); }, "sceVideodec2GetVp9PictureInfo_nid_postfix");
    RequireGuestFault([&] { sceVideodec2GetPictureInfo_nid_postfix(&output, unmappedAvc, nullptr); }, "sceVideodec2GetPictureInfo_nid_postfix");
    RequireGuestFault([&] { sceVideodec2GetAvcPictureInfo_nid_postfix(&output, unmappedAvc, nullptr); }, "sceVideodec2GetAvcPictureInfo_nid_postfix");
    RequireGuestFault([&] { sceVideodec2GetHevcPictureInfo_nid_postfix(&output, unmappedHevc); }, "sceVideodec2GetHevcPictureInfo_nid_postfix");
    RequireGuestFault([&] { sceVideodec2GetVp9PictureInfo_nid_postfix(&output, unmappedVp9); }, "sceVideodec2GetVp9PictureInfo_nid_postfix");
    RequireGuestFault([&] { sceVideodec2GetPictureInfo_nid_postfix(&output, &avc, unmappedAvc); }, "sceVideodec2GetPictureInfo_nid_postfix");
    RequireGuestFault([&] { sceVideodec2GetAvcPictureInfo_nid_postfix(&output, &avc, unmappedAvc); }, "sceVideodec2GetAvcPictureInfo_nid_postfix");
}

void CheckReadOnlySecondDestination(const OutputInfo& output, AvcPictureInfo* readOnly) {
    AvcPictureInfo first{sizeof(AvcPictureInfo)};
    first.isValid = true;
    RequireGuestFault([&] { sceVideodec2GetPictureInfo_nid_postfix(&output, &first, readOnly); }, "sceVideodec2GetPictureInfo_nid_postfix");
    Require(first.isValid && readOnly->isValid, "read-only second picture info cleared a validity word");
    RequireGuestFault([&] { sceVideodec2GetAvcPictureInfo_nid_postfix(&output, &first, readOnly); }, "sceVideodec2GetAvcPictureInfo_nid_postfix");
    Require(first.isValid && readOnly->isValid, "read-only second AVC picture info cleared a validity word");
}

void CheckReadOnlyDestination() {
    auto output = ValidOutput();
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const auto page = static_cast<std::size_t>(info.dwPageSize);
    void* memory = VirtualAlloc(nullptr, page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(memory != nullptr, "allocate read-only picture info page");
    auto* avc = static_cast<AvcPictureInfo*>(memory);
    *avc = {sizeof(AvcPictureInfo)};
    avc->isValid = true;
    DWORD previous = 0;
    Require(VirtualProtect(memory, page, PAGE_READONLY, &previous), "protect picture info page");
    RequireGuestFault([&] { sceVideodec2GetAvcPictureInfo_nid_postfix(&output, avc, nullptr); }, "sceVideodec2GetAvcPictureInfo_nid_postfix");
    Require(avc->isValid, "read-only picture info was mutated");
    CheckReadOnlySecondDestination(output, avc);
    Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous), "restore picture info page");
    Require(VirtualFree(memory, 0, MEM_RELEASE), "release picture info page");
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* memory = mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memory != MAP_FAILED, "allocate read-only picture info page");
    auto* avc = static_cast<AvcPictureInfo*>(memory);
    *avc = {sizeof(AvcPictureInfo)};
    avc->isValid = true;
    Require(mprotect(memory, page, PROT_READ) == 0, "protect picture info page");
    RequireGuestFault([&] { sceVideodec2GetAvcPictureInfo_nid_postfix(&output, avc, nullptr); }, "sceVideodec2GetAvcPictureInfo_nid_postfix");
    Require(avc->isValid, "read-only picture info was mutated");
    CheckReadOnlySecondDestination(output, avc);
    Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0, "restore picture info page");
    Require(munmap(memory, page) == 0, "release picture info page");
#endif
}

void CheckPartialPictureWrite() {
    const DecoderConfigInfo config{sizeof(DecoderConfigInfo), 0, 1, 1, 0, static_cast<std::int32_t>(H264Fixture::Width), static_cast<std::int32_t>(H264Fixture::Height), 4, 1};
    DecoderMemoryInfo memory{sizeof(DecoderMemoryInfo)};
    Require(sceVideodec2QueryDecoderMemoryInfo_nid_postfix(&config, &memory) == 0, "query decoder memory");
    std::uint64_t handle = 0;
    Require(sceVideodec2CreateDecoder_nid_postfix(&config, &memory, &handle) == 0, "create decoder");
    std::vector<std::uint8_t> storage;
    const auto buffer = HevcFixture::AlignedFrameStorage(storage, memory.maxFrameBufferSize, memory.frameBufferAlignment);
    FrameBuffer frame{sizeof(FrameBuffer), buffer.data(), buffer.size(), false};
    OutputInfo output{sizeof(OutputInfo)};
    InputData input{sizeof(InputData), nullptr, 0, 0, 0, 0};
    for (const auto& unit : H264Fixture::accessUnits(false)) {
        input.auData = unit.data();
        input.auSize = unit.size();
        Require(sceVideodec2Decode_nid_postfix(handle, &input, &frame, &output) == 0, "decode access unit");
        if (output.isValid) break;
    }
    if (!output.isValid) Require(sceVideodec2Flush_nid_postfix(handle, &frame, &output) == 0 && output.isValid, "flush produced no picture");
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const auto page = static_cast<std::size_t>(info.dwPageSize);
    void* memoryPages = VirtualAlloc(nullptr, 2 * page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(memoryPages != nullptr, "allocate straddling picture info pages");
    auto* avc = reinterpret_cast<AvcPictureInfo*>(static_cast<std::uint8_t*>(memoryPages) + page - 16);
    *avc = {sizeof(AvcPictureInfo)};
    avc->isValid = true;
    DWORD previous = 0;
    Require(VirtualProtect(static_cast<std::uint8_t*>(memoryPages) + page, page, PAGE_READONLY, &previous), "protect straddling picture info tail");
    RequireGuestFault([&] { sceVideodec2GetAvcPictureInfo_nid_postfix(&output, avc, nullptr); }, "sceVideodec2GetAvcPictureInfo_nid_postfix");
    Require(!avc->isValid, "partial picture write left isValid set");
    Require(VirtualProtect(static_cast<std::uint8_t*>(memoryPages) + page, page, PAGE_READWRITE, &previous), "restore straddling picture info tail");
    Require(VirtualFree(memoryPages, 0, MEM_RELEASE), "release straddling picture info pages");
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* memoryPages = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memoryPages != MAP_FAILED, "allocate straddling picture info pages");
    auto* avc = reinterpret_cast<AvcPictureInfo*>(static_cast<std::uint8_t*>(memoryPages) + page - 16);
    *avc = {sizeof(AvcPictureInfo)};
    avc->isValid = true;
    Require(mprotect(static_cast<std::uint8_t*>(memoryPages) + page, page, PROT_READ) == 0, "protect straddling picture info tail");
    RequireGuestFault([&] { sceVideodec2GetAvcPictureInfo_nid_postfix(&output, avc, nullptr); }, "sceVideodec2GetAvcPictureInfo_nid_postfix");
    Require(!avc->isValid, "partial picture write left isValid set");
    Require(mprotect(static_cast<std::uint8_t*>(memoryPages) + page, page, PROT_READ | PROT_WRITE) == 0, "restore straddling picture info tail");
    Require(munmap(memoryPages, 2 * page) == 0, "release straddling picture info pages");
#endif
    Require(sceVideodec2DeleteDecoder_nid_postfix(handle) == 0, "delete decoder");
}

void CheckPartialOutputInfo() {
    AvcPictureInfo avc{sizeof(AvcPictureInfo)};
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const auto page = static_cast<std::size_t>(info.dwPageSize);
    void* memoryPages = VirtualAlloc(nullptr, 2 * page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(memoryPages != nullptr, "allocate straddling OutputInfo pages");
    auto* raw = static_cast<std::uint8_t*>(memoryPages) + page - offsetof(OutputInfo, frameBufferSize);
    const std::uint64_t thisSize = sizeof(OutputInfo);
    std::memcpy(raw, &thisSize, sizeof(thisSize));
    void* misaligned = reinterpret_cast<void*>(0x100001);
    std::memcpy(raw + offsetof(OutputInfo, frameBuffer), &misaligned, sizeof(misaligned));
    DWORD previous = 0;
    Require(VirtualProtect(static_cast<std::uint8_t*>(memoryPages) + page, page, PAGE_NOACCESS, &previous), "protect straddling OutputInfo tail");
    avc.isValid = true;
    Require(sceVideodec2GetAvcPictureInfo_nid_postfix(reinterpret_cast<OutputInfo*>(raw), &avc, nullptr) == AlignmentError && !avc.isValid, "partly readable OutputInfo lost the alignment error");
    void* empty = nullptr;
    Require(VirtualProtect(static_cast<std::uint8_t*>(memoryPages) + page, page, PAGE_READWRITE, &previous), "restore straddling OutputInfo tail");
    std::memcpy(raw + offsetof(OutputInfo, frameBuffer), &empty, sizeof(empty));
    Require(VirtualProtect(static_cast<std::uint8_t*>(memoryPages) + page, page, PAGE_NOACCESS, &previous), "reprotect straddling OutputInfo tail");
    avc.isValid = true;
    Require(sceVideodec2GetAvcPictureInfo_nid_postfix(reinterpret_cast<OutputInfo*>(raw), &avc, nullptr) == BufferError && !avc.isValid, "partly readable OutputInfo lost the null buffer error");
    Require(VirtualProtect(static_cast<std::uint8_t*>(memoryPages) + page, page, PAGE_READWRITE, &previous), "restore straddling OutputInfo pages");
    Require(VirtualFree(memoryPages, 0, MEM_RELEASE), "release straddling OutputInfo pages");
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* memoryPages = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memoryPages != MAP_FAILED, "allocate straddling OutputInfo pages");
    auto* raw = static_cast<std::uint8_t*>(memoryPages) + page - offsetof(OutputInfo, frameBufferSize);
    const std::uint64_t thisSize = sizeof(OutputInfo);
    std::memcpy(raw, &thisSize, sizeof(thisSize));
    void* misaligned = reinterpret_cast<void*>(0x100001);
    std::memcpy(raw + offsetof(OutputInfo, frameBuffer), &misaligned, sizeof(misaligned));
    Require(mprotect(static_cast<std::uint8_t*>(memoryPages) + page, page, PROT_NONE) == 0, "protect straddling OutputInfo tail");
    avc.isValid = true;
    Require(sceVideodec2GetAvcPictureInfo_nid_postfix(reinterpret_cast<OutputInfo*>(raw), &avc, nullptr) == AlignmentError && !avc.isValid, "partly readable OutputInfo lost the alignment error");
    void* empty = nullptr;
    Require(mprotect(static_cast<std::uint8_t*>(memoryPages) + page, page, PROT_READ | PROT_WRITE) == 0, "restore straddling OutputInfo tail");
    std::memcpy(raw + offsetof(OutputInfo, frameBuffer), &empty, sizeof(empty));
    Require(mprotect(static_cast<std::uint8_t*>(memoryPages) + page, page, PROT_NONE) == 0, "reprotect straddling OutputInfo tail");
    avc.isValid = true;
    Require(sceVideodec2GetAvcPictureInfo_nid_postfix(reinterpret_cast<OutputInfo*>(raw), &avc, nullptr) == BufferError && !avc.isValid, "partly readable OutputInfo lost the null buffer error");
    Require(mprotect(static_cast<std::uint8_t*>(memoryPages) + page, page, PROT_READ | PROT_WRITE) == 0, "restore straddling OutputInfo pages");
    Require(munmap(memoryPages, 2 * page) == 0, "release straddling OutputInfo pages");
#endif
}

}

int main() {
    try {
        CheckNullAndMappedErrors();
        CheckUnmappedPointers();
        CheckReadOnlyDestination();
        CheckPartialPictureWrite();
        CheckPartialOutputInfo();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
