#include "prx/libSceIcu/GuestByteSink.hpp"
#include "prx/libSceIcu/LanguageTag.hpp"
#include "prx/libSceIcu/include/InventoryExports.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

namespace {

constexpr std::int32_t BufferOverflow = 15;

bool CopyInPreservingErrno(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyOutPreservingErrno(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool ReadLocale(const char* source, std::string& text) {
    const auto start = reinterpret_cast<std::uintptr_t>(source);
    for (;;) {
        if (text.size() > UINTPTR_MAX - start) return false;
        char chunk[0x1000];
        const std::uintptr_t address = start + text.size();
        const std::size_t count = sizeof(chunk) - address % sizeof(chunk);
        if (!CopyInPreservingErrno(chunk, reinterpret_cast<const void*>(address), count)) return false;
        const auto* end = static_cast<const char*>(std::memchr(chunk, 0, count));
        text.append(chunk, end ? static_cast<std::size_t>(end - chunk) : count);
        if (end) return true;
    }
}

std::int32_t ReadError(const std::int32_t* error, const char* caller) {
    std::int32_t incoming = 0;
    if (!CopyInPreservingErrno(&incoming, error, sizeof(incoming))) GuestFault_nid_no_patch(caller);
    return incoming;
}

void WriteFaultError(std::int32_t* error, std::int32_t outgoing, const char* caller) {
    if (!CopyOutPreservingErrno(error, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(caller);
}

void WriteError(std::int32_t* error, std::int32_t incoming, std::int32_t outgoing, const char* caller) {
    if (outgoing != incoming) WriteFaultError(error, outgoing, caller);
}

template <typename Operation>
void WriteBuffered(Icu::LocaleByteSink* sink, std::int32_t* error, std::int32_t incoming, Operation operation,
                   const char* caller) {
    std::int32_t status = incoming;
    const std::int32_t needed = (std::max)(operation(nullptr, 0, &status), 0);
    if (needed == (std::numeric_limits<std::int32_t>::max)()) {
        WriteError(error, incoming, BufferOverflow, caller);
        return;
    }
    std::string text(static_cast<std::size_t>(needed) + 1, '\0');
    status = incoming;
    const std::int32_t length = operation(text.data(), needed + 1, &status);
    text.resize(static_cast<std::size_t>(std::clamp(length, 0, needed)));
    if (!text.empty()) Icu::AppendGuestSink(sink, text, caller);
    WriteError(error, incoming, status, caller);
}

}

extern "C" {

void APS5_VABI ulocimp_toLanguageTag_nid_postfix(const char* locale, Icu::LocaleByteSink* sink, std::int8_t strict,
                                                std::int32_t* error) {
    std::string id;
    if (!locale || !ReadLocale(locale, id)) GuestFault_nid_no_patch(__func__);
    std::string canonical;
    std::string output;
    std::int32_t preStatus = 0;
    if (Icu::PrepareLanguageTag(id.c_str(), strict != 0, canonical, output, preStatus)) {
        if (preStatus > 0) {
            WriteFaultError(error, preStatus, __func__);
            return;
        }
        if (!output.empty()) Icu::AppendGuestSink(sink, output, __func__);
        return;
    }
    const std::int32_t incoming = ReadError(error, __func__);
    if (incoming > 0) return;
    std::int32_t outgoing = incoming;
    Icu::ConvertLanguageTag(canonical, strict != 0, output, outgoing);
    if (!output.empty()) Icu::AppendGuestSink(sink, output, __func__);
    WriteError(error, incoming, outgoing, __func__);
}

void APS5_VABI ulocimp_forLanguageTag_nid_postfix(const char* tag, std::int32_t tagLength, Icu::LocaleByteSink* sink,
                                                 std::int32_t* parsedLength, std::int32_t* error) {
    const std::int32_t zero = 0;
    if (parsedLength && !GuestCopyOut_nid_no_patch(parsedLength, &zero, sizeof(zero))) GuestFault_nid_no_patch(__func__);
    const std::int32_t incoming = ReadError(error, __func__);
    if (incoming > 0) return;
    std::string bounded;
    const char* input = tag;
    if (tagLength >= 0) {
        bounded.assign(static_cast<std::size_t>(tagLength), '\0');
        if (tagLength > 0 && !GuestCopyIn_nid_no_patch(bounded.data(), tag, bounded.size())) {
            GuestFault_nid_no_patch(__func__);
        }
        input = bounded.c_str();
    } else if (!tag) {
        GuestFault_nid_no_patch(__func__);
    }
    std::int32_t parsed = 0;
    WriteBuffered(sink, error, incoming, [&](char* output, std::int32_t capacity, std::int32_t* status) {
        return uloc_forLanguageTag(input, output, capacity, &parsed, status);
    }, __func__);
    if (parsedLength && !GuestCopyOut_nid_no_patch(parsedLength, &parsed, sizeof(parsed))) GuestFault_nid_no_patch(__func__);
}

void APS5_VABI ulocimp_getKeywordValue_nid_postfix(const char* locale, const char* keyword, Icu::LocaleByteSink* sink,
                                                  std::int32_t* error) {
    if (!error) return;
    const std::int32_t incoming = ReadError(error, __func__);
    if (incoming > 0 || !locale) return;
    WriteBuffered(sink, error, incoming, [&](char* output, std::int32_t capacity, std::int32_t* status) {
        return uloc_getKeywordValue(locale, keyword, output, capacity, status);
    }, __func__);
}

}
