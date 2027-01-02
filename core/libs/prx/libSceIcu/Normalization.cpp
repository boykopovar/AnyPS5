#include "prx/libSceIcu/Normalization.hpp"
#include "prx/libSceIcu/Set.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/normalizer2.h"
#include "unicode/uchar.h"
#include "unicode/uniset.h"
#include "unicode/unorm.h"
#include "unicode/unorm2.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

#undef unorm2_getNFKCInstance
#undef unorm2_getNFKDInstance

namespace {

struct FilterStorage {
    std::unique_ptr<icu::UnicodeSet> filter;
};

class FilteredNormalizer : private FilterStorage, public icu::FilteredNormalizer2 {
public:
    FilteredNormalizer(const icu::Normalizer2& base, std::unique_ptr<icu::UnicodeSet> filterSet)
        : FilterStorage{std::move(filterSet)}, icu::FilteredNormalizer2(base, *filter) {}
};

class GuestStatus {
public:
    GuestStatus(std::int32_t* address, const char* caller) : address(address), caller(caller) {
        if (!address) APS5_INVALID_ARG_EX;
        if (!GuestCopyIn_nid_no_patch(&incoming, address, sizeof(incoming))) GuestFault_nid_no_patch(caller);
        value = static_cast<UErrorCode>(incoming);
    }

    bool Succeeded() const { return U_SUCCESS(value); }

    void Fail(UErrorCode error) { value = error; }

    UErrorCode* Address() { return &value; }

