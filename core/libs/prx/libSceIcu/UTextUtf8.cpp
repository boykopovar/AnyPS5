#include "prx/libSceIcu/UTextAccess.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "unicode/utext.h"
#include <cstring>
#include <memory>
#include <utility>

namespace {

using GuestText = Icu::UText;
using NativeText = std::unique_ptr<UText, decltype(&utext_close)>;
using TextBytes = std::unique_ptr<char, decltype(&IcuReleaseMemory_nid_no_patch)>;

constexpr std::int32_t OwnsText = 1 << UTEXT_PROVIDER_OWNS_TEXT;

const UText& HostText(const GuestText* text) {
    return *static_cast<const UText*>(text->p);
}

UText& HostText(GuestText* text) {
    auto& host = const_cast<UText&>(HostText(static_cast<const GuestText*>(text)));
    host.chunkOffset = text->chunkOffset;
    return host;
}

void UpdateChunk(GuestText* text, const UText& host) {
    text->providerProperties = host.providerProperties | (text->providerProperties & OwnsText);
    text->chunkNativeStart = host.chunkNativeStart;
    text->chunkNativeLimit = host.chunkNativeLimit;
    text->chunkOffset = host.chunkOffset;
    text->chunkLength = host.chunkLength;
    text->nativeIndexingLimit = host.nativeIndexingLimit;
    text->chunkContents = host.chunkContents;
}

GuestText* Install(GuestText* text, NativeText host, TextBytes bytes, std::int32_t* status);

GuestText* APS5_VABI Clone(GuestText* destination, const GuestText* source, std::int8_t deep, std::int32_t* status) {
    if (destination == source && deep == 0) return destination;

    UText sourceView = HostText(source);
    sourceView.chunkOffset = source->chunkOffset;
    auto error = static_cast<UErrorCode>(*status);
    NativeText host(utext_clone(nullptr, &sourceView, false, true, &error), utext_close);
    *status = error;
    if (U_FAILURE(error)) return nullptr;

    TextBytes bytes(nullptr, IcuReleaseMemory_nid_no_patch);
    if (deep != 0) {
        const auto length = static_cast<std::size_t>(utext_nativeLength(host.get()));
        bytes.reset(static_cast<char*>(uprv_malloc_nid_postfix(length + 1)));
        if (!bytes) {
            *status = U_MEMORY_ALLOCATION_ERROR;
            return nullptr;
        }
        std::memcpy(bytes.get(), host->context, length);
        bytes.get()[length] = '\0';
        host->context = bytes.get();
    }

    return Install(destination, std::move(host), std::move(bytes), status);
}

std::int64_t APS5_VABI NativeLength(GuestText* text) {
    auto& host = HostText(text);
    const auto length = utext_nativeLength(&host);
    UpdateChunk(text, host);
    return length;
}

std::int8_t APS5_VABI Access(GuestText* text, std::int64_t index, std::int8_t forward) {
    auto& host = HostText(text);
    const auto available = host.pFuncs->access(&host, index, forward != 0);
    UpdateChunk(text, host);
    return available;
}

std::int32_t APS5_VABI Extract(GuestText* text, std::int64_t start, std::int64_t limit,
    char16_t* destination, std::int32_t capacity, std::int32_t* status) {
    auto& host = HostText(text);
    auto error = static_cast<UErrorCode>(*status);
    const auto length = utext_extract(&host, start, limit, destination, capacity, &error);
    UpdateChunk(text, host);
    *status = error;
    return length;
}

std::int64_t APS5_VABI MapOffset(const GuestText* text) {
    UText host = HostText(text);
    host.chunkOffset = text->chunkOffset;
    return host.pFuncs->mapOffsetToNative(&host);
}

std::int32_t APS5_VABI MapIndex(const GuestText* text, std::int64_t index) {
    const auto& host = HostText(text);
    return host.pFuncs->mapNativeIndexToUTF16(&host, index);
}

void APS5_VABI Close(GuestText* text) {
    utext_close(&HostText(text));
    if ((text->providerProperties & OwnsText) != 0) {
        IcuReleaseMemory_nid_no_patch(const_cast<void*>(text->context));
    }
}

const Icu::UTextFuncs Utf8Functions = {
    sizeof(Icu::UTextFuncs),
    0,
    0,
    0,
    Clone,
    NativeLength,
    Access,
    Extract,
    nullptr,
    nullptr,
    MapOffset,
    MapIndex,
    Close,
    nullptr,
    nullptr,
    nullptr,
};

GuestText* Install(GuestText* text, NativeText host, TextBytes bytes, std::int32_t* status) {
    text = utext_setup_nid_postfix(text, 0, status);
    if (*status > 0) return text;

    text->pFuncs = &Utf8Functions;
    text->context = host->context;
    if (bytes) {
        text->providerProperties = OwnsText;
        bytes.release();
    }
    UpdateChunk(text, *host);
    text->p = host.release();
    return text;
}

} // namespace

extern "C" Icu::UText* APS5_VABI utext_openUTF8_nid_postfix(Icu::UText* text, const char* source, std::int64_t length,
    std::int32_t* status) {
    if (status == nullptr || *status > 0) return nullptr;
    auto error = static_cast<UErrorCode>(*status);
    NativeText host(utext_openUTF8(nullptr, source, length, &error), utext_close);
    *status = error;
    if (U_FAILURE(error)) return nullptr;
    return Install(text, std::move(host), TextBytes(nullptr, IcuReleaseMemory_nid_no_patch), status);
}
