#include "prx/libSceIcu/UTrie2.hpp"
#include "prx/libc/include/General.hpp"
#include "utrie2_impl.h"
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace {

struct ActiveTrieState {
    std::size_t activeEnums = 0;
    bool closePending = false;
};

std::mutex activeTriesMutex;
std::unordered_map<const UTrie2*, ActiveTrieState> activeTries;

class ActiveEnumGuard {
public:
    explicit ActiveEnumGuard(const UTrie2* trie) : trie_(trie) {
        std::lock_guard<std::mutex> lock(activeTriesMutex);
        ++activeTries[trie_].activeEnums;
    }

    ActiveEnumGuard(const ActiveEnumGuard&) = delete;
    ActiveEnumGuard& operator=(const ActiveEnumGuard&) = delete;

    ~ActiveEnumGuard() {
        bool shouldClose = false;
        {
            std::lock_guard<std::mutex> lock(activeTriesMutex);
            const auto it = activeTries.find(trie_);
            if (it != activeTries.end() && --it->second.activeEnums == 0) {
                shouldClose = it->second.closePending;
                activeTries.erase(it);
            }
        }
        if (shouldClose) {
            utrie2_close(const_cast<UTrie2*>(trie_));
        }
    }

private:
    const UTrie2* trie_;
};

bool ValidateDataBlockOffset(std::int32_t valueBits, std::size_t block, std::size_t blockLength, std::size_t indexLength,
                             std::size_t dataLength) {
    if (valueBits == UTRIE2_16_VALUE_BITS) {
        return block >= indexLength && block + blockLength <= indexLength + dataLength;
    }
    return block + blockLength <= dataLength;
}

bool ValidateShiftedDataBlockOffset(std::int32_t valueBits, std::uint16_t entry, std::size_t indexLength, std::size_t dataLength) {
    return ValidateDataBlockOffset(valueBits, static_cast<std::size_t>(entry) << UTRIE2_INDEX_SHIFT, UTRIE2_DATA_BLOCK_LENGTH,
                                   indexLength, dataLength);
}

bool ValidateIndex2Block(std::int32_t valueBits, const std::uint16_t* index, std::size_t i2Block, std::size_t indexLength,
                         std::size_t dataLength) {
    if (i2Block + static_cast<std::size_t>(UTRIE2_INDEX_2_BLOCK_LENGTH) > indexLength) {
        return false;
    }
    for (std::size_t j = 0; j < static_cast<std::size_t>(UTRIE2_INDEX_2_BLOCK_LENGTH); ++j) {
        if (!ValidateShiftedDataBlockOffset(valueBits, index[i2Block + j], indexLength, dataLength)) {
            return false;
        }
    }
    return true;
}

bool ValidateSerializedTrie(std::int32_t valueBits, const void* data, std::int32_t length) {
    if (!data || length < static_cast<std::int32_t>(sizeof(UTrie2Header)) ||
        (reinterpret_cast<std::uintptr_t>(data) & 3u) != 0 ||
        (valueBits != UTRIE2_16_VALUE_BITS && valueBits != UTRIE2_32_VALUE_BITS)) {
        return true;
    }

    const auto* header = static_cast<const UTrie2Header*>(data);
    if (header->signature != UTRIE2_SIG ||
        static_cast<std::int32_t>(header->options & UTRIE2_OPTIONS_VALUE_BITS_MASK) != valueBits) {
        return false;
    }

    const std::size_t indexLength = static_cast<std::size_t>(header->indexLength);
    const std::size_t dataLength = static_cast<std::size_t>(header->shiftedDataLength) << UTRIE2_INDEX_SHIFT;
    const std::size_t dataElementSize = valueBits == UTRIE2_16_VALUE_BITS ? 2u : 4u;
    const std::size_t actualLength = sizeof(UTrie2Header) + indexLength * 2u + dataLength * dataElementSize;

    if (actualLength > static_cast<std::size_t>(length) ||
        indexLength < static_cast<std::size_t>(UTRIE2_INDEX_1_OFFSET) ||
        dataLength <= static_cast<std::size_t>(UTRIE2_BAD_UTF8_DATA_OFFSET)) {
        return false;
    }

    if (!ValidateDataBlockOffset(valueBits, static_cast<std::size_t>(header->dataNullOffset), UTRIE2_DATA_BLOCK_LENGTH,
                                 indexLength, dataLength)) {
        return false;
    }

    const std::size_t highStart = static_cast<std::size_t>(header->shiftedHighStart) << UTRIE2_SHIFT_1;
    if (highStart > 0x110000u) {
        return false;
    }

    const std::size_t index1Length = highStart > 0x10000u ? ((highStart - 0x10000u) >> UTRIE2_SHIFT_1) : 0u;
    const std::size_t index2Start = static_cast<std::size_t>(UTRIE2_INDEX_1_OFFSET) + index1Length;
    if (indexLength < index2Start) {
        return false;
    }

    const std::size_t index2NullOffset = static_cast<std::size_t>(header->index2NullOffset);
    if (index2NullOffset != 0xffffu && index2NullOffset + static_cast<std::size_t>(UTRIE2_INDEX_2_BLOCK_LENGTH) > indexLength) {
        return false;
    }

    const auto* baseIndex = reinterpret_cast<const std::uint16_t*>(header + 1);
    for (std::size_t i = 0; i < static_cast<std::size_t>(UTRIE2_INDEX_2_BMP_LENGTH); ++i) {
        if (!ValidateShiftedDataBlockOffset(valueBits, baseIndex[i], indexLength, dataLength)) {
            return false;
        }
    }

    for (std::size_t i = static_cast<std::size_t>(UTRIE2_UTF8_2B_INDEX_2_OFFSET); i < static_cast<std::size_t>(UTRIE2_INDEX_1_OFFSET);
         ++i) {
        if (!ValidateDataBlockOffset(valueBits, static_cast<std::size_t>(baseIndex[i]), 0x40u, indexLength, dataLength)) {
            return false;
        }
    }

    std::size_t previousI2Block = static_cast<std::size_t>(-1);
    for (std::size_t i = static_cast<std::size_t>(UTRIE2_INDEX_1_OFFSET); i < index2Start; ++i) {
        const std::size_t i2Block = static_cast<std::size_t>(baseIndex[i]);
        if (i2Block == previousI2Block) {
            continue;
        }
        if (!ValidateIndex2Block(valueBits, baseIndex, i2Block, indexLength, dataLength)) {
            return false;
        }
        previousI2Block = i2Block;
    }

    return true;
}

struct EnumCallbacks {
    Icu::Trie2EnumValue enumValue;
    Icu::Trie2EnumRange enumRange;
    const void* context;
};

uint32_t U_CALLCONV ForwardEnumValue(const void* context, uint32_t value) {
    const auto& callbacks = *static_cast<const EnumCallbacks*>(context);
    return callbacks.enumValue(callbacks.context, value);
}

UBool U_CALLCONV ForwardEnumRange(const void* context, UChar32 start, UChar32 end, uint32_t value) {
    const auto& callbacks = *static_cast<const EnumCallbacks*>(context);
    return callbacks.enumRange(callbacks.context, start, end, value);
}

template <typename T>
T* Required(T* pointer) {
    if (!pointer) APS5_INVALID_ARG_EX;
    return pointer;
}

UErrorCode* Status(std::int32_t* error) {
    return reinterpret_cast<UErrorCode*>(Required(error));
}

} // namespace

