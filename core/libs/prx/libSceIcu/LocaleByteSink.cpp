#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/DataName.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "prx/libSceIcu/GuestByteSink.hpp"
#include "prx/libc/include/General.hpp"
#include "charstr.h"
#include "ulocimp.h"
#include "unicode/bytestream.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace {

using LocaleOperation = void (*)(std::string_view, icu::ByteSink&, UErrorCode&);
using GuestAppend = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);

class LocaleOutput final : public icu::ByteSink {
public:
    void Append(const char* bytes, std::int32_t length) override {
        appended = true;
        text.append(bytes, length, error);
    }

    icu::CharString text;
    UErrorCode error = U_ZERO_ERROR;
    bool appended = false;
};

void WriteLocale(const char* locale, Icu::LocaleByteSink* sink, std::int32_t* error, LocaleOperation operation,
                 const char* caller) {
    std::int32_t incoming = 0;
    if (!GuestCopyIn_nid_no_patch(&incoming, error, sizeof(incoming))) GuestFault_nid_no_patch(caller);
    if (incoming > 0) return;

    auto status = static_cast<UErrorCode>(incoming);
    std::string text;
    if (locale) {
        Icu::CopyDataName(locale, text, status, caller);
        if (Icu::DefaultLocaleId(text.c_str())) {
            text.replace(0, text.find_first_of(".@"), Icu::DefaultLocaleName());
        }
    } else {
        text = Icu::DefaultLocaleName();
    }
    if (U_SUCCESS(status)) {
        LocaleOutput output;
        operation(text, output, status);
        if (U_FAILURE(output.error)) {
            status = output.error;
        } else if (output.appended) {
            Icu::AppendGuestSink(sink, std::string_view(output.text.data(), output.text.length()), caller);
        }
    }
    const auto outgoing = static_cast<std::int32_t>(status);
    if (outgoing != incoming && !GuestCopyOut_nid_no_patch(error, &outgoing, sizeof(outgoing))) {
        GuestFault_nid_no_patch(caller);
    }
}

void AddLikelySubtags(std::string_view locale, icu::ByteSink& sink, UErrorCode& status) {
    const std::string text(locale);
    ulocimp_addLikelySubtags(text.c_str(), sink, status);
}

void MinimizeSubtags(std::string_view locale, icu::ByteSink& sink, UErrorCode& status) {
    const std::string text(locale);
    ulocimp_minimizeSubtags(text.c_str(), sink, false, status);
}

}

namespace Icu {

void AppendGuestSink(Icu::LocaleByteSink* sink, std::string_view text, const char* caller) {
    constexpr auto appendOffset = 2 * sizeof(std::uintptr_t);
    std::uintptr_t vtable = 0;
    if (!GuestCopyIn_nid_no_patch(&vtable, sink, sizeof(vtable)) || !vtable || vtable > UINTPTR_MAX - appendOffset) {
        GuestFault_nid_no_patch(caller);
    }
    GuestAppend append = nullptr;
    if (!GuestCopyIn_nid_no_patch(&append, reinterpret_cast<const void*>(vtable + appendOffset), sizeof(append)) ||
        !append) {
        GuestFault_nid_no_patch(caller);
    }
    append(sink, text.data(), static_cast<std::int32_t>(text.size()));
}

}

extern "C" {

void APS5_VABI ulocimp_getName_nid_postfix(const char* locale, Icu::LocaleByteSink* sink, std::int32_t* error) {
    WriteLocale(locale, sink, error, ulocimp_getName, __func__);
}

void APS5_VABI ulocimp_getBaseName_nid_postfix(const char* locale, Icu::LocaleByteSink* sink, std::int32_t* error) {
    WriteLocale(locale, sink, error, ulocimp_getBaseName, __func__);
}

void APS5_VABI ulocimp_canonicalize_nid_postfix(const char* locale, Icu::LocaleByteSink* sink, std::int32_t* error) {
    WriteLocale(locale, sink, error, ulocimp_canonicalize, __func__);
}

void APS5_VABI ulocimp_addLikelySubtags_nid_postfix(const char* locale, Icu::LocaleByteSink* sink, std::int32_t* error) {
    WriteLocale(locale, sink, error, AddLikelySubtags, __func__);
}

void APS5_VABI ulocimp_minimizeSubtags_nid_postfix(const char* locale, Icu::LocaleByteSink* sink, std::int32_t* error) {
    WriteLocale(locale, sink, error, MinimizeSubtags, __func__);
}

}
