#include "prx/libSceIcu/BreakIterator.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/BreakText.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/ubrk.h"
#include "unicode/uenum.h"
#include "unicode/uloc.h"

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

UErrorCode LoadStatus(std::int32_t* error, const char* function) {
    if (!error) GuestFault_nid_no_patch(function);
    std::int32_t raw = 0;
    if (!GuestCopyIn_nid_no_patch(&raw, error, sizeof(raw))) GuestFault_nid_no_patch(function);
    return static_cast<UErrorCode>(raw);
}

void StoreStatus(std::int32_t* error, UErrorCode status, const char* function) {
    const auto raw = static_cast<std::int32_t>(status);
    if (!GuestCopyOut_nid_no_patch(error, &raw, sizeof(raw))) GuestFault_nid_no_patch(function);
}

void SetInput(void* iterator, void* input, std::int32_t* error, bool refresh, const char* function) {
    auto status = LoadStatus(error, function);
    UText view = UTEXT_INITIALIZER;
    view.pFuncs = &InputFunctions;
    view.context = input;
    if (input) Mirror(&view);
    auto* handle = static_cast<UBreakIterator*>(iterator);
    if (refresh) ubrk_refreshUText(handle, input ? &view : nullptr, &status);
    else ubrk_setUText_78(handle, &view, &status);
    StoreStatus(error, status, function);
}

}

extern "C" {

void* APS5_VABI ubrk_open(std::int32_t type, const char* locale, const char16_t* text, std::int32_t length,
                         std::int32_t* error) {
    auto status = LoadStatus(error, __func__);
    if (!locale && U_SUCCESS(status)) locale = Icu::DefaultLocaleName();
    auto* result = ubrk_open_78(static_cast<UBreakIteratorType>(type), locale, text, length, &status);
    StoreStatus(error, status, __func__);
    return result;
}

void APS5_VABI ubrk_close(void* iterator) {
    ubrk_close_78(static_cast<UBreakIterator*>(iterator));
}

void APS5_VABI ubrk_setText(void* iterator, const char16_t* text, std::int32_t length, std::int32_t* error) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    auto status = LoadStatus(error, __func__);
    ubrk_setText_78(static_cast<UBreakIterator*>(iterator), text, length, &status);
    StoreStatus(error, status, __func__);
}

void APS5_VABI ubrk_setUText(void* iterator, UText* input, std::int32_t* error) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    if (LoadStatus(error, __func__) > 0) return;
    if (!input) GuestFault_nid_no_patch(__func__);
    SetInput(iterator, input, error, false, __func__);
}

void APS5_VABI ubrk_refreshUText_nid_postfix(void* iterator, UText* input, std::int32_t* error) {
    if (!iterator) GuestFault_nid_no_patch(__func__);
    if (LoadStatus(error, __func__) > 0) return;
    SetInput(iterator, input, error, true, __func__);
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
    auto status = LoadStatus(error, __func__);
    if (U_FAILURE(status)) return 0;
    if (!iterator) GuestFault_nid_no_patch(__func__);
    const auto count = ubrk_getRuleStatusVec(static_cast<UBreakIterator*>(iterator), values, capacity, &status);
    StoreStatus(error, status, __func__);
    return count;
}

const char* APS5_VABI ubrk_getLocaleByType_nid_postfix(const void* iterator, std::int32_t type, std::int32_t* error) {
    auto status = LoadStatus(error, __func__);
    if (U_FAILURE(status)) return nullptr;
    if (!iterator) GuestFault_nid_no_patch(__func__);
    const auto* result = ubrk_getLocaleByType(static_cast<const UBreakIterator*>(iterator), static_cast<ULocDataLocaleType>(type), &status);
    StoreStatus(error, status, __func__);
    return result;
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
