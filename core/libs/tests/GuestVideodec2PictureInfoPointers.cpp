#include "prx/libSceVideodec2/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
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

namespace {

constexpr int PointerError = static_cast<int>(0x811D0102u);
constexpr int SizeError = static_cast<int>(0x811D0101u);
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
    Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0, "restore picture info page");
    Require(munmap(memory, page) == 0, "release picture info page");
#endif
}

}

int main() {
    try {
        CheckNullAndMappedErrors();
        CheckUnmappedPointers();
        CheckReadOnlyDestination();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
