#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {

using namespace AgcDriver::GuestMemory;
constexpr std::size_t Unit = 65536;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class Range {
public:
    Range() {
        data = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Unit, Unit));
        Require(data != nullptr, "cannot reserve mapped-copy fixture");
        GuestArena::GuestArenaCommit_nid_postfix(data, 2 * Unit, 0x04, Unit);
        std::memset(data, 0x5b, 2 * Unit);
    }

    ~Range() {
        GuestArena::GuestArenaReset_nid_postfix(data, 2 * Unit);
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(Address(), 2 * Unit);
        GuestArena::GuestArenaRelease_nid_postfix(data, 2 * Unit);
    }

    std::uintptr_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }
    std::byte* Data() const { return data; }

private:
    std::byte* data = nullptr;
};

const Range* resetOnCompare = nullptr;
unsigned resetCompares = 0;

void ResetCompared(std::uint64_t, std::size_t) {
    ++resetCompares;
    if (resetOnCompare != nullptr) GuestArena::GuestArenaReset_nid_postfix(resetOnCompare->Data(), 2 * Unit);
    resetOnCompare = nullptr;
}

unsigned readGuards = 0;
unsigned flushes = 0;

void NoteRead(std::uint64_t, std::size_t) { ++readGuards; }
void NoteFlush(std::uint64_t, std::size_t) { ++flushes; }

void CheckRefusedWaits(std::uint64_t address) {
    struct ResetHooks {
        ~ResetHooks() {
            SetReadGuard(nullptr);
            SetFlushHook(nullptr);
        }
    } reset;
    SetReadGuard(&NoteRead, [](std::uint64_t, std::size_t) { return false; });
    SetFlushHook(&NoteFlush, [](std::uint64_t, std::size_t) { return true; });
    {
        const auto before = ThreadWaitPoints();
        const RefuseWaits scope;
        GuardRead(address, 4);
        try {
            FlushGpuWrites(address, 4);
        } catch (const WouldWait& error) {
            Require(error.Reason() == WaitRefusal::Flush, "the pending flush reported the wrong refusal");
        }
        Require(scope.Refused() == WaitRefusal::Flush, "a pending flush was not refused");
        Require(ThreadWaitPoints() == before && readGuards == 0 && flushes == 0, "the speculative read ran an access hook");
    }
    GuardRead(address, 4);
    FlushGpuWrites(address, 4);
    Require(readGuards == 1 && flushes == 1, "an ordinary read did not run its access hooks");
}

