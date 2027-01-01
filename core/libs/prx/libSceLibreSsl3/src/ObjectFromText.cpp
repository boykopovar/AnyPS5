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
constexpr int InvalidObjectEncoding = 216;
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

bool DecimalArc(const char*& cursor, std::vector<unsigned char>& arc) {
    arc.clear();
    if (*cursor < '0' || *cursor > '9') return false;
    while (*cursor >= '0' && *cursor <= '9') {
        unsigned int carry = static_cast<unsigned int>(*cursor - '0');
        for (unsigned char& byte : arc) {
            const unsigned int value = static_cast<unsigned int>(byte) * 10u + carry;
            byte = static_cast<unsigned char>(value & 0xffu);
            carry = value >> 8;
        }
        while (carry != 0) {
            arc.push_back(static_cast<unsigned char>(carry & 0xffu));
            carry >>= 8;
        }
        ++cursor;
    }
    return true;
}

void MultiplyAdd(std::vector<unsigned char>& value, unsigned int multiplier, const std::vector<unsigned char>& addend) {
    unsigned int carry = 0;
    for (unsigned char& byte : value) {
        const unsigned int product = static_cast<unsigned int>(byte) * multiplier + carry;
        byte = static_cast<unsigned char>(product & 0xffu);
        carry = product >> 8;
    }
    while (carry != 0) {
        value.push_back(static_cast<unsigned char>(carry & 0xffu));
        carry >>= 8;
    }
    unsigned int add = 0;
    for (std::size_t index = 0; index < addend.size() || add != 0; ++index) {
        if (index >= value.size()) value.push_back(0);
        const unsigned int sum = static_cast<unsigned int>(value[index]) +
            (index < addend.size() ? addend[index] : 0u) + add;
        value[index] = static_cast<unsigned char>(sum & 0xffu);
        add = sum >> 8;
    }
    while (!value.empty() && value.back() == 0) value.pop_back();
}

void Base128(const std::vector<unsigned char>& arc, std::vector<unsigned char>& content) {
    std::vector<unsigned char> work = arc;
    std::vector<unsigned char> groups;
    while (!work.empty()) {
        unsigned int remainder = 0;
        for (auto byte = work.rbegin(); byte != work.rend(); ++byte) {
            const unsigned int value = (remainder << 8) | *byte;
            *byte = static_cast<unsigned char>(value / 128u);
            remainder = value % 128u;
        }
        groups.push_back(static_cast<unsigned char>(remainder));
        while (!work.empty() && work.back() == 0) work.pop_back();
    }
    if (groups.empty()) groups.push_back(0);
    for (auto group = groups.rbegin(); group != groups.rend(); ++group)
        content.push_back(static_cast<unsigned char>(*group | (std::next(group) == groups.rend() ? 0x00 : 0x80)));
}

bool EncodeText(const char* text, std::vector<unsigned char>& content) {
    content.clear();
    const char* cursor = text;
    while (*cursor == ' ') ++cursor;
    std::vector<unsigned char> first;
    std::vector<unsigned char> second;
    if (!DecimalArc(cursor, first)) return false;
    if (*cursor != '.') return false;
    ++cursor;
    if (!DecimalArc(cursor, second)) return false;
    std::uint64_t lowFirst = 0;
    for (auto byte = first.rbegin(); byte != first.rend(); ++byte) lowFirst = (lowFirst << 8) | *byte;
    if (first.size() > 8 || lowFirst > 2) return false;
    MultiplyAdd(first, 40, second);
    Base128(first, content);
    std::vector<unsigned char> arc;
    while (*cursor == '.') {
        ++cursor;
        if (!DecimalArc(cursor, arc)) return false;
        Base128(arc, content);
    }
    return *cursor == '\0' && !content.empty();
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
    if (!EncodeText(copy, content)) {
        PutError(Asn1Library, InvalidObjectEncoding);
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
