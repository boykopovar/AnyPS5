#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Number = std::vector<std::uint64_t>;

void MultiplyAdd(Number& number, unsigned add) {
    std::uint64_t carry = add;
    for (auto& limb : number) {
        const auto product = static_cast<unsigned __int128>(limb) * 128 + carry;
        limb = static_cast<std::uint64_t>(product);
        carry = static_cast<std::uint64_t>(product >> 64);
    }
    if (carry) number.push_back(carry);
}

void SubtractSmall(Number& number, std::uint64_t value) {
    std::uint64_t borrow = value;
    for (auto& limb : number) {
        const std::uint64_t previous = limb;
        limb -= borrow;
        borrow = previous < borrow ? 1 : 0;
        if (!borrow) break;
    }
    while (!number.empty() && number.back() == 0) number.pop_back();
}

std::string Decimal(Number number) {
    if (number.empty()) return "0";
    std::string digits;
    while (!number.empty()) {
        std::uint64_t remainder = 0;
        for (std::size_t index = number.size(); index-- > 0;) {
            const auto value = (static_cast<unsigned __int128>(remainder) << 64) | number[index];
            number[index] = static_cast<std::uint64_t>(value / 1000000000);
            remainder = static_cast<std::uint64_t>(value % 1000000000);
        }
        while (!number.empty() && number.back() == 0) number.pop_back();
        for (int digit = 0; digit < 9; ++digit) {
            digits.push_back(static_cast<char>('0' + remainder % 10));
            remainder /= 10;
        }
    }
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
    return std::string(digits.rbegin(), digits.rend());
}

constexpr std::size_t GuestChunk = 4096;

[[noreturn]] void Unreadable(const char* what) {
    throw std::invalid_argument(std::string("OBJ_obj2txt: ") + what);
}

std::string GuestName(const char* name) {
    std::string text;
    char chunk[GuestChunk];
    auto address = reinterpret_cast<std::uintptr_t>(name);
    while (true) {
        const std::size_t step = GuestChunk - address % GuestChunk;
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), step)) Unreadable("unreadable name");
        if (const void* end = std::memchr(chunk, 0, step)) return text.append(chunk, static_cast<std::size_t>(static_cast<const char*>(end) - chunk));
        text.append(chunk, step);
        address += step;
    }
}

std::vector<unsigned char> GuestData(const unsigned char* data, int length) {
    std::vector<unsigned char> bytes;
    unsigned char chunk[GuestChunk];
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    const auto total = static_cast<std::size_t>(length);
    for (std::size_t offset = 0; offset < total;) {
        const std::size_t step = std::min(GuestChunk - (address + offset) % GuestChunk, total - offset);
        if (!GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address + offset), step)) Unreadable("unreadable encoded data");
        bytes.insert(bytes.end(), chunk, chunk + step);
        offset += step;
    }
    return bytes;
}

int Finish(char* buffer, int bufferLength, const std::string& text, int result) {
    if (buffer && bufferLength > 0) {
        const auto count = std::min(text.size(), static_cast<std::size_t>(bufferLength - 1));
        const std::string written = text.substr(0, count);
        if (!GuestCopyOut_nid_no_patch(buffer, written.c_str(), count + 1)) Unreadable("unwritable buffer");
    }
    return result;
}

