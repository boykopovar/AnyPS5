#include "prx/libSceLibcInternal/include/RecoveredInventory.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace {

template <typename TElement>
void BitsetToString(TElement* destination, const void* source, std::size_t bits, TElement zero, TElement one, const char* caller) {
    if (bits == 0) return;
    if (!destination || !source) APS5_INVALID_ARG_EX;
    const auto start = reinterpret_cast<std::uintptr_t>(destination);
    if (bits > (UINTPTR_MAX - start) / sizeof(TElement)) GuestFault_nid_no_patch(caller);
    constexpr std::size_t ChunkBits = 4096;
    std::array<std::uint8_t, ChunkBits / 8> bytes;
    std::array<TElement, ChunkBits> text;
    for (std::size_t done = 0; done < bits;) {
        const std::size_t count = std::min(bits - done, ChunkBits);
        if (!GuestCopyIn_nid_no_patch(bytes.data(), static_cast<const std::uint8_t*>(source) + done / 8, (count + 7) / 8)) GuestFault_nid_no_patch(caller);
        for (std::size_t bit = 0; bit < count; ++bit) text[count - 1 - bit] = ((bytes[bit >> 3] >> (bit & 7)) & 1u) != 0 ? one : zero;
        done += count;
        if (!GuestCopyOut_nid_no_patch(destination + (bits - done), text.data(), count * sizeof(TElement))) GuestFault_nid_no_patch(caller);
    }
}

}

extern "C" {

void APS5_VABI __std_bitset_to_string_1_nid_postfix(char* destination, const void* source, std::size_t bits, char zero, char one) {
    BitsetToString(destination, source, bits, zero, one, __func__);
}

void APS5_VABI __std_bitset_to_string_2_nid_postfix(std::uint16_t* destination, const void* source, std::size_t bits, std::uint16_t zero, std::uint16_t one) {
    BitsetToString(destination, source, bits, zero, one, __func__);
}

}
