#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <sys/mman.h>
#include <unistd.h>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace GuestWriteWatch;

constexpr std::size_t Block = 65536;
constexpr std::size_t Page = 4096;
std::atomic<unsigned> notices{0};
std::atomic<unsigned> lastReason{0};

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void Sink(std::uintptr_t, std::uintptr_t, unsigned reason) {
    lastReason.store(reason, std::memory_order_relaxed);
    notices.fetch_add(1, std::memory_order_relaxed);
}

struct Region {
    explicit Region(std::size_t bytes) : bytes(bytes) {
        base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block));
        Require(base != nullptr, "cannot reserve guest memory");
        GuestArena::GuestArenaCommit_nid_postfix(base, bytes, 0x04u, bytes);
        std::memset(base, 0x11, bytes);
    }

    ~Region() {
        GuestWriteWatchDisarmWrites_nid_postfix(Address(), bytes);
        GuestArena::GuestArenaReset_nid_postfix(base, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(base, bytes);
    }

    std::uintptr_t Address(std::size_t page = 0) const {
        return reinterpret_cast<std::uintptr_t>(base) + page * Page;
    }

    std::uint8_t* base = nullptr;
    std::size_t bytes = 0;
};

void CheckQuiet() {
    Region region(Block);
    bool installed = true;
    bool everArmed = true;
    std::size_t registered = 1;
    std::size_t quiet = 1;
    {
        const GuestArena::HostWrite write(region.base, 16);
        const GuestArena::KernelWrite kernel(region.base + 64, 16);
        GuestWriteWatchWriteTrapState_nid_no_patch(&installed, &everArmed, &registered, &quiet);
        Require(!installed && !everArmed && registered == 0u && quiet == 1u, "brackets before any arm installed the trap handler or registered their range");
    }
    Require(!GuestWriteWatchWritesArmed_nid_postfix(region.Address(), Page), "a page reads as armed before any arm");
    {
        const GuestArena::KernelWrite kernel(region.base, 16);
        Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 0u, "the first arm protected a page while a kernel write that began before it was open");
        if (GuestWriteWatchWriteTrapsAvailable_nid_postfix() && GuestWriteWatchArmWrites_nid_postfix(region.Address(4), Page) == 0u) Require(false, "a kernel write held open over one page kept another page from being armed");
    }
}

void CheckArm() {
    Region region(Block);
    const auto armed = GuestWriteWatchArmWrites_nid_postfix(region.Address(), 2 * Page);
    if (armed == 0u) {
        std::puts("linux write traps: arming refused (the read-trap protection tracker does not cover this memory)");
        throw std::runtime_error("skip");
    }
    Require(armed == 2u, "two pages were not armed: " + std::to_string(armed));
    Require(GuestWriteWatchWritesArmed_nid_postfix(region.Address(), 2 * Page), "armed pages do not read as armed");
    const auto before = notices.load();
    region.base[Page + 8] = 7;
    Require(notices.load() == before + 1u && lastReason.load() == GuestWriteTrapTitle, "a title store into an armed page did not notify once");
    Require(region.base[Page + 8] == 7, "the trapped store did not land");
    Require(!GuestWriteWatchWritesArmed_nid_postfix(region.Address(), 2 * Page), "the fired run still reads as armed");
    region.base[Page + 9] = 8;
    Require(notices.load() == before + 1u, "a second store into the open run notified again");
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), 2 * Page) == 2u, "the run was not armed again");
    char path[] = "/tmp/aps5-linux-write-trapsXXXXXX";
    const int descriptor = ::mkstemp(path);
    Require(descriptor >= 0, "cannot create the test file");
    std::uint8_t pattern[64];
    for (std::size_t at = 0; at < sizeof(pattern); ++at) pattern[at] = static_cast<std::uint8_t>(at * 5u + 1u);
    Require(::write(descriptor, pattern, sizeof(pattern)) == static_cast<ssize_t>(sizeof(pattern)), "cannot fill the test file");
    Require(::lseek(descriptor, 0, SEEK_SET) == 0, "cannot rewind the test file");
    const auto raw = ::read(descriptor, region.base, sizeof(pattern));
    Require(raw < 0 && errno == EFAULT, "an unbracketed read() into an armed page did not fail with EFAULT, so the hazard the bracket guards against is gone");
    Require(::lseek(descriptor, 0, SEEK_SET) == 0, "cannot rewind the test file");
    {
        const GuestArena::KernelWrite kernel(region.base, sizeof(pattern));
        Require(::read(descriptor, region.base, sizeof(pattern)) == static_cast<ssize_t>(sizeof(pattern)), "a bracketed read() into an armed page failed");
    }
    Require(std::memcmp(region.base, pattern, sizeof(pattern)) == 0, "the bracketed read did not land its bytes");
    ::close(descriptor);
    ::unlink(path);
}

}

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::invalid_argument("expected one mode");
        const std::string_view mode(argv[1]);
        if (mode == "quiet") {
            CheckQuiet();
            std::puts("linux write trap quiet tests passed");
            return 0;
        }
        GuestWriteWatchSetWriteTrapSink_nid_postfix(&Sink);
        if (mode == "arm") CheckArm();
        else throw std::invalid_argument("unknown mode");
        std::puts("linux write trap tests passed");
        return 0;
    } catch (const std::exception& error) {
        if (std::string_view(error.what()) == "skip") return 77;
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
