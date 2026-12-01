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
        dataLength <= static_cast<std::size_t>(UTRIE2_BAD_UTF8_DATA_OFFSET)) {
        return false;
    }

    const std::size_t dataNullOffset = static_cast<std::size_t>(header->dataNullOffset);
    if (valueBits == UTRIE2_16_VALUE_BITS) {
        return dataNullOffset < indexLength + dataLength;
    }
    return dataNullOffset < dataLength;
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
