#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc AudioDecoder::ParseResult constructor check failed at line %u\n", location.line());
    std::abort();
}

struct ReadOnlyPage {
    void* address = nullptr;
    std::size_t size = 0;

    ReadOnlyPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        address = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(address != nullptr);
        std::memset(address, 0x77, size);
        DWORD oldProtect = 0;
        Require(VirtualProtect(address, size, PAGE_READONLY, &oldProtect) != 0);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        address = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(address != MAP_FAILED);
        std::memset(address, 0x77, size);
        Require(mprotect(address, size, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(address, 0, MEM_RELEASE);
#else
        munmap(address, size);
#endif
    }
};

struct Frame {
    const void* const* vtable;
};

Frame* deleted = nullptr;

void APS5_VABI CompleteDestructor(Frame*) { std::abort(); }
void APS5_VABI DeletingDestructor(Frame* frame) { deleted = frame; }

const void* const frameVtable[] = {reinterpret_cast<const void*>(&CompleteDestructor), reinterpret_cast<const void*>(&DeletingDestructor)};

void Construct(WebRtcAudioDecoderParseResult* result, std::uint32_t timestamp, std::int32_t priority, void** frame) {
    _ZN6webrtc12AudioDecoder11ParseResultC1EjiNSt8__sce_v210unique_ptrINS0_17EncodedAudioFrameENS2_14default_deleteIS4_EEEE_nid_postfix(result, timestamp, priority, frame);
}

template<typename TCall>
bool ThrowsInvalid(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

#ifdef _WIN32
constexpr std::size_t OwnedBlockBytes = 0x10000;
unsigned char* ownedBlock = nullptr;
std::uintptr_t probeAt = 0;
std::int32_t armProbes = 0;
std::int32_t armedProbes = 0;

bool ArmOwnedBlock() {
    std::uint64_t word = 0;
    return GuestArena::GuestArenaArmOwned_nid_no_patch(reinterpret_cast<std::uintptr_t>(ownedBlock), OwnedBlockBytes, &word, 1, 1);
}

void ProbeArm(std::uintptr_t address, std::size_t) {
    if (address != probeAt) return;
    ++armProbes;
    if (ArmOwnedBlock()) ++armedProbes;
}

void HeldWrites() {
    if (!GuestArena::GuestArenaWriteWatched_nid_postfix()) return;
    ownedBlock = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(OwnedBlockBytes, OwnedBlockBytes));
    Require(ownedBlock != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(ownedBlock, OwnedBlockBytes, PAGE_READWRITE, OwnedBlockBytes);
    auto* result = reinterpret_cast<WebRtcAudioDecoderParseResult*>(ownedBlock + 64);
    std::memset(result, 0xCD, sizeof(*result));
    Frame frame{frameVtable};
    void* owner = &frame;
    Require(ArmOwnedBlock());
    probeAt = reinterpret_cast<std::uintptr_t>(&owner);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ProbeArm);
    Construct(result, 5, 2, &owner);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(armProbes > 0 && armedProbes == 0);
    Require(result->timestamp == 5 && result->priority == 2 && result->frame == &frame && owner == nullptr);
    GuestArena::GuestArenaReset_nid_postfix(ownedBlock, OwnedBlockBytes);
    GuestArena::GuestArenaRelease_nid_postfix(ownedBlock, OwnedBlockBytes);
    ownedBlock = nullptr;
}
#endif

}

int main() {
    errno = 71;
    Frame frame{frameVtable};
    void* owner = &frame;
    WebRtcAudioDecoderParseResult result;
    std::memset(&result, 0xCD, sizeof(result));
    Construct(&result, 0xFFFFFFF0u, 1, &owner);
    Require(result.timestamp == 0xFFFFFFF0u && result.priority == 1 && result.frame == &frame);
    Require(owner == nullptr);
    _ZN6webrtc12AudioDecoder11ParseResultD1Ev_nid_postfix(&result);
    Require(deleted == &frame);

    void* empty = nullptr;
    std::memset(&result, 0xCD, sizeof(result));
    Construct(&result, 7, -3, &empty);
    Require(result.timestamp == 7 && result.priority == -3 && result.frame == nullptr && empty == nullptr);

    void* self = &frame;
    std::memset(&result, 0xCD, sizeof(result));
    result.frame = &frame;
    Construct(&result, 9, 0, reinterpret_cast<void**>(&result.frame));
    Require(result.timestamp == 9 && result.priority == 0 && result.frame == &frame);
    Require(errno == 71);

    ReadOnlyPage readOnly;
    owner = self;
    std::memset(&result, 0xCD, sizeof(result));
    WebRtcAudioDecoderParseResult untouched;
    std::memset(&untouched, 0xCD, sizeof(untouched));
    Require(ThrowsInvalid([&] { Construct(nullptr, 1, 0, &owner); }));
    Require(ThrowsInvalid([&] { Construct(static_cast<WebRtcAudioDecoderParseResult*>(readOnly.address), 1, 0, &owner); }));
    Require(owner == self);
    Require(ThrowsInvalid([&] { Construct(&result, 1, 0, nullptr); }));
    Require(ThrowsInvalid([&] { Construct(&result, 1, 0, static_cast<void**>(readOnly.address)); }));
    Require(std::memcmp(&result, &untouched, sizeof(result)) == 0);
    Require(errno == 71);

#ifdef _WIN32
    HeldWrites();
#endif

    std::puts("libwebrtc AudioDecoder::ParseResult constructor tests passed");
    return 0;
}