extern "C" {

UTrie2* APS5_VABI utrie2_openFromSerialized_nid_postfix(std::int32_t valueBits, const void* data, std::int32_t length,
                                                        std::int32_t* actualLength, std::int32_t* error) {
    UErrorCode* status = Status(error);
    if (U_FAILURE(*status)) return nullptr;
    if (!data && length > 0) APS5_INVALID_ARG_EX;
    if (!ValidateSerializedTrie(valueBits, data, length)) {
        *status = U_INVALID_FORMAT_ERROR;
        return nullptr;
    }
    return utrie2_openFromSerialized(static_cast<UTrie2ValueBits>(valueBits), data, length, actualLength, status);
}

UTrie2* APS5_VABI utrie2_openDummy_nid_postfix(std::int32_t valueBits, std::uint32_t initialValue, std::uint32_t errorValue,
                                               std::int32_t* error) {
    UErrorCode* status = Status(error);
    if (U_FAILURE(*status)) return nullptr;
    return utrie2_openDummy(static_cast<UTrie2ValueBits>(valueBits), initialValue, errorValue, status);
}

void APS5_VABI utrie2_close_nid_postfix(UTrie2* trie) {
    if (!trie) return;
    {
        std::lock_guard<std::mutex> lock(activeTriesMutex);
        const auto it = activeTries.find(trie);
        if (it != activeTries.end() && it->second.activeEnums > 0) {
            it->second.closePending = true;
            return;
        }
    }
    utrie2_close(trie);
}

std::uint32_t APS5_VABI utrie2_get32_nid_postfix(const UTrie2* trie, std::int32_t c) {
    return utrie2_get32(Required(trie), c);
}

std::uint32_t APS5_VABI utrie2_get32FromLeadSurrogateCodeUnit_nid_postfix(const UTrie2* trie, std::int32_t c) {
    return utrie2_get32FromLeadSurrogateCodeUnit(Required(trie), c);
}

std::int8_t APS5_VABI utrie2_isFrozen_nid_postfix(const UTrie2* trie) {
    return utrie2_isFrozen(Required(trie));
}

std::int32_t APS5_VABI utrie2_serialize_nid_postfix(const UTrie2* trie, void* data, std::int32_t capacity, std::int32_t* error) {
    UErrorCode* status = Status(error);
    if (U_FAILURE(*status)) return 0;
    return utrie2_serialize(Required(trie), data, capacity, status);
}

void APS5_VABI utrie2_enum_nid_postfix(const UTrie2* trie, Icu::Trie2EnumValue enumValue, Icu::Trie2EnumRange enumRange,
                                       const void* context) {
    Required(trie);
    if (!enumRange) return;
    const ActiveEnumGuard guard(trie);
    const EnumCallbacks callbacks{enumValue, enumRange, context};
    utrie2_enum(trie, enumValue ? ForwardEnumValue : nullptr, ForwardEnumRange, &callbacks);
}

void APS5_VABI utrie2_enumForLeadSurrogate_nid_postfix(const UTrie2* trie, std::int32_t lead, Icu::Trie2EnumValue enumValue,
                                                       Icu::Trie2EnumRange enumRange, const void* context) {
    Required(trie);
    if (!enumRange) return;
    const ActiveEnumGuard guard(trie);
    const EnumCallbacks callbacks{enumValue, enumRange, context};
    utrie2_enumForLeadSurrogate(trie, lead, enumValue ? ForwardEnumValue : nullptr, ForwardEnumRange, &callbacks);
}

std::int32_t APS5_VABI utrie2_internalU8NextIndex_nid_postfix(const UTrie2* trie, std::int32_t c, const std::uint8_t* src,
                                                              const std::uint8_t* limit) {
    return utrie2_internalU8NextIndex(Required(trie), c, Required(src), Required(limit));
}

std::int32_t APS5_VABI utrie2_internalU8PrevIndex_nid_postfix(const UTrie2* trie, std::int32_t c, const std::uint8_t* start,
                                                              const std::uint8_t* src) {
    return utrie2_internalU8PrevIndex(Required(trie), c, Required(start), Required(src));
}

}