    template <typename TResult>
    TResult Publish(TResult result) {
        const auto outgoing = static_cast<std::int32_t>(value);
        if (outgoing != incoming && !GuestCopyOut_nid_no_patch(address, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(caller);
        return result;
    }

private:
    std::int32_t* address;
    const char* caller;
    std::int32_t incoming = U_ZERO_ERROR;
    UErrorCode value;
};

const UNormalizer2* Native(const Icu::Normalizer2* normalizer) {
    return reinterpret_cast<const UNormalizer2*>(normalizer);
}

const UNormalizer2* Required(const Icu::Normalizer2* normalizer) {
    if (!normalizer) APS5_INVALID_ARG_EX;
    return Native(normalizer);
}

const Icu::Normalizer2* Guest(const UNormalizer2* normalizer) {
    return reinterpret_cast<const Icu::Normalizer2*>(normalizer);
}

std::string ReadName(const char* source, const char* caller) {
    std::string text;
    for (;;) {
        char chunk[0x1000];
        const auto address = reinterpret_cast<std::uintptr_t>(source) + text.size();
        const std::size_t count = sizeof(chunk) - address % sizeof(chunk);
        if (!GuestCopyIn_nid_no_patch(chunk, source + text.size(), count))
            throw std::invalid_argument(std::string(caller) + ": unreadable name");
        const auto* end = static_cast<const char*>(std::memchr(chunk, 0, count));
        text.append(chunk, end ? static_cast<std::size_t>(end - chunk) : count);
        if (end) return text;
    }
}

bool InvalidSource(const char16_t* source, std::int32_t length) {
    return source == nullptr ? length != 0 : length < -1;
}

bool InvalidDestination(const char16_t* destination, std::int32_t capacity) {
    return destination == nullptr ? capacity != 0 : capacity < 0;
}

bool InvalidQuery(const char16_t* text, std::int32_t length) {
    return (text == nullptr && length != 0) || length < -1;
}

bool InvalidAppend(const char16_t* first, std::int32_t firstLength, std::int32_t capacity, const char16_t* second,
                   std::int32_t secondLength) {
    return InvalidSource(second, secondLength) ||
           (first == nullptr ? (capacity != 0 || firstLength != 0) : (capacity < 0 || firstLength < -1)) ||
           (first == second && first != nullptr);
}

}

extern "C" {

Icu::Normalizer2* APS5_VABI unorm2_openFiltered_nid_postfix(const Icu::Normalizer2* normalizer, const USet* filter,
                                                          std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (!status.Succeeded()) return nullptr;
    if (!filter) {
        status.Fail(U_ILLEGAL_ARGUMENT_ERROR);
        return status.Publish<Icu::Normalizer2*>(nullptr);
    }
    if (!normalizer) APS5_INVALID_ARG_EX;

    std::unique_ptr<icu::UnicodeSet> nativeSet(new icu::UnicodeSet(*icu::UnicodeSet::fromUSet(Icu::NativeSet(filter))));
    if (!nativeSet) {
        status.Fail(U_MEMORY_ALLOCATION_ERROR);
        return status.Publish<Icu::Normalizer2*>(nullptr);
    }
    nativeSet->freeze();
    if (nativeSet->isBogus()) {
        status.Fail(U_MEMORY_ALLOCATION_ERROR);
        return status.Publish<Icu::Normalizer2*>(nullptr);
    }
    const auto* base = reinterpret_cast<const icu::Normalizer2*>(normalizer);
    auto* result = new FilteredNormalizer(*base, std::move(nativeSet));
    if (!result) status.Fail(U_MEMORY_ALLOCATION_ERROR);
    return status.Publish(reinterpret_cast<Icu::Normalizer2*>(static_cast<icu::Normalizer2*>(result)));
}

void APS5_VABI unorm2_close_nid_postfix(Icu::Normalizer2* normalizer) {
    if (!normalizer) return;
    auto* owned = dynamic_cast<FilteredNormalizer*>(reinterpret_cast<icu::Normalizer2*>(normalizer));
    if (!owned) NotImplemented_nid_no_patch(__func__);
    delete owned;
}

const Icu::Normalizer2* APS5_VABI unorm2_getNFKCInstance(std::int32_t* error) {
    GuestStatus status(error, __func__);
    return status.Publish(Guest(U_ICU_ENTRY_POINT_RENAME(unorm2_getNFKCInstance)(status.Address())));
}

const Icu::Normalizer2* APS5_VABI unorm2_getNFKDInstance(std::int32_t* error) {
    GuestStatus status(error, __func__);
    return status.Publish(Guest(U_ICU_ENTRY_POINT_RENAME(unorm2_getNFKDInstance)(status.Address())));
}

const Icu::Normalizer2* APS5_VABI unorm2_getNFKCCasefoldInstance_nid_postfix(std::int32_t* error) {
    GuestStatus status(error, __func__);
    return status.Publish(Guest(unorm2_getNFKCCasefoldInstance(status.Address())));
}

std::int32_t APS5_VABI u_getFC_NFKC_Closure_nid_postfix(std::int32_t character, char16_t* destination,
                                                      std::int32_t capacity, std::int32_t* error) {
    if (!error) return 0;
    GuestStatus status(error, __func__);
    return status.Publish(u_getFC_NFKC_Closure(character, destination, capacity, status.Address()));
}

const Icu::Normalizer2* APS5_VABI unorm2_getNFCInstance_nid_postfix(std::int32_t* error) {
    GuestStatus status(error, __func__);
    return status.Publish(Guest(unorm2_getNFCInstance(status.Address())));
}

const Icu::Normalizer2* APS5_VABI unorm2_getNFDInstance_nid_postfix(std::int32_t* error) {
    GuestStatus status(error, __func__);
    return status.Publish(Guest(unorm2_getNFDInstance(status.Address())));
}

const Icu::Normalizer2* APS5_VABI unorm2_getInstance_nid_postfix(const char* package, const char* name, std::int32_t mode,
                                                                 std::int32_t* error) {
    GuestStatus status(error, __func__);
    const std::string text = status.Succeeded() && name ? ReadName(name, __func__) : std::string();
    const char* hostName = name ? text.c_str() : nullptr;
    if (status.Succeeded() && hostName && *hostName &&
        (package || (std::strcmp(hostName, "nfc") != 0 && std::strcmp(hostName, "nfkc") != 0 &&
                     std::strcmp(hostName, "nfkc_cf") != 0))) {
        NotImplemented_nid_no_patch("unorm2_getInstance: normalization data file");
    }
    return status.Publish(Guest(unorm2_getInstance(package, hostName, static_cast<UNormalization2Mode>(mode), status.Address())));
}

std::int32_t APS5_VABI unorm2_normalize_nid_postfix(const Icu::Normalizer2* normalizer, const char16_t* source,
                                                    std::int32_t length, char16_t* destination, std::int32_t capacity,
                                                    std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (status.Succeeded() && !normalizer && length != 0 && !InvalidSource(source, length) &&
        !InvalidDestination(destination, capacity) && !(source == destination && source != nullptr)) {
        APS5_INVALID_ARG_EX;
    }
    return status.Publish(unorm2_normalize(Native(normalizer), source, length, destination, capacity, status.Address()));
}

std::int32_t APS5_VABI unorm2_normalizeSecondAndAppend_nid_postfix(const Icu::Normalizer2* normalizer, char16_t* first,
                                                                   std::int32_t firstLength, std::int32_t capacity,
                                                                   const char16_t* second, std::int32_t secondLength,
                                                                   std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (status.Succeeded() && !normalizer && secondLength != 0 && !InvalidAppend(first, firstLength, capacity, second, secondLength)) {
        APS5_INVALID_ARG_EX;
    }
    return status.Publish(unorm2_normalizeSecondAndAppend(Native(normalizer), first, firstLength, capacity, second, secondLength, status.Address()));
}

std::int32_t APS5_VABI unorm2_append_nid_postfix(const Icu::Normalizer2* normalizer, char16_t* first, std::int32_t firstLength,
                                                 std::int32_t capacity, const char16_t* second, std::int32_t secondLength,
                                                 std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (status.Succeeded() && !normalizer && secondLength != 0 && !InvalidAppend(first, firstLength, capacity, second, secondLength)) {
        APS5_INVALID_ARG_EX;
    }
    return status.Publish(unorm2_append(Native(normalizer), first, firstLength, capacity, second, secondLength, status.Address()));
}

std::int32_t APS5_VABI unorm2_getDecomposition_nid_postfix(const Icu::Normalizer2* normalizer, std::int32_t character,
                                                           char16_t* decomposition, std::int32_t capacity, std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (status.Succeeded() && !normalizer && !InvalidDestination(decomposition, capacity)) APS5_INVALID_ARG_EX;
    return status.Publish(unorm2_getDecomposition(Native(normalizer), character, decomposition, capacity, status.Address()));
}

std::int32_t APS5_VABI unorm2_getRawDecomposition_nid_postfix(const Icu::Normalizer2* normalizer, std::int32_t character,
                                                              char16_t* decomposition, std::int32_t capacity,
                                                              std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (status.Succeeded() && !normalizer && !InvalidDestination(decomposition, capacity)) APS5_INVALID_ARG_EX;
    return status.Publish(unorm2_getRawDecomposition(Native(normalizer), character, decomposition, capacity, status.Address()));
}

std::int32_t APS5_VABI unorm2_composePair_nid_postfix(const Icu::Normalizer2* normalizer, std::int32_t first, std::int32_t second) {
    return unorm2_composePair(Required(normalizer), first, second);
}

std::uint8_t APS5_VABI unorm2_getCombiningClass_nid_postfix(const Icu::Normalizer2* normalizer, std::int32_t character) {
    return unorm2_getCombiningClass(Required(normalizer), character);
}

std::int8_t APS5_VABI unorm2_isNormalized_nid_postfix(const Icu::Normalizer2* normalizer, const char16_t* text,
                                                      std::int32_t length, std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (status.Succeeded() && !normalizer && !InvalidQuery(text, length)) APS5_INVALID_ARG_EX;
    return status.Publish(unorm2_isNormalized(Native(normalizer), text, length, status.Address()));
}

std::int32_t APS5_VABI unorm2_quickCheck_nid_postfix(const Icu::Normalizer2* normalizer, const char16_t* text, std::int32_t length,
                                                     std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (status.Succeeded() && !normalizer && !InvalidQuery(text, length)) APS5_INVALID_ARG_EX;
    return status.Publish(unorm2_quickCheck(Native(normalizer), text, length, status.Address()));
}

std::int32_t APS5_VABI unorm2_spanQuickCheckYes_nid_postfix(const Icu::Normalizer2* normalizer, const char16_t* text,
                                                            std::int32_t length, std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (status.Succeeded() && !normalizer && !InvalidQuery(text, length)) APS5_INVALID_ARG_EX;
    return status.Publish(unorm2_spanQuickCheckYes(Native(normalizer), text, length, status.Address()));
}

std::int8_t APS5_VABI unorm2_hasBoundaryBefore_nid_postfix(const Icu::Normalizer2* normalizer, std::int32_t character) {
    return unorm2_hasBoundaryBefore(Required(normalizer), character);
}

std::int8_t APS5_VABI unorm2_hasBoundaryAfter_nid_postfix(const Icu::Normalizer2* normalizer, std::int32_t character) {
    return unorm2_hasBoundaryAfter(Required(normalizer), character);
}

std::int8_t APS5_VABI unorm2_isInert_nid_postfix(const Icu::Normalizer2* normalizer, std::int32_t character) {
    return unorm2_isInert(Required(normalizer), character);
}

std::int32_t APS5_VABI unorm_compare_nid_postfix(const char16_t* first, std::int32_t firstLength, const char16_t* second,
                                                 std::int32_t secondLength, std::uint32_t options, std::int32_t* error) {
    GuestStatus status(error, __func__);
    return status.Publish(unorm_compare(first, firstLength, second, secondLength, options, status.Address()));
}

}