int ObjectText(char* buffer, int bufferLength, const Asn1Object_nid_no_patch* object, int noName, bool& named) {
    named = false;
    if (!object) return Finish(buffer, bufferLength, {}, 0);
    Asn1Object_nid_no_patch local{};
    if (!GuestCopyIn_nid_no_patch(&local, object, sizeof(local))) Unreadable("unreadable object");
    if (!local.data || local.length < 0) return Finish(buffer, bufferLength, {}, 0);
    const std::vector<unsigned char> encoded = GuestData(local.data, local.length);
    local.data = encoded.data();
    object = &local;
    std::string text;
    if (!noName && object->length > 0) {
        const auto* const known = reinterpret_cast<const LibreSslAsn1Object*>(object);
        int nid = 0;
        try {
            nid = LibreSsl3::ObjectNid(known);
        } catch (...) {
            nid = 0;
        }
        const auto* const entry = nid != 0 ? LibreSsl3::ObjectByNid(nid) : nullptr;
        if (const char* const name = entry ? (entry->longName ? entry->longName : entry->shortName) : nullptr) {
            text = name;
            named = true;
        }
    }
    if (!named) {
        bool arcStart = true;
        for (int index = 0; index < object->length; ++index) {
            const unsigned byte = object->data[index];
            if (arcStart && byte == 0x80) return Finish(buffer, bufferLength, {}, 0);
            arcStart = (byte & 0x80) == 0;
        }
        if (!arcStart) return Finish(buffer, bufferLength, {}, 0);
        if (!noName && (object->longName || object->shortName))
            text = GuestName(object->longName ? object->longName : object->shortName);
    }
    if (!named && text.empty() && object->length > 0) {
        Number number;
        bool first = true;
        bool continued = false;
        for (int index = 0; index < object->length; ++index) {
            const unsigned byte = object->data[index];
            continued = (byte & 0x80) != 0;
            MultiplyAdd(number, byte & 0x7f);
            if (continued) continue;
            if (first) {
                unsigned leading = 0;
                if (number.empty())
                    leading = 0;
                else if (number.size() == 1)
                    leading = number[0] < 40 ? 0 : number[0] < 80 ? 1 : 2;
                else
                    leading = 2;
                text += std::to_string(leading);
                text += '.';
                SubtractSmall(number, leading * 40);
                first = false;
            }

            if (!text.empty() && text.back() != '.') text += '.';
            text += Decimal(number);
            number.clear();
        }
        if (continued) return Finish(buffer, bufferLength, {}, 0);
    }
    const auto length = text.size();
    return Finish(buffer, bufferLength, text,
        length > static_cast<std::size_t>(std::numeric_limits<int>::max()) ? std::numeric_limits<int>::max() : static_cast<int>(length));
}

}

extern "C" int APS5_VABI OBJ_obj2txt_nid_postfix(char* buffer, int bufferLength, const Asn1Object_nid_no_patch* object, int noName) {
    bool named = false;
    return ObjectText(buffer, bufferLength, object, noName, named);
}

extern "C" int APS5_VABI i2t_ASN1_OBJECT_nid_disambig1_nid_postfix(char* buffer, int bufferLength, const LibreSslAsn1Object* object) {
    if (bufferLength < 0) return 0;
    return OBJ_obj2txt_nid_postfix(buffer, bufferLength, reinterpret_cast<const Asn1Object_nid_no_patch*>(object), 0);
}

extern "C" int APS5_VABI i2a_ASN1_OBJECT_nid_disambig1_nid_postfix(LibreSsl::Bio* bio, const LibreSslAsn1Object* object) {
    if (!object) return LibreSslBioWrite_nid_no_patch(bio, "NULL", 4);
    Asn1Object_nid_no_patch local{};
    if (!GuestCopyIn_nid_no_patch(&local, object, sizeof(local))) throw std::invalid_argument("i2a_ASN1_OBJECT: unreadable object");
    if (!local.data) return LibreSslBioWrite_nid_no_patch(bio, "NULL", 4);
    const auto* const source = reinterpret_cast<const Asn1Object_nid_no_patch*>(object);
    std::string text(256, '\0');
    bool named = false;
    int length = ObjectText(text.data(), static_cast<int>(text.size()), source, 0, named);
    if (length >= static_cast<int>(text.size())) {
        text.assign(static_cast<std::size_t>(length) + 1, '\0');
        length = ObjectText(text.data(), static_cast<int>(text.size()), source, 0, named);
    }
    if (length <= 0) return named ? 0 : LibreSslBioWrite_nid_no_patch(bio, "<INVALID>", 9);
    return LibreSslBioWrite_nid_no_patch(bio, text.data(), length);
}