void Check(std::string_view mode) {
    std::array<std::byte, 256> out{};
    if (mode == "boundaries") {
        Require(CopyMapped(0, {}) == Compare::Equal && CopyMapped(std::numeric_limits<std::uintptr_t>::max(), {}) == Compare::Equal, "an empty copy requires mapped memory");
        Require(CopyMapped(0, out) == Compare::Unmapped, "a null source was reported copied");
        Require(CopyMapped(std::numeric_limits<std::uintptr_t>::max() - 7u, out) == Compare::Unmapped, "an overflowing source range was reported copied");
        return;
    }
    Range range;
    Require(Accessible(range.Data(), 2 * Unit), "readable fixture cannot prime the access cache");
    if (mode == "refused-waits") {
        CheckRefusedWaits(range.Address());
        return;
    }
    if (mode == "hooks") {
        SetReadGuard(&NoteRead);
        SetFlushHook(&NoteFlush);
        const auto speculative = CopyMapped(range.Address(), out);
        const auto speculativeReads = readGuards;
        const auto speculativeFlushes = flushes;
        const bool ordinary = GuestCopyIn_nid_no_patch(out.data(), range.Data(), out.size());
        const auto ordinaryReads = readGuards;
        const auto ordinaryFlushes = flushes;
        SetReadGuard(nullptr);
        SetFlushHook(nullptr);
        Require(speculative == Compare::Equal, "a speculative copy with read hooks cannot read valid bytes");
        Require(speculativeReads == 0 && speculativeFlushes == 0, "a speculative mapped copy ran read guards or flushed GPU writes");
        Require(ordinary && ordinaryReads == 1 && ordinaryFlushes == 1, "an ordinary checked copy lost its read preparation");
        return;
    }
    if (mode == "compare-reset") {
        std::array<std::byte, 256> expected{};
        expected.fill(std::byte{0x5b});
        Require(CompareMapped(range.Address(), expected) == Compare::Equal, "a committed range did not compare equal");
        resetOnCompare = &range;
        SetCompareMappedHook(&ResetCompared);
        errno = E2BIG;
        const auto raced = CompareMapped(range.Address(), expected);
        SetCompareMappedHook(nullptr);
        Require(resetCompares == 1, "the compare did not reach the reset hook");
        Require(raced == Compare::Unmapped, "a range reset during its compare was not reported unmapped");
        Require(errno == E2BIG, "a compare over a reset range changed errno");
        return;
    }
    if (mode == "compare-differs") {
        std::array<std::byte, 256> expected{};
        expected.fill(std::byte{0x5b});
        expected.back() = std::byte{0x5c};
        Require(CompareMapped(range.Address() + Unit - 128u, expected) == Compare::Differs, "a last-byte difference across two committed units was missed");
        expected.back() = std::byte{0x5b};
        Require(CompareMapped(range.Address() + Unit - 128u, expected) == Compare::Equal, "equal bytes across two committed units compared unequal");
        return;
    }
    if (mode == "compare-prefix") {
        GuestArena::GuestArenaReset_nid_postfix(range.Data() + Unit, Unit);
        std::array<std::byte, 256> expected{};
        expected.fill(std::byte{0x5b});
        Require(CompareMapped(range.Address() + Unit - 128u, expected) == Compare::Unmapped, "an equal prefix before a reset unit was not reported unmapped");
        expected.front() = std::byte{0x5c};
        Require(CompareMapped(range.Address() + Unit - 128u, expected) == Compare::Differs, "a difference before a reset unit was reported unmapped");
        return;
    }
    if (mode == "reset") {
        GuestArena::GuestArenaReset_nid_postfix(range.Data(), 2 * Unit);
        errno = E2BIG;
        Require(CopyMapped(range.Address(), out) == Compare::Unmapped, "a reset source was reported copied through cached readable pages");
        Require(errno == E2BIG, "a failed speculative copy changed errno");
        return;
    }
    if (mode == "partial") {
        GuestArena::GuestArenaReset_nid_postfix(range.Data() + Unit, Unit);
        errno = E2BIG;
        Require(CopyMapped(range.Address() + Unit - 128u, out) == Compare::Unmapped, "a partly reset source was reported fully copied");
        Require(errno == E2BIG, "a partial speculative copy changed errno");
        return;
    }
    if (mode == "reuse") {
        GuestArena::GuestArenaReset_nid_postfix(range.Data(), 2 * Unit);
        GuestArena::GuestArenaCommit_nid_postfix(range.Data(), 2 * Unit, 0x04, Unit);
        std::memset(range.Data(), 0x6c, 2 * Unit);
        Require(CopyMapped(range.Address(), out) == Compare::Equal, "a recommitted source cannot be copied");
        Require(std::all_of(out.begin(), out.end(), [](std::byte byte) { return byte == std::byte{0x6c}; }), "a recommitted source returned old bytes");
        return;
    }
    Require(mode == "valid", "unknown mapped-copy fixture mode");
    errno = E2BIG;
    Require(CopyMapped(range.Address() + Unit - 128u, out) == Compare::Equal, "a readable source crossing an arena unit cannot be copied");
    Require(std::all_of(out.begin(), out.end(), [](std::byte byte) { return byte == std::byte{0x5b}; }), "a readable source returned different bytes");
    Require(errno == E2BIG, "a successful speculative copy changed errno");
}

}

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "mapped-copy fixture requires a mode");
        Check(argv[1]);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
