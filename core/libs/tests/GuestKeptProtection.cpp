#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#if defined(__linux__)
#include <fstream>
#include <system_error>
#include <sys/mman.h>
#endif

namespace {

constexpr std::size_t Block = 0x10000;
constexpr std::size_t Bytes = 64 * Block;
constexpr int EveryRight = 0x33;
constexpr int CardReads = 0x12;
constexpr int EveryoneReads = 0x11;

using RangePointer = std::shared_ptr<const GuestAllocations::Range>;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("kept protection: " + message);
}

class Mapping {
public:
    explicit Mapping(int protection) {
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, Bytes, Block, 0, &physical) == 0, "cannot allocate direct memory");
        Require(sceKernelMapDirectMemory(&mapped, Bytes, protection, 0, physical, Block) == 0, "cannot map direct memory");
    }
    ~Mapping() {
        sceKernelMunmap(Address(), Bytes);
        sceKernelReleaseDirectMemory(physical, Bytes);
    }
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;

    std::uint64_t Address(std::size_t offset = 0) const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(mapped)) + offset; }

    void Protect(std::size_t offset, std::size_t bytes, int protection) const {
        Require(sceKernelMprotect(static_cast<const std::byte*>(mapped) + offset, bytes, protection) == 0, "a protection change failed");
    }

    RangePointer Range(std::size_t offset = 0) const {
        const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(Address(offset)), false);
        Require(range != nullptr, "mapped memory is not registered");
        return range;
    }

    int Protection(std::size_t offset) const {
        int protection = -1;
        Require(sceKernelQueryMemoryProtection(static_cast<std::byte*>(mapped) + offset, nullptr, nullptr, &protection) == 0, "mapped memory has no protection");
        return protection;
    }

    void Store(std::size_t offset, std::uint32_t value) const {
        auto& word = *reinterpret_cast<volatile std::uint32_t*>(static_cast<std::byte*>(mapped) + offset);
        word = value;
        Require(word == value, "a store after a protection change was lost");
    }

private:
    std::int64_t physical = 0;
    void* mapped = nullptr;
};

bool SameRights(const GuestAllocations::Range& range, bool readable, bool writable, bool gpu, bool gpuWritable) {
    return range.readable == readable && range.writable == writable && range.gpu == gpu && range.gpuWritable == gpuWritable;
}

void TheCardsWriteRightGoesWithoutAWait() {
    const Mapping mapping(EveryRight);
    const auto held = mapping.Range();
    Require(held->bytes == Bytes, "one mapping is registered as several ranges");
    mapping.Protect(0, 16 * Block, CardReads);
    Require(mapping.Range() == held && mapping.Range(16 * Block) == held, "taking the card's write right away replaced the range");
    Require(mapping.Protection(0) == 0x13 && mapping.Protection(16 * Block - 1) == 0x13 && mapping.Protection(16 * Block) == EveryRight, "a query does not see the new protection");
    mapping.Store(0, 1);
    mapping.Protect(0, 16 * Block, EveryRight);
    Require(mapping.Range() == held && mapping.Protection(0) == EveryRight, "giving the card's write right back replaced the range");
    mapping.Protect(Block, Block, EveryRight);
    Require(mapping.Range(Block) == held, "a protection change without any difference replaced the range");
}

void AHostRightReplacesTheRange() {
    const Mapping mapping(EveryRight);
    mapping.Protect(0, Block, EveryoneReads);
    Require(mapping.Range()->bytes == Block && SameRights(*mapping.Range(), true, false, true, false), "a read-only part keeps its old rights");
    Require(mapping.Range(Block)->bytes == Bytes - Block && SameRights(*mapping.Range(Block), true, true, true, true), "the rest of a mapping lost its rights");
    mapping.Protect(0, Bytes, CardReads);
    Require(SameRights(*mapping.Range(), true, true, true, false), "a part that was read-only did not get its rights back");
    mapping.Store(0, 2);
    mapping.Store(Bytes - Block, 3);
    Require(mapping.Protection(0) == 0x13 && mapping.Protection(Bytes - Block) == 0x13, "a query does not see a protection over several ranges");
}

void ANewWriteRightOfTheCardIsRegistered() {
    const Mapping mapping(CardReads);
    Require(SameRights(*mapping.Range(), true, true, true, false), "a mapping that the card only reads is registered with other rights");
    mapping.Protect(0, Block, EveryRight);
    Require(SameRights(*mapping.Range(), true, true, true, true) && SameRights(*mapping.Range(Block), true, true, true, false), "a new write right of the card is not registered");
}

void TheCardLosesEveryRight() {
    const Mapping mapping(EveryRight);
    mapping.Protect(0, Block, 0x03);
    Require(SameRights(*mapping.Range(), true, true, false, false), "memory that the card may no longer read is still registered for it");
}

#if defined(__linux__)
bool HostWritable(std::uint64_t address) {
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        std::uint64_t begin = 0;
        std::uint64_t end = 0;
        char rights[5] = {};
        if (std::sscanf(line.c_str(), "%" SCNx64 "-%" SCNx64 " %4s", &begin, &end, rights) == 3 && address >= begin && address < end) return rights[1] == 'w';
    }
    return false;
}

void AFailedChangeRecordsNothingAndIsNotKeptLater() {
    const Mapping mapping(EveryRight);
    Require(sceKernelMunmap(mapping.Address(Block), Block) == 0, "cannot unmap a part of the mapping");
    mapping.Protect(2 * Block, Bytes - 2 * Block, EveryoneReads);
    Require(::munmap(reinterpret_cast<void*>(mapping.Address(Bytes - Block)), Block) == 0, "cannot cut a hole into the mapping's host pages");
    bool failed = false;
    try {
        failed = sceKernelMprotect(reinterpret_cast<const void*>(mapping.Address()), Bytes, CardReads) != 0;
    } catch (const std::system_error&) {
        failed = true;
    }
    Require(failed, "a protection change over a hole in the host pages succeeded");
    Require(HostWritable(mapping.Address(2 * Block)), "the failed change did not give the pages before the hole the host's write right");
    Require(mapping.Protection(0) == EveryRight, "a failed change recorded the new protection for a part whose host rights it kept");
    mapping.Protect(2 * Block, Block, EveryoneReads);
    Require(!HostWritable(mapping.Address(2 * Block)), "a change back to the recorded protection after a failed change left the host's write right on the pages");
    const auto repaired = mapping.Range(2 * Block);
    mapping.Protect(2 * Block, Block, EveryoneReads);
    Require(mapping.Range(2 * Block) == repaired, "a change without any difference after a repaired one replaced the range");
    mapping.Protect(3 * Block, Block, EveryoneReads);
    Require(!HostWritable(mapping.Address(3 * Block)), "a change back to the recorded protection next to one made after a failed change left the host's write right on the pages");
}
#endif

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_PIN_WAIT_MS", "300");
#else
    setenv("APS5_PIN_WAIT_MS", "300", 1);
#endif
    try {
        TheCardsWriteRightGoesWithoutAWait();
        AHostRightReplacesTheRange();
        ANewWriteRightOfTheCardIsRegistered();
        TheCardLosesEveryRight();
#if defined(__linux__)
        AFailedChangeRecordsNothingAndIsNotKeptLater();
#endif
        std::puts("kept protection tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
