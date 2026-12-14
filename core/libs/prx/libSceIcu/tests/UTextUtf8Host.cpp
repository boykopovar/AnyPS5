#include "prx/libSceIcu/tests/UTextUtf8Trace.hpp"
#include "unicode/utext.h"
#include <cstdint>
#include <vector>

namespace {

struct HostApi {
    using Text = UText;

    static UText* Open(const char* source, std::int64_t length, std::int32_t* status) {
        auto code = static_cast<UErrorCode>(*status);
        UText* text = utext_openUTF8(nullptr, source, length, &code);
        *status = code;
        return text;
    }

    static std::int64_t NativeLength(UText* text) { return utext_nativeLength(text); }
    static std::int64_t IsLengthExpensive(UText* text) { return utext_isLengthExpensive(text); }
    static void SetNativeIndex(UText* text, std::int64_t index) { utext_setNativeIndex(text, index); }
    static std::int64_t GetNativeIndex(UText* text) { return utext_getNativeIndex(text); }
    static std::int64_t Next32(UText* text) { return utext_next32(text); }
    static std::int64_t Previous32(UText* text) { return utext_previous32(text); }
    static std::int64_t Current32(UText* text) { return utext_current32(text); }
    static std::int64_t Char32At(UText* text, std::int64_t index) { return utext_char32At(text, index); }
    static std::int64_t Next32From(UText* text, std::int64_t index) { return utext_next32From(text, index); }
    static std::int64_t Previous32From(UText* text, std::int64_t index) { return utext_previous32From(text, index); }
    static std::int64_t MoveIndex32(UText* text, std::int32_t delta) { return utext_moveIndex32(text, delta); }
    static std::int64_t GetPreviousNativeIndex(UText* text) { return utext_getPreviousNativeIndex(text); }

    static std::int64_t Extract(UText* text, std::int64_t start, std::int64_t limit, char16_t* destination,
        std::int32_t capacity, std::int32_t* status) {
        auto code = static_cast<UErrorCode>(*status);
        const std::int32_t length = utext_extract(text, start, limit, destination, capacity, &code);
        *status = code;
        return length;
    }

    static UText* Clone(UText* text, bool deep, std::int32_t* status) {
        auto code = static_cast<UErrorCode>(*status);
        UText* copy = utext_clone(nullptr, text, deep, false, &code);
        *status = code;
        return copy;
    }

    static void Close(UText* text) { utext_close(text); }
    static void Fields(const UText* text, std::vector<std::int64_t>& out) { AppendFields<HostApi>(text, out); }
};

}

std::vector<std::int64_t> HostUtf8Trace(const Utf8Case& item) {
    std::vector<std::int64_t> out;
    Utf8Tracer<HostApi>(out).Run(item);
    return out;
}

std::vector<std::int64_t> HostUtf8OpenTrace() {
    return Utf8OpenTrace<HostApi>();
}
