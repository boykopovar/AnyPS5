#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace LibreSsl3 {
namespace {

constexpr int Asn1Library = 13;
constexpr int ObjectLibrary = 8;
constexpr int AnyFunction = 0xfff;
constexpr int MallocFailure = 65;
constexpr int FirstNumberTooLarge = 122;
constexpr int InvalidDigit = 130;
constexpr int InvalidSeparator = 131;
constexpr int MissingSecondNumber = 138;
constexpr int SecondNumberTooLarge = 147;
constexpr int ArcTooLong = 155;
constexpr int InvalidNumber = 187;
constexpr int UnknownObject = 101;
constexpr int ObjectDynamic = 0x01;
constexpr int ObjectDynamicData = 0x08;

void PutError(int library, int reason) {
    LibreSslPutError_nid_no_patch(library, AnyFunction, reason);
}

Asn1Object_nid_no_patch* NamedObject(int nid) {
    return reinterpret_cast<Asn1Object_nid_no_patch*>(const_cast<LibreSslAsn1Object*>(ObjectByNid(nid)));
}

} // namespace

bool EncodeRegisteredObjectText(std::string_view text, std::vector<unsigned char>& content) {
    if (text.empty()) return false;
    const auto fail = [](int reason) {
        PutError(Asn1Library, reason);
        return false;
    };
    char separator = 0;
    std::uint64_t first = 0;
    std::size_t count = 0;
    for (;;) {
        const auto boundary = text.find_first_of(". ");
        const auto digits = text.substr(0, boundary);
        if (digits.empty() || digits.starts_with("00")) return fail(InvalidNumber);
        std::uint64_t arc = 0;
        const auto result = std::from_chars(digits.data(), digits.data() + digits.size(), arc);
        if (result.ec == std::errc::result_out_of_range) return fail(ArcTooLong);
        if (result.ptr != digits.data() + digits.size()) return fail(count == 0 ? InvalidSeparator : InvalidDigit);

        if (count == 0) {
            first = arc;
        } else {
            if (count == 1) {
                if (first > 2) return fail(FirstNumberTooLarge);
                if ((first < 2 && arc >= 40) || arc > std::numeric_limits<std::uint64_t>::max() - first * 40)
                    return fail(SecondNumberTooLarge);
                arc += first * 40;
            }
            unsigned shift = 0;
            for (auto higher = arc >> 7; higher != 0; higher >>= 7) shift += 7;
            for (; shift != 0; shift -= 7)
                content.push_back(static_cast<unsigned char>(((arc >> shift) & 0x7f) | 0x80));
            content.push_back(static_cast<unsigned char>(arc & 0x7f));
        }

        ++count;
        if (boundary == std::string_view::npos) break;
        if (separator != 0 && separator != text[boundary]) return fail(InvalidSeparator);
        separator = text[boundary];
        text.remove_prefix(boundary + 1);
    }
    if (count < 2) return fail(MissingSecondNumber);
    return true;
}

bool CopyGuestText(const char* source, std::string& out) {
    out.clear();
    if (!source) return false;
    constexpr std::size_t PageSize = 4096;
    char chunk[PageSize];
    auto address = reinterpret_cast<std::uintptr_t>(source);
    while (true) {
        const std::size_t step = PageSize - address % PageSize;
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), step)) return false;
        if (const void* end = std::memchr(chunk, 0, step)) {
            out.append(chunk, static_cast<std::size_t>(static_cast<const char*>(end) - chunk));
            return true;
        }
        out.append(chunk, step);
        address += step;
    }
}

Asn1Object_nid_no_patch* ObjectFromText(const char* text, int noName) {
    if (text == nullptr) return nullptr;
    std::string localText;
    if (!CopyGuestText(text, localText)) GuestFault_nid_no_patch(__func__);
    const char* copy = localText.c_str();
    if (noName == 0) {
        if (const int nid = OBJ_sn2nid_nid_disambig1_nid_postfix(copy)) return NamedObject(nid);
        if (const int nid = LongNameNid(copy)) return NamedObject(nid);
    }
    std::vector<unsigned char> content;
    if (!EncodeRegisteredObjectText(localText, content)) {
        if (localText.empty()) PutError(Asn1Library, InvalidNumber);
        return nullptr;
    }
    auto* data = static_cast<unsigned char*>(malloc_nid_postfix(content.size()));
    if (data == nullptr) {
        PutError(ObjectLibrary, MallocFailure);
        return nullptr;
    }
    std::memcpy(data, content.data(), content.size());
    auto* object = static_cast<Asn1Object_nid_no_patch*>(calloc_nid_postfix(1, sizeof(Asn1Object_nid_no_patch)));
    if (object == nullptr) {
        free_nid_postfix(data);
        PutError(ObjectLibrary, MallocFailure);
        return nullptr;
    }
    object->length = static_cast<int>(content.size());
    object->data = data;
    object->flags = ObjectDynamic | ObjectDynamicData;
    return object;
}

} // namespace LibreSsl3
