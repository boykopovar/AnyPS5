#include "prx/libSceIcu/BreakIterator.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/BreakText.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/ubrk.h"
#include "unicode/uenum.h"
#include "unicode/uloc.h"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <vector>

#undef ubrk_open
#undef ubrk_close
#undef ubrk_setText
#undef ubrk_setUText
#undef ubrk_first
#undef ubrk_last
#undef ubrk_next
#undef ubrk_previous
#undef ubrk_current
#undef ubrk_following
#undef ubrk_preceding
#undef ubrk_isBoundary
#undef ubrk_getRuleStatus
#undef ubrk_countAvailable
#undef ubrk_getAvailable

namespace {

void Mirror(UText* text) {
    const auto chunk = Icu::BreakText::View(text->context);
    text->chunkContents = chunk.contents;
    text->chunkNativeStart = chunk.start;
    text->chunkNativeLimit = chunk.limit;
    text->chunkOffset = chunk.offset;
    text->chunkLength = chunk.length;
    text->nativeIndexingLimit = chunk.nativeIndexingLimit;
    text->providerProperties = chunk.properties & ~(1 << UTEXT_PROVIDER_WRITABLE);
}

UText* CloneInput(UText* destination, const UText* source, UBool deep, UErrorCode* status) {
    auto error = static_cast<std::int32_t>(*status);
    auto* copy = Icu::BreakText::Clone(source->context, source->chunkOffset, deep, error);
    *status = static_cast<UErrorCode>(error);
    if (!copy) return nullptr;
    destination = utext_setup(destination, 0, status);
    if (U_FAILURE(*status)) {
        Icu::BreakText::Close(copy);
        return nullptr;
    }
    destination->pFuncs = source->pFuncs;
    destination->context = copy;
    Mirror(destination);
    return destination;
}

void ReleaseInput(UText* text) {
    Icu::BreakText::Close(text->context);
    text->context = nullptr;
}

std::int64_t LengthInput(UText* text) {
    const auto result = Icu::BreakText::Length(text->context, text->chunkOffset);
    Mirror(text);
    return result;
}

UBool AccessInput(UText* text, std::int64_t index, UBool forward) {
    const auto result = Icu::BreakText::Access(text->context, text->chunkOffset, index, forward);
    Mirror(text);
    return result;
}

std::int32_t ExtractInput(UText* text, std::int64_t start, std::int64_t limit, char16_t* output,
                          std::int32_t capacity, UErrorCode* status) {
    auto error = static_cast<std::int32_t>(*status);
    const auto result = Icu::BreakText::Extract(text->context, text->chunkOffset, start, limit, output, capacity, error);
    *status = static_cast<UErrorCode>(error);
    Mirror(text);
    return result;
}

std::int64_t OffsetInput(const UText* text) {
    return Icu::BreakText::MapOffset(text->context, text->chunkOffset);
}

std::int32_t IndexInput(const UText* text, std::int64_t index) {
    return Icu::BreakText::MapIndex(text->context, text->chunkOffset, index);
}

const UTextFuncs InputFunctions = {
    sizeof(UTextFuncs), 0, 0, 0, CloneInput, LengthInput, AccessInput, ExtractInput, nullptr, nullptr,
    OffsetInput, IndexInput, ReleaseInput, nullptr, nullptr, nullptr
};

void SetInput(void* iterator, void* input, std::int32_t* error, bool refresh) {
    auto status = static_cast<UErrorCode>(*error);
    UText view = UTEXT_INITIALIZER;
    view.pFuncs = &InputFunctions;
    view.context = input;
    if (input) Mirror(&view);
    auto* handle = static_cast<UBreakIterator*>(iterator);
    if (refresh) ubrk_refreshUText(handle, input ? &view : nullptr, &status);
    else ubrk_setUText_78(handle, &view, &status);
    *error = status;
}

}

extern "C" {

void* APS5_VABI ubrk_open(std::int32_t type, const char* locale, const char16_t* text, std::int32_t length,
                         std::int32_t* error) {
    if (!error) GuestFault_nid_no_patch(__func__);
    auto status = static_cast<UErrorCode>(*error);
    if (!locale && U_SUCCESS(status)) locale = Icu::DefaultLocaleName();
    auto* result = ubrk_open_78(static_cast<UBreakIteratorType>(type), locale, text, length, &status);
    *error = status;
    return result;
}

void APS5_VABI ubrk_close(void* iterator) {
    ubrk_close_78(static_cast<UBreakIterator*>(iterator));
}

void APS5_VABI ubrk_setText(void* iterator, const char16_t* text, std::int32_t length, std::int32_t* error) {
    if (!iterator || !error) GuestFault_nid_no_patch(__func__);
    auto status = static_cast<UErrorCode>(*error);
    ubrk_setText_78(static_cast<UBreakIterator*>(iterator), text, length, &status);
    *error = status;
}

void APS5_VABI ubrk_setUText(void* iterator, UText* input, std::int32_t* error) {
    if (!iterator || !error) GuestFault_nid_no_patch(__func__);
    if (*error > 0) return;
    if (!input) GuestFault_nid_no_patch(__func__);
    SetInput(iterator, input, error, false);
}

void APS5_VABI ubrk_refreshUText_nid_postfix(void* iterator, UText* input, std::int32_t* error) {
    if (!iterator || !error) GuestFault_nid_no_patch(__func__);
    if (*error > 0) return;
    SetInput(iterator, input, error, true);
}

std::int32_t APS5_VABI ubrk_first(void* iterator) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    return ubrk_first_78(static_cast<UBreakIterator*>(iterator));
}

