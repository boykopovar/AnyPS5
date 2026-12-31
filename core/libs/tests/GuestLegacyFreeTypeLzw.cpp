#include "prx/libfreetype/libfreetype.hpp"
#include "prx/libfreetype/include/GuestStream.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>

namespace {

constexpr int InvalidFileFormat = 0x03;
constexpr int InvalidStreamHandle = 0x28;
constexpr int InvalidStreamOperation = 0x55;

struct Counter {
    int allocations = 0;
    int frees = 0;
};

void Require(bool condition) {
    if (!condition) std::abort();
}

void* APS5_VABI Allocate(FreeType::GuestMemoryRec* memory, std::int64_t size) {
    ++static_cast<Counter*>(memory->user)->allocations;
    return std::malloc(static_cast<std::size_t>(size));
}

void* APS5_VABI AllocateOnce(FreeType::GuestMemoryRec* memory, std::int64_t size) {
    Require(!memory->user);
    return memory->user = std::malloc(static_cast<std::size_t>(size));
}

void APS5_VABI Release(FreeType::GuestMemoryRec* memory, void* block) {
    ++static_cast<Counter*>(memory->user)->frees;
    std::free(block);
}

void* APS5_VABI Reallocate(FreeType::GuestMemoryRec*, std::int64_t, std::int64_t size, void* block) {
    return std::realloc(block, static_cast<std::size_t>(size));
}

bool OpenFaults(LegacyFreeType::GuestStreamRec* stream, LegacyFreeType::GuestStreamRec* source) {
    try {
        FT_Stream_OpenLZW_nid_postfix(stream, source);
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    return false;
}

}

int main() {
    std::array<unsigned char, 7> compressed{0x1f, 0x9d, 0x90, 0x41, 0x84, 0x0c, 0x01};
    Counter counter;
    FreeType::GuestMemoryRec memory{&counter, Allocate, Release, Reallocate};
    LegacyFreeType::GuestStreamRec source{};
    source.base = compressed.data();
    source.size = compressed.size();
    source.memory = &memory;
    LegacyFreeType::GuestStreamRec output{};
    Require(FT_Stream_OpenLZW_nid_postfix(&output, &source) == 0);
    Require(output.read != nullptr && output.close != nullptr);
    std::array<unsigned char, 3> decoded{};
    Require(output.read(&output, 0, decoded.data(), decoded.size()) == decoded.size());
    Require(std::memcmp(decoded.data(), "ABC", decoded.size()) == 0);
    std::array<unsigned char, 2> middle{};
    Require(output.read(&output, 1, middle.data(), middle.size()) == middle.size());
    Require(std::memcmp(middle.data(), "BC", middle.size()) == 0);
    std::array<unsigned char, 4> tail{};
    tail.fill(0x55);
    Require(output.read(&output, 2, tail.data(), tail.size()) == 1);
    Require(tail[0] == 'C' && tail[1] == 0x55);
    Require(output.read(&output, 3, tail.data(), tail.size()) == 0);
    output.close(&output);
    Require(counter.allocations > 0 && counter.allocations == counter.frees);

    LegacyFreeType::GuestStreamRec emptySource{};
    emptySource.memory = &memory;
    LegacyFreeType::GuestStreamRec emptyOutput{};
    Require(FT_Stream_OpenLZW_nid_postfix(&emptyOutput, &emptySource) != 0);

    std::array<unsigned char, 3> corrupt{0x00, 0x00, 0x00};
    LegacyFreeType::GuestStreamRec corruptSource{};
    corruptSource.base = corrupt.data();
    corruptSource.size = corrupt.size();
    corruptSource.memory = &memory;
    LegacyFreeType::GuestStreamRec corruptOutput{};
    Require(FT_Stream_OpenLZW_nid_postfix(&corruptOutput, &corruptSource) != 0);
    Require(counter.allocations == counter.frees);

    corruptSource.memory = nullptr;
    corruptSource.pos = 0;
    LegacyFreeType::GuestStreamRec untouched{};
    corruptOutput = untouched;
    Require(FT_Stream_OpenLZW_nid_postfix(&corruptOutput, &corruptSource) == InvalidFileFormat);
    Require(std::memcmp(&corruptOutput, &untouched, sizeof(untouched)) == 0 && corruptSource.pos == 2);

    for (FreeType::GuestMemoryRec* faulting : {static_cast<FreeType::GuestMemoryRec*>(nullptr), reinterpret_cast<FreeType::GuestMemoryRec*>(std::uintptr_t{0x10})}) {
        LegacyFreeType::GuestStreamRec validSource{};
        validSource.base = compressed.data();
        validSource.size = compressed.size();
        validSource.memory = faulting;
        corruptOutput = untouched;
        Require(OpenFaults(&corruptOutput, &validSource));
        Require(std::memcmp(&corruptOutput, &untouched, sizeof(untouched)) == 0);
    }
    Counter noFreeCounter;
    FreeType::GuestMemoryRec noFree{&noFreeCounter, Allocate, nullptr, Reallocate};
    LegacyFreeType::GuestStreamRec noFreeSource{};
    noFreeSource.base = compressed.data();
    noFreeSource.size = compressed.size();
    noFreeSource.memory = &noFree;
    LegacyFreeType::GuestStreamRec noFreeOutput{};
    Require(FT_Stream_OpenLZW_nid_postfix(&noFreeOutput, &noFreeSource) == 0);
    bool closeFaulted = false;
    try {
        noFreeOutput.close(&noFreeOutput);
    } catch (const std::runtime_error& error) {
        closeFaulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    Require(closeFaulted && noFreeCounter.allocations > 0 && noFreeCounter.frees == 0);

    Counter aliasCounter;
    FreeType::GuestMemoryRec aliasMemory{&aliasCounter, Allocate, Release, Reallocate};
    LegacyFreeType::GuestStreamRec aliased{};
    aliased.base = compressed.data();
    aliased.size = compressed.size();
    aliased.memory = &aliasMemory;
    Require(FT_Stream_OpenLZW_nid_postfix(&aliased, &aliased) == InvalidStreamOperation);
    LegacyFreeType::GuestStreamRec zeroed{};
    zeroed.memory = &aliasMemory;
    Require(std::memcmp(&aliased, &zeroed, sizeof(zeroed)) == 0);
    Require(aliasCounter.allocations == 1 && aliasCounter.frees == 1);

    Counter overlapCounter;
    FreeType::GuestMemoryRec overlapMemory{&overlapCounter, Allocate, Release, Reallocate};
    std::array<LegacyFreeType::GuestStreamRec, 2> records{};
    auto* overlapSource = records.data();
    overlapSource->base = compressed.data();
    overlapSource->size = compressed.size();
    overlapSource->memory = &overlapMemory;
    auto* overlapOutput = reinterpret_cast<LegacyFreeType::GuestStreamRec*>(reinterpret_cast<unsigned char*>(records.data()) + 8);
    auto overlapRejected = [&] {
        try {
            FT_Stream_OpenLZW_nid_postfix(overlapOutput, overlapSource);
        } catch (const std::runtime_error& error) {
            return std::strstr(error.what(), "not implemented") != nullptr;
        }
        return false;
    };
    Require(overlapRejected() && overlapCounter.allocations > 0);
    Require(overlapCounter.allocations == overlapCounter.frees);

    FreeType::GuestMemoryRec overlapNoFree{nullptr, AllocateOnce, nullptr, Reallocate};
    overlapSource->pos = 0;
    overlapSource->memory = &overlapNoFree;
    Require(overlapRejected() && overlapNoFree.user);
    std::free(overlapNoFree.user);

    Counter noReallocCounter;
    FreeType::GuestMemoryRec noRealloc{&noReallocCounter, Allocate, Release, nullptr};
    source = {};
    source.base = compressed.data();
    source.size = compressed.size();
    source.memory = &noRealloc;
    output = {};
    Require(FT_Stream_OpenLZW_nid_postfix(&output, &source) == 0);
    decoded.fill(0);
    Require(output.read(&output, 0, decoded.data(), decoded.size()) == decoded.size());
    Require(std::memcmp(decoded.data(), "ABC", decoded.size()) == 0);
    output.close(&output);
    Require(noReallocCounter.allocations > 0 && noReallocCounter.allocations == noReallocCounter.frees);

    Require(FT_Stream_OpenLZW_nid_postfix(nullptr, &source) == InvalidStreamHandle);
    Require(FT_Stream_OpenLZW_nid_postfix(&output, nullptr) == InvalidStreamHandle);
    Require(FT_Stream_OpenLZW_nid_postfix(nullptr, nullptr) == InvalidStreamHandle);
    errno = 71;
    Require(FT_Stream_OpenLZW_nid_postfix(reinterpret_cast<LegacyFreeType::GuestStreamRec*>(0x10), &source) == InvalidStreamHandle);
    Require(errno == 71);
    errno = 71;
    Require(FT_Stream_OpenLZW_nid_postfix(&output, reinterpret_cast<LegacyFreeType::GuestStreamRec*>(0x10)) == InvalidStreamHandle);
    Require(errno == 71);
    errno = 71;
    Require(FT_Stream_OpenLZW_nid_postfix(reinterpret_cast<LegacyFreeType::GuestStreamRec*>(0x10), reinterpret_cast<LegacyFreeType::GuestStreamRec*>(0x10)) == InvalidStreamHandle);
    Require(errno == 71);
}