std::int32_t APS5_VABI ubrk_last(void* iterator) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    return ubrk_last_78(static_cast<UBreakIterator*>(iterator));
}

std::int32_t APS5_VABI ubrk_next(void* iterator) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    return ubrk_next_78(static_cast<UBreakIterator*>(iterator));
}

std::int32_t APS5_VABI ubrk_previous(void* iterator) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    return ubrk_previous_78(static_cast<UBreakIterator*>(iterator));
}

std::int32_t APS5_VABI ubrk_current(const void* iterator) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    return ubrk_current_78(static_cast<const UBreakIterator*>(iterator));
}

std::int32_t APS5_VABI ubrk_following(void* iterator, std::int32_t offset) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    return ubrk_following_78(static_cast<UBreakIterator*>(iterator), offset);
}

std::int32_t APS5_VABI ubrk_preceding(void* iterator, std::int32_t offset) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    return ubrk_preceding_78(static_cast<UBreakIterator*>(iterator), offset);
}

std::int8_t APS5_VABI ubrk_isBoundary(void* iterator, std::int32_t offset) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    return ubrk_isBoundary_78(static_cast<UBreakIterator*>(iterator), offset);
}

std::int32_t APS5_VABI ubrk_getRuleStatus(void* iterator) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    return ubrk_getRuleStatus_78(static_cast<UBreakIterator*>(iterator));
}

std::int32_t APS5_VABI ubrk_getRuleStatusVec_nid_postfix(void* iterator, std::int32_t* values, std::int32_t capacity, std::int32_t* error) {
    if (!iterator || !error) GuestFault_nid_no_patch(__func__);
    if (*error > 0) return 0;
    auto* handle = static_cast<UBreakIterator*>(iterator);
    UErrorCode status = U_ZERO_ERROR;
    const auto count = ubrk_getRuleStatusVec(handle, nullptr, 0, &status);
    std::vector<std::int32_t> copy(static_cast<std::size_t>(count));
    status = static_cast<UErrorCode>(*error);
    ubrk_getRuleStatusVec(handle, copy.data(), count, &status);
    const auto stored = std::clamp(capacity, 0, count);
    if (stored > 0) {
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(values, copy.data(), static_cast<std::size_t>(stored) * sizeof(std::int32_t));
        errno = savedErrno;
        if (!copied) NotImplemented_nid_no_patch(__func__);
    }
    *error = count > capacity ? U_BUFFER_OVERFLOW_ERROR : status;
    return count;
}

const char* APS5_VABI ubrk_getLocaleByType_nid_postfix(const void* iterator, std::int32_t type, std::int32_t* error) {
    if (!error) GuestFault_nid_no_patch(__func__);
    if (*error > 0) return nullptr;
    if (!iterator || (type != ULOC_ACTUAL_LOCALE && type != ULOC_VALID_LOCALE)) {
        *error = U_ILLEGAL_ARGUMENT_ERROR;
        return nullptr;
    }
    auto status = static_cast<UErrorCode>(*error);
    const auto* result = ubrk_getLocaleByType(static_cast<const UBreakIterator*>(iterator), static_cast<ULocDataLocaleType>(type), &status);
    *error = status;
    return result;
}

void* APS5_VABI ubrk_safeClone_nid_postfix(const void* iterator, void*, std::int32_t* bufferSize, std::int32_t* error) {
    if (!error || *error > 0) return nullptr;
    if (!iterator) {
        *error = U_ILLEGAL_ARGUMENT_ERROR;
        return nullptr;
    }
    if (bufferSize) {
        const std::int32_t required = 1;
        std::int32_t size = 0;
        const int savedErrno = errno;
        const bool exchanged = GuestCopyIn_nid_no_patch(&size, bufferSize, sizeof(size)) &&
                               GuestCopyOut_nid_no_patch(bufferSize, &required, sizeof(required));
        errno = savedErrno;
        if (!exchanged) NotImplemented_nid_no_patch(__func__);
        if (size == 0) return nullptr;
    }
    UErrorCode status = U_ZERO_ERROR;
    auto* clone = ubrk_clone(static_cast<const UBreakIterator*>(iterator), &status);
    *error = clone ? U_SAFECLONE_ALLOCATED_WARNING : U_MEMORY_ALLOCATION_ERROR;
    return clone;
}

std::int32_t APS5_VABI ubrk_countAvailable() {
    return ubrk_countAvailable_78();
}

const char* APS5_VABI ubrk_getAvailable(std::int32_t index) {
    const auto count = ubrk_countAvailable_78();
    if (index < 0 || index == count) {
        if (count > 0) GuestFault_nid_no_patch(__func__);
        UErrorCode status = U_ZERO_ERROR;
        auto* available = uloc_openAvailableByType(ULOC_AVAILABLE_DEFAULT, &status);
        uenum_close(available);
        if (U_SUCCESS(status)) GuestFault_nid_no_patch(__func__);
    }
    return ubrk_getAvailable_78(index);
}

}
