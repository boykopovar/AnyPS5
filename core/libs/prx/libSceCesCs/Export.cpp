#include "prx/libSceCesCs/include/Api.hpp"
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cerrno>
#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <unordered_map>
#include <mutex>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "GuestAccess.hpp"
#include "JisX0208.hpp"
#include "JisX0212.hpp"
#include "JisX0213.hpp"
#include "Cp936.hpp"
#include "Gb18030.hpp"
#include "Cp949.hpp"
#include "Cp950.hpp"
#include "SingleByte.hpp"

namespace {

constexpr int CES_ERROR_INVALID_PARAMETER = static_cast<int>(0x805C0001);
constexpr int CES_ERROR_INVALID_PROFILE = static_cast<int>(0x805C0004);
constexpr int CES_ERROR_INVALID_SRC_BUFFER = static_cast<int>(0x805C0010);
constexpr int CES_ERROR_SRC_BUFFER_END = static_cast<int>(0x805C0011);
constexpr int CES_ERROR_INVALID_ENCODE = static_cast<int>(0x805C0014);
constexpr int CES_ERROR_ILLEGAL_CODE = static_cast<int>(0x805C0015);
constexpr int CES_ERROR_UNASSIGNED_CODE = static_cast<int>(0x805C0020);
constexpr int CES_ERROR_UNSUPPORTED_CODE = static_cast<int>(0x805C0024);
constexpr int CES_ERROR_INVALID_DST_BUFFER = static_cast<int>(0x805C0030);
constexpr int CES_ERROR_DST_BUFFER_END = static_cast<int>(0x805C0031);

constexpr uint8_t PROFILES[3 + SingleByte::Count][8] = {{0}, {1}, {2}};
constexpr const uint8_t* CP1252_PROFILE = PROFILES[0];
constexpr const uint8_t* CP1251_PROFILE = PROFILES[1];
constexpr const uint8_t* CP1250_PROFILE = PROFILES[2];

constexpr uint16_t CP1252_HIGH[32] = {
    0x20AC, 0x0000, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x0000, 0x017D, 0x0000,
    0x0000, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x0000, 0x017E, 0x0178,
};

constexpr uint16_t CP1251_HIGH[128] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
    0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0000, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
    0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
    0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457,
    0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417, 0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
    0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427, 0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
    0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437, 0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E, 0x043F,
    0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447, 0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F,
};

constexpr uint16_t CP1250_HIGH[128] = {
    0x20AC, 0x0000, 0x201A, 0x0000, 0x201E, 0x2026, 0x2020, 0x2021, 0x0000, 0x2030, 0x0160, 0x2039, 0x015A, 0x0164, 0x017D, 0x0179,
    0x0000, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0000, 0x2122, 0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A,
    0x00A0, 0x02C7, 0x02D8, 0x0141, 0x00A4, 0x0104, 0x00A6, 0x00A7, 0x00A8, 0x00A9, 0x015E, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x017B,
    0x00B0, 0x00B1, 0x02DB, 0x0142, 0x00B4, 0x00B5, 0x00B6, 0x00B7, 0x00B8, 0x0105, 0x015F, 0x00BB, 0x013D, 0x02DD, 0x013E, 0x017C,
    0x0154, 0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7, 0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E,
    0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7, 0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF,
    0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7, 0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED, 0x00EE, 0x010F,
    0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7, 0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
};

constexpr uint16_t CP932_IBM_HEAD[28] = {
    0x2170, 0x2171, 0x2172, 0x2173, 0x2174, 0x2175, 0x2176, 0x2177, 0x2178, 0x2179,
    0x2160, 0x2161, 0x2162, 0x2163, 0x2164, 0x2165, 0x2166, 0x2167, 0x2168, 0x2169,
    0xFFE2, 0xFFE4, 0xFF07, 0xFF02, 0x3231, 0x2116, 0x2121, 0x2235,
};

const uint8_t* singleByteProfile(SingleByte::Table table) {
    return PROFILES[3 + table];
}

uint8_t sbcProfileIndex(const void* sbcs) {
    const auto base = reinterpret_cast<std::uintptr_t>(&PROFILES[0][0]);
    const auto addr = reinterpret_cast<std::uintptr_t>(sbcs);
    constexpr std::size_t stride = sizeof(PROFILES[0]);
    if (addr < base) return 0;
    const std::size_t offset = addr - base;
    if (offset >= sizeof(PROFILES) || (offset % stride) != 0) return 0;
    return static_cast<uint8_t>(offset / stride + 1);
}

struct SbcReverseSlot {
    uint16_t code = 0;
    uint8_t byte = 0;
};

struct SbcHighReverse {
    static constexpr std::size_t Capacity = 256;
    std::array<SbcReverseSlot, Capacity> slots{};

    void insert(uint16_t code, uint8_t byte) {
        if (code == 0 || code == SingleByte::Unassigned) return;
        std::size_t idx = (static_cast<uint32_t>(code) * 0x9E37u) & (Capacity - 1);
        while (slots[idx].code != 0) {
            if (slots[idx].code == code) return;
            idx = (idx + 1) & (Capacity - 1);
        }
        slots[idx] = {code, byte};
    }

    bool find(uint32_t code, uint8_t& outByte) const noexcept {
        if (code == 0 || code > 0xFFFFu) return false;
        const auto target = static_cast<uint16_t>(code);
        std::size_t idx = (static_cast<uint32_t>(target) * 0x9E37u) & (Capacity - 1);
        while (slots[idx].code != 0) {
            if (slots[idx].code == target) {
                outByte = slots[idx].byte;
                return true;
            }
            idx = (idx + 1) & (Capacity - 1);
        }
        return false;
    }
};

const std::array<SbcHighReverse, std::size(PROFILES)>& sbcReverseTables() {
    static const auto tables = [] {
        std::array<SbcHighReverse, std::size(PROFILES)> built{};
        for (uint8_t i = 0; i < 32; ++i) {
            built[0].insert(CP1252_HIGH[i], static_cast<uint8_t>(0x80 + i));
        }
        for (uint32_t i = 0; i < 128; ++i) {
            built[1].insert(CP1251_HIGH[i], static_cast<uint8_t>(0x80 + i));
            built[2].insert(CP1250_HIGH[i], static_cast<uint8_t>(0x80 + i));
        }
        for (std::size_t t = 0; t < SingleByte::Count; ++t) {
            for (uint32_t i = 0; i < 128; ++i) {
                built[3 + t].insert(SingleByte::HIGH[t][i], static_cast<uint8_t>(0x80 + i));
            }
        }
        return built;
    }();
    return tables;
}

const uint16_t* sbcHighTableByIndex(uint8_t profIdx) {
    if (profIdx == 2) return CP1251_HIGH;
    if (profIdx == 3) return CP1250_HIGH;
    if (profIdx >= 4) return SingleByte::HIGH[profIdx - 4];
    return nullptr;
}

bool sbcToUnicodeByIndex(uint8_t profIdx, uint8_t sbc, uint32_t& code) {
    code = sbc;
    if (profIdx >= 4) {
        const auto table = static_cast<SingleByte::Table>(profIdx - 4);
        if (table == SingleByte::JisX0201Katakana && sbc >= 0x21 && sbc <= 0x7E) {
            code = 0xFF61 + (sbc - 0x21);
            return sbc <= 0x5F;
        }
        if (sbc < 0x80) {
            if (sbc >= 0x21 && sbc <= 0x7E && SingleByte::LOW_GRAPHICS_UNASSIGNED[table]) return false;
            const SingleByte::LowCode* low = SingleByte::LOW[table];
            for (std::size_t i = 0; i < std::size(SingleByte::LOW[0]) && low[i].byte != 0; ++i) {
                if (low[i].byte == sbc) code = low[i].code;
            }
            return true;
        }
    } else if (sbc < 0x80) {
        return true;
    }
    if (const uint16_t* high = sbcHighTableByIndex(profIdx)) code = high[sbc - 0x80];
    else if (sbc < 0xA0) code = CP1252_HIGH[sbc - 0x80];
    return code != 0 && code != SingleByte::Unassigned;
}

int sbcErrorByIndex(uint8_t profIdx, uint8_t sbc, uint32_t& code) {
    if (sbc >= 0x80 && profIdx >= 4 && SingleByte::SEVEN_BIT[profIdx - 4]) return CES_ERROR_INVALID_ENCODE;
    return sbcToUnicodeByIndex(profIdx, sbc, code) ? 0 : CES_ERROR_UNASSIGNED_CODE;
}

int sbcError(const uint8_t* profile, uint8_t sbc, uint32_t& code) {
    return sbcErrorByIndex(sbcProfileIndex(profile), sbc, code);
}

bool unicodeToSbcByIndex(uint8_t profIdx, uint32_t code, uint8_t& sbc) {
    if (profIdx == 0) return false;
    if (profIdx == 1) {
        if (code < 0x80 || (code >= 0xA0 && code <= 0xFF)) {
            sbc = static_cast<uint8_t>(code);
            return true;
        }
        return sbcReverseTables()[0].find(code, sbc);
    }
    if (profIdx >= 4) {
        const auto table = static_cast<SingleByte::Table>(profIdx - 4);
        if (table == SingleByte::JisX0201Katakana) {
            if (code >= 0xFF61 && code <= 0xFF9F) {
                sbc = static_cast<uint8_t>(0x21 + (code - 0xFF61));
                return true;
            }
            if (code >= 0x21 && code <= 0x7E) return false;
        }
        const SingleByte::LowCode* low = SingleByte::LOW[table];
        for (std::size_t i = 0; i < std::size(SingleByte::LOW[0]) && low[i].byte != 0; ++i) {
            if (low[i].code == code) {
                sbc = low[i].byte;
                return true;
            }
            if (low[i].byte == code) return false;
        }
        if (code >= 0x80 && SingleByte::SEVEN_BIT[table]) return false;
        if (code < 0x80) {
            if (code >= 0x21 && code <= 0x7E && SingleByte::LOW_GRAPHICS_UNASSIGNED[table]) return false;
            sbc = static_cast<uint8_t>(code);
            return true;
        }
        if (code == SingleByte::Unassigned) return false;
        return sbcReverseTables()[profIdx - 1].find(code, sbc);
    }
    if (code < 0x80) {
        sbc = static_cast<uint8_t>(code);
        return true;
    }
    if (code == SingleByte::Unassigned) return false;
    return sbcReverseTables()[profIdx - 1].find(code, sbc);
}

bool unicodeToSbc(const uint8_t* profile, uint32_t code, uint8_t& sbc) {
    return unicodeToSbcByIndex(sbcProfileIndex(profile), code, sbc);
}

int decodeScalarUtf8(const uint8_t* utf8, uint32_t utf8max, uint32_t& length, uint32_t& code) {
    const uint8_t lead = utf8[0];
    length = 0;
    uint32_t minimum = 0;
    if (lead < 0x80) {
        length = 1;
        code = lead;
        return 0;
    }
    if (lead < 0xC0 || lead >= 0xFE) return CES_ERROR_INVALID_ENCODE;
    if (lead < 0xE0) { length = 2; code = lead & 0x1F; minimum = 0x80; }
    else if (lead < 0xF0) { length = 3; code = lead & 0x0F; minimum = 0x800; }
    else if (lead < 0xF8) { length = 4; code = lead & 0x07; minimum = 0x10000; }
    else if (lead < 0xFC) { length = 5; code = lead & 0x03; minimum = 0x200000; }
    else { length = 6; code = lead & 0x01; minimum = 0x4000000; }
    const bool truncated = utf8max < length;
    const uint32_t present = truncated ? utf8max : length;
    for (uint32_t i = 1; i < present; ++i) {
        if ((utf8[i] & 0xC0) != 0x80) {
            length = truncated ? i + 1 : i;
            return CES_ERROR_INVALID_ENCODE;
        }
        code = code << 6 | (utf8[i] & 0x3F);
    }
    if (truncated) return CES_ERROR_SRC_BUFFER_END;
    if (code < minimum || (code >= 0xD800 && code <= 0xDFFF)) return CES_ERROR_ILLEGAL_CODE;
    return 0;
}

int decodeIso2022Utf8(const uint8_t* utf8, uint32_t utf8max, uint32_t& length, uint32_t& code) {
    const uint8_t lead = utf8[0];
    uint32_t minimum = 0;
    if (lead < 0x80) {
        length = 1;
        code = lead;
        return 0;
    }
    if ((lead & 0xE0) == 0xC0) { length = 2; code = lead & 0x1F; minimum = 0x80; }
    else if ((lead & 0xF0) == 0xE0) { length = 3; code = lead & 0x0F; minimum = 0x800; }
    else if ((lead & 0xF8) == 0xF0) { length = 4; code = lead & 0x07; minimum = 0x10000; }
    else return CES_ERROR_INVALID_ENCODE;

    for (uint32_t i = 1; i < length; ++i) {
        if (i >= utf8max) return CES_ERROR_SRC_BUFFER_END;
        if ((utf8[i] & 0xC0) != 0x80) return CES_ERROR_INVALID_ENCODE;
        code = code << 6 | (utf8[i] & 0x3F);
    }
    if (code < minimum || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return CES_ERROR_INVALID_ENCODE;
    return 0;
}

uint32_t encodeUtf8(uint32_t code, uint8_t* utf8) {
    if (code < 0x80) {
        utf8[0] = static_cast<uint8_t>(code);
        return 1;
    }
    if (code < 0x800) {
        utf8[0] = static_cast<uint8_t>(0xC0 | code >> 6);
        utf8[1] = static_cast<uint8_t>(0x80 | (code & 0x3F));
        return 2;
    }
    if (code < 0x10000) {
        utf8[0] = static_cast<uint8_t>(0xE0 | code >> 12);
        utf8[1] = static_cast<uint8_t>(0x80 | (code >> 6 & 0x3F));
        utf8[2] = static_cast<uint8_t>(0x80 | (code & 0x3F));
        return 3;
    }
    utf8[0] = static_cast<uint8_t>(0xF0 | code >> 18);
    utf8[1] = static_cast<uint8_t>(0x80 | (code >> 12 & 0x3F));
    utf8[2] = static_cast<uint8_t>(0x80 | (code >> 6 & 0x3F));
    utf8[3] = static_cast<uint8_t>(0x80 | (code & 0x3F));
    return 4;
}

constexpr uint8_t EUC_JP_TAG[8] = {'E', 'U', 'C', 'J', 'P', '9', '3', 0};
constexpr uint8_t EUC_JP_X0208_TAG[8] = {'E', 'U', 'C', 'J', 'X', '2', '0', 0};
constexpr uint8_t EUC_JP_X0208_SS2_TAG[8] = {'E', 'U', 'C', 'J', 'X', 'S', '2', 0};
constexpr uint8_t EUC_JP_X0208_SS3_TAG[8] = {'E', 'U', 'C', 'J', 'X', 'S', '3', 0};
constexpr uint8_t SJIS_TAG[8] = {'S', 'J', 'I', 'S', '1', '9', '9', 0};
constexpr uint8_t SJIS_X0208_TAG[8] = {'S', 'J', 'I', 'S', 'X', '2', '0', 0};
constexpr uint8_t EUC_JIS2004_TAG[8] = {'E', 'U', 'C', 'J', 'I', 'S', '0', '4'};
constexpr uint8_t SJIS2004_TAG[8] = {'S', 'J', 'I', 'S', '2', '0', '0', '4'};

bool copyProfileTag(const void* profile, uint8_t (&bytes)[8]) {
    return profile != nullptr && CesGuest::CopyIn(bytes, profile, sizeof(bytes));
}

bool matchesTag(const uint8_t* bytes, const uint8_t (&tag)[8]) {
    return std::memcmp(bytes, tag, sizeof(tag)) == 0;
}

bool matchesSheetTag(const uint8_t* bytes, const uint8_t (&tag)[8]) {
    return std::memcmp(bytes, tag, sizeof(tag) - 1) == 0;
}

bool hasTag(const void* profile, const uint8_t (&tag)[8]) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && matchesTag(bytes, tag);
}

bool hasSheetTag(const void* profile, const uint8_t (&tag)[8]) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && matchesSheetTag(bytes, tag);
}

bool isEucJpX0208Bytes(const uint8_t* bytes) {
    return matchesSheetTag(bytes, EUC_JP_X0208_TAG) || matchesSheetTag(bytes, EUC_JP_X0208_SS2_TAG) || matchesSheetTag(bytes, EUC_JP_X0208_SS3_TAG);
}

bool isEucJpBytes(const uint8_t* bytes) {
    return matchesSheetTag(bytes, EUC_JP_TAG) || isEucJpX0208Bytes(bytes);
}

bool isSjisBytes(const uint8_t* bytes) {
    return matchesSheetTag(bytes, SJIS_TAG) || matchesSheetTag(bytes, SJIS_X0208_TAG);
}

bool isEucJpX0208(const void* profile) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && isEucJpX0208Bytes(bytes);
}

bool isEucJp(const void* profile) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && isEucJpBytes(bytes);
}

bool hasSs2(const void* profile) {
    uint8_t bytes[8]{};
    return !copyProfileTag(profile, bytes) || !matchesSheetTag(bytes, EUC_JP_X0208_TAG);
}

bool hasSs3(const void* profile) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && matchesSheetTag(bytes, EUC_JP_X0208_SS3_TAG);
}

bool isSjisX0208(const void* profile) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && matchesSheetTag(bytes, SJIS_X0208_TAG);
}

bool isSjis(const void* profile) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && isSjisBytes(bytes);
}

bool copyPrintableAscii(const uint8_t* source, uint32_t sourceMax, uint8_t& character) {
    return source && sourceMax != 0 && CesGuest::CopyIn(&character, source, sizeof(character)) && character >= 0x20 && character <= 0x7E;
}

bool isEucJis2004(const void* profile) {
    return hasTag(profile, EUC_JIS2004_TAG);
}

bool isSjis2004(const void* profile) {
    return hasTag(profile, SJIS2004_TAG);
}

bool isJis2004(const void* profile) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && (matchesTag(bytes, EUC_JIS2004_TAG) || matchesTag(bytes, SJIS2004_TAG));
}

struct JisChange {
    uint16_t jis;
    uint16_t code;
};

constexpr JisChange JIS_X0208_CHANGES[7] = {{0x213D, 0x2014}, {0x2141, 0x301C}, {0x2142, 0x2016}, {0x215D, 0x2212}, {0x2171, 0x00A2}, {0x2172, 0x00A3}, {0x224C, 0x00AC}};
constexpr uint16_t JIS_X0208_BACKSLASH_CELL = 0x2140;
constexpr JisChange JIS_X0208_EUC_FALLBACKS[2] = {{0x216F, 0x00A5}, {0x2131, 0x203E}};

enum class JisStrict { None, Sjis, Euc };

constexpr uint32_t jisIndex(uint16_t jis) {
    return ((jis >> 8) - 0x21) * 94 + (jis & 0xFF) - 0x21;
}

bool isCp932ExtensionRow(uint32_t row) {
    return row == 13 || (row >= 89 && row <= 92);
}

uint16_t strictJisX0208(JisStrict strict, uint32_t index) {
    if (isCp932ExtensionRow(index / 94 + 1)) return 0;
    if (index == jisIndex(JIS_X0208_BACKSLASH_CELL)) return strict == JisStrict::Sjis ? 0x005C : 0xFF3C;
    for (const JisChange& change : JIS_X0208_CHANGES) {
        if (jisIndex(change.jis) == index) return change.code;
    }
    return JisX0208::TO_UCS2[index];
}

uint32_t jisX0208ToUnicode(JisStrict strict, uint32_t index) {
    return strict == JisStrict::None ? JisX0208::TO_UCS2[index] : strictJisX0208(strict, index);
}

uint32_t sjisX0208Single(uint8_t byte) {
    return byte == 0x5C ? 0x00A5 : byte == 0x7E ? 0x203E : byte;
}

constexpr uint8_t EUC_CN_TAG[8] = {'E', 'U', 'C', 'C', 'N', '9', '3', 0};
constexpr uint8_t GBK_TAG[8] = {'G', 'B', 'K', 'C', 'P', '9', '3', 0};
constexpr std::size_t GB_RANGE_BYTE = 8;
constexpr std::size_t GB_UDA_BYTE = 9;
constexpr uint32_t GB_UDA_FIRST = 0xE000;
constexpr uint32_t GBK_UDA_DECODED_FIRST = 0xE234;
constexpr uint32_t GB_UDA_LAST = 0xE765;

bool gbUdaMapped(const void* profile) {
    uint8_t value = 0;
    return CesGuest::CopyIn(&value, static_cast<const uint8_t*>(profile) + GB_UDA_BYTE, sizeof(value)) && value != 0;
}

bool isGbUda(uint32_t code) {
    return code >= GB_UDA_FIRST && code <= GB_UDA_LAST;
}

bool initGbSheet(void* sheet, const uint8_t (&tag)[8], uint8_t range, uint8_t uda) {
    uint8_t bytes[10]{};
    std::memcpy(bytes, tag, sizeof(tag));
    bytes[GB_RANGE_BYTE] = range;
    bytes[GB_UDA_BYTE] = uda;
    return CesGuest::CopyOut(sheet, bytes, sizeof(bytes));
}

uint32_t gbkUserDefined(uint32_t cell);

bool isEucCn(const void* profile) {
    return hasSheetTag(profile, EUC_CN_TAG);
}

bool isGbk(const void* profile) {
    return hasSheetTag(profile, GBK_TAG);
}

bool isSbc(const void* profile) {
    return sbcProfileIndex(profile) != 0;
}

int rejectLead(uint32_t& length) {
    length = 1;
    return CES_ERROR_INVALID_ENCODE;
}

int needBytes(uint32_t size, uint32_t& length) {
    length = size;
    return CES_ERROR_SRC_BUFFER_END;
}

int rejectTrail(uint8_t trail, uint32_t size, uint32_t& length) {
    length = trail == 0 ? 1 : size;
    return CES_ERROR_INVALID_ENCODE;
}

bool stopsAtNul(const uint8_t* mbcs, uint32_t mbcsMax, uint32_t from, uint32_t size, uint32_t& length) {
    for (uint32_t index = from; index < size && index < mbcsMax; ++index) {
        if (mbcs[index] == 0) {
            length = index;
            return true;
        }
    }
    return false;
}

int unassigned(uint32_t size, uint32_t& length) {
    length = size;
    return CES_ERROR_UNASSIGNED_CODE;
}

bool eucCnSingleByte(uint32_t value) {
    return (value >= 0x80 && value <= 0x8D) || (value >= 0x90 && value <= 0x9F);
}

bool eucCnLeavesOut(uint8_t lead, uint8_t trail) {
    switch (lead) {
        case 0xA2:
            return trail <= 0xB0 || trail == 0xE3 || trail == 0xE4 || trail == 0xEF || trail == 0xF0 || trail == 0xFD || trail == 0xFE;
        case 0xA6:
            return (trail >= 0xB9 && trail <= 0xC0) || trail >= 0xD9;
        case 0xA8:
            return (trail >= 0xBB && trail <= 0xC4) || trail >= 0xEA;
        default:
            return false;
    }
}

int decodeGb(const void* profile, bool gbk, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    const uint8_t lead = mbcs[0];
    if (!gbk && lead == 0x0E) return rejectLead(length);
    if (lead < 0x80) {
        length = 1;
        code = lead;
        return 0;
    }
    if (gbk && lead == 0x80) {
        length = 1;
        code = 0x20AC;
        return 0;
    }
    if (!gbk && eucCnSingleByte(lead)) {
        length = 1;
        code = lead;
        return 0;
    }
    if (lead == 0xFF || (!gbk && lead < 0xA1)) return rejectLead(length);
    if (mbcsMax < 2) return needBytes(2, length);
    const uint8_t trail = mbcs[1];
    if (trail == 0xFF || (gbk ? trail < 0x40 || trail == 0x7F : trail < 0xA1)) return rejectTrail(trail, 2, length);
    const uint32_t cell = (lead - 0x81) * 190 + (trail < 0x7F ? trail - 0x40 : trail - 0x41);
    code = Cp936::TO_UCS2[cell];
    if (!gbk && eucCnLeavesOut(lead, trail)) code = 0;
    if (code == 0 && gbk && gbUdaMapped(profile)) code = gbkUserDefined(cell);
    if (code == 0) return unassigned(2, length);
    length = 2;
    return 0;
}

struct Cp936ReverseTables {
    std::array<uint16_t, 65536> gbk{};
    std::array<uint16_t, 65536> eucCn{};
};

const Cp936ReverseTables& cp936Reverse() {
    static const auto tables = [] {
        Cp936ReverseTables built{};
        for (uint32_t cell = 0; cell < 126 * 190; ++cell) {
            const uint16_t ucs = Cp936::TO_UCS2[cell];
            if (ucs == 0) continue;
            const uint8_t lead = static_cast<uint8_t>(0x81 + cell / 190);
            const uint32_t col = cell % 190;
            const uint8_t trail = static_cast<uint8_t>(col < 0x3F ? 0x40 + col : 0x41 + col);
            const auto packed = static_cast<uint16_t>((static_cast<uint16_t>(lead) << 8) | trail);
            if (built.gbk[ucs] == 0) built.gbk[ucs] = packed;
            if (lead >= 0xA1 && trail >= 0xA1 && built.eucCn[ucs] == 0) built.eucCn[ucs] = packed;
        }
        return built;
    }();
    return tables;
}

int encodeGb(bool gbk, uint32_t code, uint8_t* mbcs, uint32_t& length) {
    if (!gbk && code == 0x0E) return CES_ERROR_UNASSIGNED_CODE;
    if (code < 0x80) {
        length = 1;
        mbcs[0] = static_cast<uint8_t>(code);
        return 0;
    }
    if (gbk && code == 0x20AC) {
        length = 1;
        mbcs[0] = 0x80;
        return 0;
    }
    if (!gbk && eucCnSingleByte(code)) {
        length = 1;
        mbcs[0] = static_cast<uint8_t>(code);
        return 0;
    }
    if (code > 0xFFFF) return CES_ERROR_UNASSIGNED_CODE;
    const auto& reverse = cp936Reverse();
    const uint16_t packed = (gbk ? reverse.gbk : reverse.eucCn)[code];
    if (packed == 0) return CES_ERROR_UNASSIGNED_CODE;
    mbcs[0] = static_cast<uint8_t>(packed >> 8);
    mbcs[1] = static_cast<uint8_t>(packed & 0xFF);
    length = 2;
    return 0;
}

constexpr uint8_t GB18030_2000_TAG[8] = {'G', 'B', '1', '8', '-', '0', '0', 0};
constexpr uint8_t GB18030_2005_TAG[8] = {'G', 'B', '1', '8', '-', '0', '5', 0};
constexpr uint8_t GB18030_2022_TAG[8] = {'G', 'B', '1', '8', '-', '2', '2', 0};
constexpr uint32_t GB_CELLS = 126 * 190;

struct Gb18030Tables {
    std::span<const uint32_t[3]> twoByte;
    std::span<const uint32_t[3]> fourByte;
    bool edition2005;
    uint8_t defaultRange;
};

struct Gb18030Range {
    int value;
    bool fourByteBmp;
    bool firstSupplementary;
    bool lastSupplementary;
};

constexpr Gb18030Tables GB18030_2000{Gb18030::TWO_BYTE_2000, Gb18030::FOUR_BYTE_2000, false, 1};
constexpr Gb18030Tables GB18030_2005{Gb18030::TWO_BYTE_2000, Gb18030::FOUR_BYTE_2000, true, 3};
constexpr Gb18030Tables GB18030_2022{Gb18030::TWO_BYTE_2000, Gb18030::FOUR_BYTE_2000, true, 3};
constexpr Gb18030Range GB18030_RANGES[6] = {
    {0, false, false, false}, {1, true, false, false}, {2, false, false, false}, {3, true, false, false}, {5, true, true, false}, {7, true, true, true},
};
constexpr uint32_t GB18030_SUPPLEMENTARY_FIRST = 0x10000;
constexpr uint32_t GB18030_SUPPLEMENTARY_LAST = 0x10FFFF;
constexpr uint32_t GB18030_SWAPPED_CELL = (0xA8 - 0x81) * 190 + (0xBC - 0x41);
constexpr uint32_t GB18030_SWAPPED_LINEAR = (5 * 126 + (0xF4 - 0x81)) * 10 + 7;

bool mapsGb18030Supplementary(const Gb18030Tables& tables, uint32_t code) {
    return tables.edition2005 && code >= 0x20000 && code <= 0x2FFFF;
}

const Gb18030Tables* gb18030TablesFromBytes(const uint8_t* bytes) {
    if (matchesSheetTag(bytes, GB18030_2000_TAG)) return &GB18030_2000;
    if (matchesSheetTag(bytes, GB18030_2005_TAG)) return &GB18030_2005;
    if (matchesSheetTag(bytes, GB18030_2022_TAG)) return &GB18030_2022;
    return nullptr;
}

const Gb18030Tables* gb18030Tables(const void* profile) {
    uint8_t bytes[8]{};
    if (!copyProfileTag(profile, bytes)) return nullptr;
    return gb18030TablesFromBytes(bytes);
}

bool isGb18030(const void* profile) {
    return gb18030Tables(profile) != nullptr;
}

const Gb18030Range* gb18030Range(int value) {
    const auto found = std::find_if(std::begin(GB18030_RANGES), std::end(GB18030_RANGES), [value](const Gb18030Range& range) { return range.value == value; });
    return found == std::end(GB18030_RANGES) ? nullptr : found;
}

bool gb18030FourByteMapped(const void* profile, const Gb18030Tables& tables, uint32_t code) {
    uint8_t stored = 0;
    if (!CesGuest::CopyIn(&stored, static_cast<const uint8_t*>(profile) + GB_RANGE_BYTE, sizeof(stored))) return false;
    const Gb18030Range* range = gb18030Range(stored);
    if (!range) throw std::runtime_error("GB 18030 profile: the sheet holds no valid four-byte range");
    if (code <= 0xFFFF) return range->fourByteBmp;
    if (stored == tables.defaultRange) return mapsGb18030Supplementary(tables, code);
    if (code == GB18030_SUPPLEMENTARY_FIRST) return range->firstSupplementary;
    if (code == GB18030_SUPPLEMENTARY_LAST) return range->lastSupplementary;
    throw std::runtime_error("GB 18030 profile: four-byte range " + std::to_string(stored) + " of this edition is not implemented for supplementary characters other than U+10000 and U+10FFFF");
}

bool isGb(const void* profile) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && (matchesSheetTag(bytes, GBK_TAG) || gb18030TablesFromBytes(bytes) != nullptr);
}

const uint32_t* findRun(std::span<const uint32_t[3]> runs, uint32_t key) {
    const auto next = std::upper_bound(runs.begin(), runs.end(), key, [](uint32_t value, const uint32_t (&run)[3]) { return value < run[0]; });
    if (next == runs.begin()) return nullptr;
    const uint32_t* run = *std::prev(next);
    return key - run[0] < run[2] ? run : nullptr;
}

uint32_t gb18030Cell(const Gb18030Tables& tables, uint32_t cell) {
    if (tables.edition2005 && cell == GB18030_SWAPPED_CELL) return 0x1E3F;
    const uint32_t* run = findRun(tables.twoByte, cell);
    return run ? run[1] + cell - run[0] : Cp936::TO_UCS2[cell];
}

uint32_t gbkUserDefined(uint32_t cell) {
    const uint32_t code = gb18030Cell(GB18030_2000, cell);
    return code >= GBK_UDA_DECODED_FIRST && code <= GB_UDA_LAST ? code : 0;
}

void putGbLinear(uint32_t linear, uint8_t* mbcs) {
    mbcs[3] = static_cast<uint8_t>(0x30 + linear % 10);
    linear /= 10;
    mbcs[2] = static_cast<uint8_t>(0x81 + linear % 126);
    linear /= 126;
    mbcs[1] = static_cast<uint8_t>(0x30 + linear % 10);
    mbcs[0] = static_cast<uint8_t>(0x81 + linear / 10);
}

void putGbCell(uint32_t cell, uint8_t* mbcs) {
    const uint32_t column = cell % 190;
    mbcs[0] = static_cast<uint8_t>(0x81 + cell / 190);
    mbcs[1] = static_cast<uint8_t>(column < 0x3F ? 0x40 + column : 0x41 + column);
}

int decodeGb18030(const void* profile, const Gb18030Tables& tables, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    const uint8_t lead = mbcs[0];
    if (lead < 0x80) {
        length = 1;
        code = lead;
        return 0;
    }
    if (lead == 0x80 || lead == 0xFF) return rejectLead(length);
    if (mbcsMax < 2) return needBytes(2, length);
    const uint8_t second = mbcs[1];
    if (second >= 0x30 && second <= 0x39) {
        if (stopsAtNul(mbcs, mbcsMax, 2, 4, length)) return CES_ERROR_INVALID_ENCODE;
        if (mbcsMax < 4) return needBytes(4, length);
        if (mbcs[2] < 0x81 || mbcs[2] == 0xFF || mbcs[3] < 0x30 || mbcs[3] > 0x39) return rejectTrail(mbcs[2], 4, length);
        const uint32_t linear = (((lead - 0x81) * 10 + (second - 0x30)) * 126 + (mbcs[2] - 0x81)) * 10 + (mbcs[3] - 0x30);
        const uint32_t* run = findRun(tables.fourByte, linear);
        if (!run) return unassigned(4, length);
        code = tables.edition2005 && linear == GB18030_SWAPPED_LINEAR ? 0xE7C7 : run[1] + linear - run[0];
        if (!gb18030FourByteMapped(profile, tables, code)) return unassigned(4, length);
        length = 4;
        return 0;
    }
    if (second < 0x40 || second == 0x7F || second == 0xFF) return rejectTrail(second, 2, length);
    code = gb18030Cell(tables, (lead - 0x81) * 190 + (second < 0x7F ? second - 0x40 : second - 0x41));
    if (isGbUda(code) && !gbUdaMapped(profile)) return unassigned(2, length);
    length = 2;
    return 0;
}

struct Gb18030ReverseTable {
    std::array<uint16_t, 65536> bmp{};
    std::vector<std::pair<uint32_t, uint16_t>> nonBmp;
};

const Gb18030ReverseTable& gb18030Reverse(const Gb18030Tables& tables) {
    const auto build = [](const Gb18030Tables& source) {
        Gb18030ReverseTable built{};
        for (uint32_t cell = 0; cell < GB_CELLS; ++cell) {
            const uint32_t code = gb18030Cell(source, cell);
            if (code <= 0xFFFF) {
                uint8_t pair[2];
                putGbCell(cell, pair);
                if (built.bmp[code] == 0) {
                    built.bmp[code] = static_cast<uint16_t>((static_cast<uint16_t>(pair[0]) << 8) | pair[1]);
                }
            } else {
                built.nonBmp.emplace_back(code, static_cast<uint16_t>(cell));
            }
        }
        std::sort(built.nonBmp.begin(), built.nonBmp.end());
        return built;
    };
    static const auto reverse2000 = build(GB18030_2000);
    static const auto reverse2005 = build(GB18030_2005);
    return tables.edition2005 ? reverse2005 : reverse2000;
}

int encodeGb18030(const void* profile, const Gb18030Tables& tables, uint32_t code, uint8_t* mbcs, uint32_t& length) {
    if (code < 0x80) {
        length = 1;
        mbcs[0] = static_cast<uint8_t>(code);
        return 0;
    }
    if (isGbUda(code) && !gbUdaMapped(profile)) return CES_ERROR_UNASSIGNED_CODE;
    const auto& reverse = gb18030Reverse(tables);
    if (code <= 0xFFFF) {
        const uint16_t packed = reverse.bmp[code];
        if (packed != 0) {
            mbcs[0] = static_cast<uint8_t>(packed >> 8);
            mbcs[1] = static_cast<uint8_t>(packed & 0xFF);
            length = 2;
            return 0;
        }
    } else if (!reverse.nonBmp.empty()) {
        const auto found = std::lower_bound(reverse.nonBmp.begin(), reverse.nonBmp.end(), std::pair<uint32_t, uint16_t>(code, 0));
        if (found != reverse.nonBmp.end() && found->first == code) {
            putGbCell(found->second, mbcs);
            length = 2;
            return 0;
        }
    }
    if (!gb18030FourByteMapped(profile, tables, code)) return CES_ERROR_UNASSIGNED_CODE;
    if (tables.edition2005 && code == 0xE7C7) {
        putGbLinear(GB18030_SWAPPED_LINEAR, mbcs);
        length = 4;
        return 0;
    }
    for (const auto& run : tables.fourByte) {
        if (code - run[1] >= run[2]) continue;
        putGbLinear(run[0] + code - run[1], mbcs);
        length = 4;
        return 0;
    }
    return CES_ERROR_UNASSIGNED_CODE;
}

bool sjisToJis(uint8_t lead, uint8_t trail, int& row, int& cell) {
    if (!((lead >= 0x81 && lead <= 0x9F) || (lead >= 0xE0 && lead <= 0xFC))) return false;
    if (trail < 0x40 || trail == 0x7F || trail > 0xFC) return false;
    row = lead <= 0x9F ? (lead - 0x81) * 2 + 1 : (lead - 0xE0) * 2 + 63;
    if (trail >= 0x9F) {
        row += 1;
        cell = trail - 0x9E;
    } else {
        cell = trail > 0x7E ? trail - 0x40 : trail - 0x3F;
    }
    return true;
}

void jisToSjis(int row, int cell, uint8_t& lead, uint8_t& trail) {
    if (row % 2 != 0) {
        lead = static_cast<uint8_t>(row < 63 ? 0x81 + (row - 1) / 2 : 0xE0 + (row - 63) / 2);
        trail = static_cast<uint8_t>(cell <= 63 ? cell + 0x3F : cell + 0x40);
    } else {
        lead = static_cast<uint8_t>(row < 63 ? 0x81 + (row - 2) / 2 : 0xE0 + (row - 64) / 2);
        trail = static_cast<uint8_t>(cell + 0x9E);
    }
}

constexpr uint8_t JIS_X0213_PLANE2_ROWS[26] = {1, 8, 3, 4, 5, 12, 13, 14, 15, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94};

bool isSjisSingle(uint8_t byte) {
    return byte < 0x80 || (byte >= 0xA1 && byte <= 0xDF);
}

bool contextProfile(const void* context, const void*& profile) {
    profile = nullptr;
    return CesGuest::CopyIn(&profile, context, sizeof(profile));
}

constexpr uint8_t EUC_KR_TAG[8] = {'E', 'U', 'C', 'K', 'R', '9', '4', 0};
constexpr uint8_t UHC_TAG[8] = {'U', 'H', 'C', 'C', 'P', '9', '4', 0};
constexpr uint8_t BIG5_TAG[8] = {'B', 'I', 'G', '5', 'C', '9', '5', 0};
constexpr uint16_t BIG5_LAST_CELL[2] = {0x5341, 0x5345};

bool isEucKr(const void* profile) {
    return hasSheetTag(profile, EUC_KR_TAG);
}

bool isUhc(const void* profile) {
    return hasSheetTag(profile, UHC_TAG);
}

bool isBig5(const void* profile) {
    return hasSheetTag(profile, BIG5_TAG);
}

enum class MbcsKind : uint8_t {
    Invalid,
    Sbc,
    EucJis2004,
    Sjis2004,
    EucKr,
    Uhc,
    Big5,
    Gb18030_2000,
    Gb18030_2005,
    EucCn,
    Gbk,
    Sjis,
    SjisX0208,
    EucJpScalar,
    EucJpX0208,
    EucJpX0208Ss2,
    EucJpX0208Ss3,
};

struct ClassifiedProfile {
    const void* profile = nullptr;
    MbcsKind kind = MbcsKind::Invalid;
    uint8_t sbcIndex = 0;
};

ClassifiedProfile classifyMbcsProfile(const void* profile) {
    if (!profile) return {};
    if (const uint8_t idx = sbcProfileIndex(profile); idx != 0) return {profile, MbcsKind::Sbc, idx};
    uint8_t bytes[8]{};
    if (!copyProfileTag(profile, bytes)) return {};
    if (matchesTag(bytes, EUC_JIS2004_TAG)) return {profile, MbcsKind::EucJis2004, 0};
    if (matchesTag(bytes, SJIS2004_TAG)) return {profile, MbcsKind::Sjis2004, 0};
    const uint8_t sheetIdx = bytes[7] <= std::size(PROFILES) ? bytes[7] : 0;
    if (matchesSheetTag(bytes, EUC_KR_TAG)) return {profile, MbcsKind::EucKr, sheetIdx};
    if (matchesSheetTag(bytes, UHC_TAG)) return {profile, MbcsKind::Uhc, sheetIdx};
    if (matchesSheetTag(bytes, BIG5_TAG)) return {profile, MbcsKind::Big5, sheetIdx};
    if (matchesSheetTag(bytes, GB18030_2000_TAG)) return {profile, MbcsKind::Gb18030_2000, sheetIdx};
    if (matchesSheetTag(bytes, GB18030_2005_TAG) || matchesSheetTag(bytes, GB18030_2022_TAG)) return {profile, MbcsKind::Gb18030_2005, sheetIdx};
    if (matchesSheetTag(bytes, EUC_CN_TAG)) return {profile, MbcsKind::EucCn, sheetIdx};
    if (matchesSheetTag(bytes, GBK_TAG)) return {profile, MbcsKind::Gbk, sheetIdx};
    if (matchesSheetTag(bytes, SJIS_TAG)) return {profile, MbcsKind::Sjis, sheetIdx};
    if (matchesSheetTag(bytes, SJIS_X0208_TAG)) return {profile, MbcsKind::SjisX0208, sheetIdx};
    if (matchesSheetTag(bytes, EUC_JP_TAG)) return {profile, MbcsKind::EucJpScalar, sheetIdx};
    if (matchesSheetTag(bytes, EUC_JP_X0208_TAG)) return {profile, MbcsKind::EucJpX0208, sheetIdx};
    if (matchesSheetTag(bytes, EUC_JP_X0208_SS2_TAG)) return {profile, MbcsKind::EucJpX0208Ss2, sheetIdx};
    if (matchesSheetTag(bytes, EUC_JP_X0208_SS3_TAG)) return {profile, MbcsKind::EucJpX0208Ss3, sheetIdx};
    return {};
}

bool isMbcs(const void* profile) {
    return classifyMbcsProfile(profile).kind != MbcsKind::Invalid;
}

int setSheetSbcs(void* sheet, const void* sbcs, bool family, std::initializer_list<const uint8_t*> accepted) {
    if (!sheet || !sbcs || !family) return CES_ERROR_INVALID_PROFILE;
    if (std::find(accepted.begin(), accepted.end(), static_cast<const uint8_t*>(sbcs)) == accepted.end()) return CES_ERROR_INVALID_PROFILE;
    const uint8_t index = sbcProfileIndex(sbcs);
    if (index == 0) return CES_ERROR_INVALID_PROFILE;
    return CesGuest::CopyOut(static_cast<uint8_t*>(sheet) + 7, &index, sizeof(index)) ? 0 : CES_ERROR_INVALID_PROFILE;
}

struct Replacement {
    uint32_t value;
    uint8_t kind;
};

std::mutex& replacementMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<const void*, Replacement>& contextReplacements() {
    static std::unordered_map<const void*, Replacement> replacements;
    return replacements;
}

Replacement contextReplacement(const void* context) {
    const std::lock_guard<std::mutex> lock(replacementMutex());
    const auto found = contextReplacements().find(context);
    return found == contextReplacements().end() ? Replacement{} : found->second;
}

void setContextReplacementEntry(const void* context, Replacement replacement) {
    const std::lock_guard<std::mutex> lock(replacementMutex());
    if (replacement.kind == 0) contextReplacements().erase(context);
    else contextReplacements()[context] = replacement;
}

int encodeMbcs(const void* profile, uint32_t code, uint8_t* mbcs, uint32_t& length);

int setContextReplacement(void* context, uint32_t value, uint8_t kind) {
    if (!context) return CES_ERROR_INVALID_PARAMETER;
    const void* profile = nullptr;
    if (!contextProfile(context, profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!isMbcs(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (kind == 1 && (value > 0xFFFF || (value > 0xFF && (value >> 8) < 0x80))) return CES_ERROR_ILLEGAL_CODE;
    if (kind == 2 && value != 0) {
        if (value > 0x10FFFF) return CES_ERROR_INVALID_ENCODE;
        if (value >= 0xD800 && value <= 0xDFFF) return CES_ERROR_ILLEGAL_CODE;
        uint8_t encoded[4];
        uint32_t size = 0;
        if (const int result = encodeMbcs(profile, value, encoded, size); result != 0) return result;
    }
    if (value == 0) kind = 0;
    setContextReplacementEntry(context, Replacement{value, kind});
    return 0;
}

int decodeCp949(bool unified, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    const uint8_t lead = mbcs[0];
    if (lead < 0x80) {
        length = 1;
        code = lead;
        return 0;
    }
    if (lead < (unified ? 0x81 : 0xA1) || lead == 0xFF) return rejectLead(length);
    if (mbcsMax < 2) return needBytes(2, length);
    const uint8_t trail = mbcs[1];
    const bool extended = unified && ((trail >= 0x41 && trail <= 0x5A) || (trail >= 0x61 && trail <= 0x7A) || (trail >= 0x81 && trail <= 0xA0));
    if (!extended && (trail < 0xA1 || trail == 0xFF)) return rejectTrail(trail, 2, length);
    length = 2;
    code = Cp949::TO_UCS2[(lead - 0x81) * 190 + (trail - 0x41)];
    return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
}

int decodeCp950(const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    const uint8_t lead = mbcs[0];
    if (lead < 0x80) {
        length = 1;
        code = lead;
        return 0;
    }
    if (lead == 0x80 || lead == 0xFF) return rejectLead(length);
    if (mbcsMax < 2) return needBytes(2, length);
    const uint8_t trail = mbcs[1];
    if (trail < 0x40 || (trail > 0x7E && trail < 0xA1) || trail == 0xFF) return rejectTrail(trail, 2, length);
    if (lead < 0xA1 || lead > 0xF9) return unassigned(2, length);
    length = 2;
    code = Cp950::TO_UCS2[(lead - 0xA1) * 157 + (trail < 0xA1 ? trail - 0x40 : trail - 0xA1 + 63)];
    return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
}

const std::array<uint16_t, 65536>& cp949Reverse() {
    static const auto reverse = [] {
        std::array<uint16_t, 65536> table{};
        for (uint32_t cell = 0; cell < 126 * 190; ++cell) {
            const uint16_t code = Cp949::TO_UCS2[cell];
            if (code != 0 && table[code] == 0) table[code] = static_cast<uint16_t>((0x81 + cell / 190) << 8 | (0x41 + cell % 190));
        }
        return table;
    }();
    return reverse;
}

const std::array<uint16_t, 65536>& cp950Reverse() {
    static const auto reverse = [] {
        std::array<uint16_t, 65536> table{};
        for (uint32_t cell = 0; cell < 89 * 157; ++cell) {
            const uint16_t code = Cp950::TO_UCS2[cell];
            if (code == 0) continue;
            const uint32_t column = cell % 157;
            const uint32_t trail = column < 63 ? 0x40 + column : 0xA1 + column - 63;
            const auto bytes = static_cast<uint16_t>((0xA1 + cell / 157) << 8 | trail);
            if (table[code] == 0 || std::find(std::begin(BIG5_LAST_CELL), std::end(BIG5_LAST_CELL), code) != std::end(BIG5_LAST_CELL)) {
                table[code] = bytes;
            }
        }
        return table;
    }();
    return reverse;
}

int encodeDbcs(const std::array<uint16_t, 65536>& reverse, bool euc, uint32_t code, uint8_t* mbcs, uint32_t& length) {
    if (code < 0x80) {
        length = 1;
        mbcs[0] = static_cast<uint8_t>(code);
        return 0;
    }
    if (code > 0xFFFF) return CES_ERROR_UNASSIGNED_CODE;
    const uint16_t bytes = reverse[code];
    if (bytes == 0) return CES_ERROR_UNASSIGNED_CODE;
    if (euc && ((bytes >> 8) < 0xA1 || (bytes & 0xFF) < 0xA1)) return CES_ERROR_UNASSIGNED_CODE;
    length = 2;
    mbcs[0] = static_cast<uint8_t>(bytes >> 8);
    mbcs[1] = static_cast<uint8_t>(bytes & 0xFF);
    return 0;
}

bool jisX0212RowEmpty(uint8_t row) {
    for (uint32_t cell = 0; cell < 94; ++cell) {
        if (JisX0212::TO_UCS2[(row - 0xA1) * 94 + cell] != 0) return false;
    }
    return true;
}

int decodeEucJpScalar(const uint8_t* euc, uint32_t eucMax, uint32_t& length, uint32_t& code) {
    const uint8_t lead = euc[0];
    length = 1;
    if (lead == 0x0E || lead == 0xA0 || lead == 0xFF) return CES_ERROR_INVALID_ENCODE;
    if (lead < 0xA0 && lead != 0x8E && lead != 0x8F) {
        code = lead;
        return 0;
    }
    const uint32_t needed = lead == 0x8F ? 3 : 2;
    for (uint32_t i = 1; i < needed && i < eucMax; ++i) {
        if (euc[i] == 0) {
            length = i;
            return CES_ERROR_INVALID_ENCODE;
        }
    }
    length = needed;
    if (eucMax < needed) return CES_ERROR_SRC_BUFFER_END;
    const uint8_t trail = euc[1];
    if (lead == 0x8E) {
        if (trail >= 0xA1 && trail <= 0xDF) {
            code = 0xFF61 + (trail - 0xA1);
            return 0;
        }
        return trail >= 0xE0 && trail <= 0xFE ? CES_ERROR_UNASSIGNED_CODE : CES_ERROR_INVALID_ENCODE;
    }
    if (lead == 0x8F) {
        if (trail < 0xA1 || trail > 0xFE || euc[2] < 0xA1 || euc[2] > 0xFE) return CES_ERROR_INVALID_ENCODE;
        return jisX0212RowEmpty(trail) ? CES_ERROR_UNASSIGNED_CODE : CES_ERROR_INVALID_ENCODE;
    }
    if (trail < 0xA1 || trail > 0xFE) return CES_ERROR_INVALID_ENCODE;
    code = JisX0208::TO_UCS2[(lead - 0xA1) * 94 + (trail - 0xA1)];
    return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
}

int decodeEucJpStrict(bool strictX0208, bool allowSs2, bool allowSs3, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    const uint8_t lead = mbcs[0];
    if (lead < 0x80) {
        length = 1;
        code = lead;
        return 0;
    }
    if (lead == 0x8E && allowSs2) {
        if (mbcsMax < 2) return needBytes(2, length);
        if (mbcs[1] < 0xA1 || mbcs[1] > 0xDF) return rejectTrail(mbcs[1], 2, length);
        length = 2;
        code = 0xFF61 + (mbcs[1] - 0xA1);
        return 0;
    }
    if (lead >= 0xA1 && lead <= 0xFE) {
        if (mbcsMax < 2) return needBytes(2, length);
        if (mbcs[1] < 0xA1 || mbcs[1] > 0xFE) return rejectTrail(mbcs[1], 2, length);
        length = 2;
        code = jisX0208ToUnicode(strictX0208 ? JisStrict::Euc : JisStrict::None, (lead - 0xA1) * 94 + (mbcs[1] - 0xA1));
        return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
    }
    if (lead == 0x8F && allowSs3) {
        if (stopsAtNul(mbcs, mbcsMax, 1, 3, length)) return CES_ERROR_INVALID_ENCODE;
        if (mbcsMax < 3) return needBytes(3, length);
        if (mbcs[1] < 0xA1 || mbcs[1] > 0xFE || mbcs[2] < 0xA1 || mbcs[2] > 0xFE) return rejectTrail(mbcs[1], 3, length);
        length = 3;
        code = JisX0212::TO_UCS2[(mbcs[1] - 0xA1) * 94 + (mbcs[2] - 0xA1)];
        return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
    }
    return rejectLead(length);
}

int decodeEucJp(const void* profile, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    uint8_t bytes[8]{};
    if (!copyProfileTag(profile, bytes)) return CES_ERROR_INVALID_PARAMETER;
    if (matchesSheetTag(bytes, EUC_JP_TAG)) return decodeEucJpScalar(mbcs, mbcsMax, length, code);
    return decodeEucJpStrict(isEucJpX0208Bytes(bytes), !matchesSheetTag(bytes, EUC_JP_X0208_TAG), matchesSheetTag(bytes, EUC_JP_X0208_SS3_TAG), mbcs, mbcsMax, length, code);
}

constexpr JisChange JIS_X0213_FALLBACKS[2] = {{0x216F, 0x00A5}, {0x2131, 0x203E}};
constexpr uint8_t JIS_X0212_PLANE = 3;

bool isJisX0213Plane2Row(uint32_t row) {
    return std::find(std::begin(JIS_X0213_PLANE2_ROWS), std::end(JIS_X0213_PLANE2_ROWS), static_cast<uint8_t>(row)) != std::end(JIS_X0213_PLANE2_ROWS);
}

constexpr uint16_t JIS_X0213_TWO_CODE_POINT_CELLS[25] = {
    0x0457, 0x0458, 0x0459, 0x045A, 0x045B, 0x0557, 0x0558, 0x0559, 0x055A, 0x055B, 0x055C, 0x055D, 0x055E,
    0x0658, 0x0B24, 0x0B28, 0x0B29, 0x0B2A, 0x0B2B, 0x0B2C, 0x0B2D, 0x0B2E, 0x0B2F, 0x0B45, 0x0B46,
};

bool isJisX0213Assigned(uint32_t plane, uint32_t row, uint32_t cell) {
    const uint32_t index = (row - 1) * 94 + (cell - 1);
    if (plane == 2) return JisX0213::PLANE2[index] != 0;
    if (JisX0213::PLANE1[index] != 0) return true;
    return std::find(std::begin(JIS_X0213_TWO_CODE_POINT_CELLS), std::end(JIS_X0213_TWO_CODE_POINT_CELLS), static_cast<uint16_t>(row << 8 | cell)) != std::end(JIS_X0213_TWO_CODE_POINT_CELLS);
}

uint32_t jisLevel(uint32_t plane, uint32_t row, uint32_t cell) {
    if (plane == 2) return 4;
    if (!isCp932ExtensionRow(row) && JisX0208::TO_UCS2[(row - 1) * 94 + (cell - 1)] != 0) return row <= 47 ? 1 : 2;
    return 3;
}

struct Jis2004ReverseEntry {
    uint32_t code;
    uint16_t packed;
};

struct Jis2004ReverseTable {
    std::array<uint16_t, 65536> bmp{};
    std::vector<Jis2004ReverseEntry> nonBmp;
};

const Jis2004ReverseTable& jis2004Reverse() {
    static const auto reverse = [] {
        Jis2004ReverseTable built{};
        const auto add = [&](uint32_t code, uint16_t cell, uint8_t plane) {
            if (code == 0) return;
            const auto packed = static_cast<uint16_t>((static_cast<uint16_t>(plane) << 14) | cell);
            if (code <= 0xFFFF) {
                if (built.bmp[code] == 0) built.bmp[code] = packed;
            } else {
                built.nonBmp.push_back({code, packed});
            }
        };
        for (uint8_t plane = 1; plane <= 2; ++plane) {
            const uint32_t* table = plane == 1 ? JisX0213::PLANE1 : JisX0213::PLANE2;
            for (uint32_t cell = 0; cell < 94 * 94; ++cell) add(table[cell], static_cast<uint16_t>(cell), plane);
        }
        for (const JisChange& fallback : JIS_X0213_FALLBACKS) add(fallback.code, static_cast<uint16_t>(jisIndex(fallback.jis)), 1);
        for (uint32_t cell = 0; cell < 94 * 94; ++cell) {
            if (!isJisX0213Plane2Row(cell / 94 + 1)) add(JisX0212::TO_UCS2[cell], static_cast<uint16_t>(cell), JIS_X0212_PLANE);
        }
        std::stable_sort(built.nonBmp.begin(), built.nonBmp.end(), [](const Jis2004ReverseEntry& a, const Jis2004ReverseEntry& b) { return a.code < b.code; });
        return built;
    }();
    return reverse;
}

bool lookupJis2004(uint32_t code, uint16_t& cell, uint8_t& plane) {
    const auto& reverse = jis2004Reverse();
    uint16_t packed = 0;
    if (code <= 0xFFFF) {
        packed = reverse.bmp[code];
    } else {
        const auto found = std::lower_bound(reverse.nonBmp.begin(), reverse.nonBmp.end(), code, [](const Jis2004ReverseEntry& entry, uint32_t value) { return entry.code < value; });
        if (found != reverse.nonBmp.end() && found->code == code) packed = found->packed;
    }
    if (packed == 0) return false;
    plane = static_cast<uint8_t>(packed >> 14);
    cell = static_cast<uint16_t>(packed & 0x3FFF);
    return true;
}

int decodeJis2004(bool sjis, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    const uint8_t lead = mbcs[0];
    if (lead < 0x80) {
        length = 1;
        code = lead;
        return 0;
    }
    if (sjis) {
        if (lead >= 0xA1 && lead <= 0xDF) {
            length = 1;
            code = 0xFF61 + (lead - 0xA1);
            return 0;
        }
        if (!((lead >= 0x81 && lead <= 0x9F) || (lead >= 0xE0 && lead <= 0xFC))) return rejectLead(length);
        if (mbcsMax < 2) return needBytes(2, length);
        int row = 0;
        int cell = 0;
        if (!sjisToJis(lead, mbcs[1], row, cell)) return rejectTrail(mbcs[1], 2, length);
        length = 2;
        if (row <= 94) code = JisX0213::PLANE1[(row - 1) * 94 + (cell - 1)];
        else code = JisX0213::PLANE2[(JIS_X0213_PLANE2_ROWS[row - 95] - 1) * 94 + (cell - 1)];
        return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
    }
    if (lead == 0x8E) {
        if (mbcsMax < 2) return needBytes(2, length);
        if (mbcs[1] < 0xA1 || mbcs[1] > 0xDF) return rejectTrail(mbcs[1], 2, length);
        length = 2;
        code = 0xFF61 + (mbcs[1] - 0xA1);
        return 0;
    }
    if (lead == 0x8F) {
        if (stopsAtNul(mbcs, mbcsMax, 1, 3, length)) return CES_ERROR_INVALID_ENCODE;
        if (mbcsMax < 3) return needBytes(3, length);
        if (mbcs[1] < 0xA1 || mbcs[1] > 0xFE || mbcs[2] < 0xA1 || mbcs[2] > 0xFE) return rejectTrail(mbcs[1], 3, length);
        length = 3;
        const uint32_t cell = (mbcs[1] - 0xA1) * 94 + (mbcs[2] - 0xA1);
        code = isJisX0213Plane2Row(mbcs[1] - 0xA0) ? JisX0213::PLANE2[cell] : JisX0212::TO_UCS2[cell];
        return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
    }
    if (lead < 0xA1 || lead > 0xFE) return rejectLead(length);
    if (mbcsMax < 2) return needBytes(2, length);
    if (mbcs[1] < 0xA1 || mbcs[1] > 0xFE) return rejectTrail(mbcs[1], 2, length);
    length = 2;
    code = JisX0213::PLANE1[(lead - 0xA1) * 94 + (mbcs[1] - 0xA1)];
    return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
}

int encodeJis2004(bool sjis, uint32_t code, uint8_t* mbcs, uint32_t& length) {
    if (code < 0x80) {
        length = 1;
        mbcs[0] = static_cast<uint8_t>(code);
        return 0;
    }
    if (code >= 0xFF61 && code <= 0xFF9F) {
        const auto byte = static_cast<uint8_t>(0xA1 + (code - 0xFF61));
        if (sjis) {
            length = 1;
            mbcs[0] = byte;
        } else {
            length = 2;
            mbcs[0] = 0x8E;
            mbcs[1] = byte;
        }
        return 0;
    }
    uint16_t cellIndex = 0;
    uint8_t plane = 0;
    if (!lookupJis2004(code, cellIndex, plane)) return CES_ERROR_UNASSIGNED_CODE;
    const int row = cellIndex / 94 + 1;
    const int cell = cellIndex % 94 + 1;
    if (sjis) {
        if (plane == JIS_X0212_PLANE) return CES_ERROR_UNASSIGNED_CODE;
        int sjisRow = row;
        if (plane == 2) {
            const auto* position = std::find(std::begin(JIS_X0213_PLANE2_ROWS), std::end(JIS_X0213_PLANE2_ROWS), static_cast<uint8_t>(row));
            if (position == std::end(JIS_X0213_PLANE2_ROWS)) return CES_ERROR_UNASSIGNED_CODE;
            sjisRow = 95 + static_cast<int>(position - std::begin(JIS_X0213_PLANE2_ROWS));
        }
        jisToSjis(sjisRow, cell, mbcs[0], mbcs[1]);
        length = 2;
        return 0;
    }
    if (plane == 2 || plane == JIS_X0212_PLANE) {
        mbcs[0] = 0x8F;
        mbcs[1] = static_cast<uint8_t>(0xA0 + row);
        mbcs[2] = static_cast<uint8_t>(0xA0 + cell);
        length = 3;
        return 0;
    }
    mbcs[0] = static_cast<uint8_t>(0xA0 + row);
    mbcs[1] = static_cast<uint8_t>(0xA0 + cell);
    length = 2;
    return 0;
}

constexpr uint16_t JIS_UNASSIGNED = 0xFFFF;
constexpr uint16_t JIS_SUPPLEMENTARY_BIT = 0x8000;

std::array<uint16_t, 65536> buildJisReverse(JisStrict strict) {
    std::array<uint16_t, 65536> table;
    table.fill(JIS_UNASSIGNED);
    for (uint32_t cell = 0; cell < 94 * 94; ++cell) {
        const uint16_t code = static_cast<uint16_t>(jisX0208ToUnicode(strict, cell));
        if (code != 0 && table[code] == JIS_UNASSIGNED) table[code] = static_cast<uint16_t>(cell);
    }
    if (strict == JisStrict::Euc) {
        for (const JisChange& fallback : JIS_X0208_EUC_FALLBACKS) {
            const auto cell = static_cast<uint16_t>(jisIndex(fallback.jis));
            if (table[fallback.code] == JIS_UNASSIGNED) table[fallback.code] = cell;
        }
    }
    for (uint32_t cell = 0; cell < 94 * 94; ++cell) {
        const uint16_t code = JisX0212::TO_UCS2[cell];
        if (code != 0 && table[code] == JIS_UNASSIGNED) table[code] = static_cast<uint16_t>(cell | JIS_SUPPLEMENTARY_BIT);
    }
    return table;
}

const std::array<uint16_t, 65536>& jisReverse(JisStrict strict) {
    static const auto reverse = buildJisReverse(JisStrict::None);
    static const auto sjisReverse = buildJisReverse(JisStrict::Sjis);
    static const auto eucReverse = buildJisReverse(JisStrict::Euc);
    return strict == JisStrict::Sjis ? sjisReverse : strict == JisStrict::Euc ? eucReverse : reverse;
}

bool lookupJisReverse(const std::array<uint16_t, 65536>& table, uint32_t code, uint16_t& cell, bool& supplementary) {
    if (code > 0xFFFF) return false;
    const uint16_t packed = table[code];
    if (packed == JIS_UNASSIGNED) return false;
    cell = packed & 0x3FFF;
    supplementary = (packed & JIS_SUPPLEMENTARY_BIT) != 0;
    return true;
}

uint32_t jisAlias(uint32_t code) {
    switch (code) {
    case 0x00A2: return 0xFFE0;
    case 0x00A3: return 0xFFE1;
    case 0x00A5: return 0xFFE5;
    case 0x00AC: return 0xFFE2;
    case 0x2014: return 0x2015;
    case 0x2016: return 0x2225;
    case 0x203E: return 0xFFE3;
    case 0x2212: return 0xFF0D;
    case 0x301C: return 0xFF5E;
    default: return code;
    }
}

int decodeSjis(bool strict, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    const uint8_t lead = mbcs[0];
    if (lead < 0x80) {
        length = 1;
        code = strict ? sjisX0208Single(lead) : lead;
        return 0;
    }
    if (lead >= 0xA1 && lead <= 0xDF) {
        length = 1;
        code = 0xFF61 + (lead - 0xA1);
        return 0;
    }
    if ((lead >= 0x81 && lead <= 0x9F) || (lead >= 0xE0 && lead <= 0xFC)) {
        if (mbcsMax < 2) return needBytes(2, length);
        const uint8_t trail = mbcs[1];
        if (trail < 0x40 || trail == 0x7F || trail > 0xFC) return rejectTrail(trail, 2, length);
        if (lead >= 0xFA && !strict) {
            const uint32_t trailIdx = trail < 0x7F ? trail - 0x40 : trail - 0x41;
            const uint32_t offset = (lead - 0xFA) * 188 + trailIdx;
            if (offset <= 387) {
                if (offset < 28) {
                    code = CP932_IBM_HEAD[offset];
                    length = 2;
                    return 0;
                }
                const uint32_t kanjiIdx = offset - 28;
                const int row = 89 + kanjiIdx / 94;
                const int cell = 1 + kanjiIdx % 94;
                code = JisX0208::TO_UCS2[(row - 1) * 94 + (cell - 1)];
                if (code == 0) return unassigned(2, length);
                length = 2;
                return 0;
            }
            return unassigned(2, length);
        }
        int row = 0;
        int cell = 0;
        sjisToJis(lead, trail, row, cell);
        if (row < 1 || row > 94 || cell < 1 || cell > 94) return unassigned(2, length);
        code = jisX0208ToUnicode(strict ? JisStrict::Sjis : JisStrict::None, (row - 1) * 94 + (cell - 1));
        if (code == 0) return unassigned(2, length);
        length = 2;
        return 0;
    }
    return rejectLead(length);
}

int encodeSjis(bool strict, uint32_t code, uint8_t* mbcs, uint32_t& length) {
    if (strict && (code == 0x00A5 || code == 0x203E)) {
        length = 1;
        mbcs[0] = code == 0x00A5 ? 0x5C : 0x7E;
        return 0;
    }
    if (code < 0x80 && !(strict && (code == 0x5C || code == 0x7E))) {
        length = 1;
        mbcs[0] = static_cast<uint8_t>(code);
        return 0;
    }
    if (!strict && code <= 0x9F) return CES_ERROR_UNSUPPORTED_CODE;
    if (!strict && code == 0xFEFF) {
        length = 0;
        return 0;
    }
    if (!strict) code = jisAlias(code);
    if (code >= 0xFF61 && code <= 0xFF9F) {
        length = 1;
        mbcs[0] = static_cast<uint8_t>(0xA1 + (code - 0xFF61));
        return 0;
    }
    uint16_t cell = 0;
    bool supplementary = false;
    if (!lookupJisReverse(jisReverse(strict ? JisStrict::Sjis : JisStrict::None), code, cell, supplementary) || supplementary) {
        return CES_ERROR_UNASSIGNED_CODE;
    }
    jisToSjis(cell / 94 + 1, cell % 94 + 1, mbcs[0], mbcs[1]);
    length = 2;
    return 0;
}

int encodeEucJp(bool strict, bool allowSs2, bool allowSs3, uint32_t code, uint8_t* mbcs, uint32_t& length) {
    if (!strict && code == 0x0E) return CES_ERROR_UNASSIGNED_CODE;
    if (code < 0x80 || (!strict && code < 0xA0 && code != 0x8E && code != 0x8F)) {
        length = 1;
        mbcs[0] = static_cast<uint8_t>(code);
        return 0;
    }
    if (!strict && code == 0xFEFF) {
        length = 0;
        return 0;
    }
    if (!strict) code = jisAlias(code);
    if (code >= 0xFF61 && code <= 0xFF9F) {
        if (!allowSs2) return CES_ERROR_UNASSIGNED_CODE;
        length = 2;
        mbcs[0] = 0x8E;
        mbcs[1] = static_cast<uint8_t>(0xA1 + (code - 0xFF61));
        return 0;
    }
    uint16_t cell = 0;
    bool supplementary = false;
    if (!lookupJisReverse(jisReverse(strict ? JisStrict::Euc : JisStrict::None), code, cell, supplementary) || (supplementary && !allowSs3)) {
        return CES_ERROR_UNASSIGNED_CODE;
    }
    if (supplementary) {
        length = 3;
        mbcs[0] = 0x8F;
        mbcs[1] = static_cast<uint8_t>(0xA1 + cell / 94);
        mbcs[2] = static_cast<uint8_t>(0xA1 + cell % 94);
        return 0;
    }
    length = 2;
    mbcs[0] = static_cast<uint8_t>(0xA1 + cell / 94);
    mbcs[1] = static_cast<uint8_t>(0xA1 + cell % 94);
    return 0;
}

int decodeMbcsClassified(const ClassifiedProfile& cp, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    if (cp.kind == MbcsKind::Sbc) {
        length = 1;
        return sbcErrorByIndex(cp.sbcIndex, mbcs[0], code);
    }
    if (cp.kind == MbcsKind::EucJis2004 || cp.kind == MbcsKind::Sjis2004) {
        return decodeJis2004(cp.kind == MbcsKind::Sjis2004, mbcs, mbcsMax, length, code);
    }
    if (cp.sbcIndex != 0) {
        const bool sjisFamily = cp.kind == MbcsKind::Sjis || cp.kind == MbcsKind::SjisX0208;
        if (mbcs[0] < 0x80 || (sjisFamily && mbcs[0] >= 0xA1 && mbcs[0] <= 0xDF)) {
            length = 1;
            return sbcToUnicodeByIndex(cp.sbcIndex, mbcs[0], code) ? 0 : CES_ERROR_UNASSIGNED_CODE;
        }
    }
    switch (cp.kind) {
    case MbcsKind::EucKr:
        return decodeCp949(false, mbcs, mbcsMax, length, code);
    case MbcsKind::Uhc:
        return decodeCp949(true, mbcs, mbcsMax, length, code);
    case MbcsKind::Big5:
        return decodeCp950(mbcs, mbcsMax, length, code);
    case MbcsKind::Gb18030_2000:
        return decodeGb18030(cp.profile, GB18030_2000, mbcs, mbcsMax, length, code);
    case MbcsKind::Gb18030_2005:
        return decodeGb18030(cp.profile, GB18030_2005, mbcs, mbcsMax, length, code);
    case MbcsKind::EucCn:
        return decodeGb(cp.profile, false, mbcs, mbcsMax, length, code);
    case MbcsKind::Gbk:
        return decodeGb(cp.profile, true, mbcs, mbcsMax, length, code);
    case MbcsKind::Sjis:
        return decodeSjis(false, mbcs, mbcsMax, length, code);
    case MbcsKind::SjisX0208:
        return decodeSjis(true, mbcs, mbcsMax, length, code);
    case MbcsKind::EucJpScalar:
        return decodeEucJpScalar(mbcs, mbcsMax, length, code);
    case MbcsKind::EucJpX0208:
        return decodeEucJpStrict(true, false, false, mbcs, mbcsMax, length, code);
    case MbcsKind::EucJpX0208Ss2:
        return decodeEucJpStrict(true, true, false, mbcs, mbcsMax, length, code);
    case MbcsKind::EucJpX0208Ss3:
        return decodeEucJpStrict(true, true, true, mbcs, mbcsMax, length, code);
    default:
        return CES_ERROR_INVALID_PARAMETER;
    }
}

int decodeMbcs(const void* profile, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t& length, uint32_t& code) {
    return decodeMbcsClassified(classifyMbcsProfile(profile), mbcs, mbcsMax, length, code);
}

int encodeMbcsClassified(const ClassifiedProfile& cp, uint32_t code, uint8_t* mbcs, uint32_t& length) {
    if (cp.kind == MbcsKind::Sbc) {
        length = 1;
        return unicodeToSbcByIndex(cp.sbcIndex, code, mbcs[0]) ? 0 : CES_ERROR_UNASSIGNED_CODE;
    }
    if (cp.kind == MbcsKind::EucJis2004 || cp.kind == MbcsKind::Sjis2004) {
        return encodeJis2004(cp.kind == MbcsKind::Sjis2004, code, mbcs, length);
    }
    if (cp.sbcIndex != 0) {
        const bool sjisFamily = cp.kind == MbcsKind::Sjis || cp.kind == MbcsKind::SjisX0208;
        const bool eucJpFamily = cp.kind == MbcsKind::EucJpScalar || cp.kind == MbcsKind::EucJpX0208 ||
                                 cp.kind == MbcsKind::EucJpX0208Ss2 || cp.kind == MbcsKind::EucJpX0208Ss3;
        uint8_t byte = 0;
        if (unicodeToSbcByIndex(cp.sbcIndex, code, byte) && (byte < 0x80 || (sjisFamily && byte >= 0xA1 && byte <= 0xDF))) {
            length = 1;
            mbcs[0] = byte;
            return 0;
        }
        if (code == 0x5C && (sjisFamily || eucJpFamily)) {
            length = 2;
            mbcs[0] = sjisFamily ? 0x81 : 0xA1;
            mbcs[1] = sjisFamily ? 0x5F : 0xC0;
            return 0;
        }
        if (code < 0x80 || (sjisFamily && code >= 0xFF61 && code <= 0xFF9F)) return CES_ERROR_UNASSIGNED_CODE;
    }
    switch (cp.kind) {
    case MbcsKind::EucKr:
        return encodeDbcs(cp949Reverse(), true, code, mbcs, length);
    case MbcsKind::Uhc:
        return encodeDbcs(cp949Reverse(), false, code, mbcs, length);
    case MbcsKind::Big5:
        return encodeDbcs(cp950Reverse(), false, code, mbcs, length);
    case MbcsKind::Gb18030_2000:
        return encodeGb18030(cp.profile, GB18030_2000, code, mbcs, length);
    case MbcsKind::Gb18030_2005:
        return encodeGb18030(cp.profile, GB18030_2005, code, mbcs, length);
    case MbcsKind::EucCn:
        return encodeGb(false, code, mbcs, length);
    case MbcsKind::Gbk:
        return encodeGb(true, code, mbcs, length);
    case MbcsKind::Sjis:
        return encodeSjis(false, code, mbcs, length);
    case MbcsKind::SjisX0208:
        return encodeSjis(true, code, mbcs, length);
    case MbcsKind::EucJpScalar:
        return encodeEucJp(false, true, false, code, mbcs, length);
    case MbcsKind::EucJpX0208:
        return encodeEucJp(true, false, false, code, mbcs, length);
    case MbcsKind::EucJpX0208Ss2:
        return encodeEucJp(true, true, false, code, mbcs, length);
    case MbcsKind::EucJpX0208Ss3:
        return encodeEucJp(true, true, true, code, mbcs, length);
    default:
        return CES_ERROR_INVALID_PARAMETER;
    }
}

int encodeMbcs(const void* profile, uint32_t code, uint8_t* mbcs, uint32_t& length) {
    return encodeMbcsClassified(classifyMbcsProfile(profile), code, mbcs, length);
}

int decodeUcs2(const uint16_t* ucs2, uint32_t, uint32_t& length, uint32_t& code) {
    length = 1;
    code = ucs2[0];
    return code >= 0xD800 && code <= 0xDFFF ? CES_ERROR_ILLEGAL_CODE : 0;
}

uint32_t encodeUcs2(uint32_t code, uint16_t* ucs2) {
    if (code > 0xFFFF) return 0;
    ucs2[0] = static_cast<uint16_t>(code);
    return 1;
}

uint32_t encodeUtf16(uint32_t code, uint16_t* utf16) {
    if (code < 0x10000) {
        utf16[0] = static_cast<uint16_t>(code);
        return 1;
    }
    utf16[0] = static_cast<uint16_t>(0xD800 | (code - 0x10000) >> 10);
    utf16[1] = static_cast<uint16_t>(0xDC00 | (code & 0x3FF));
    return 2;
}

constexpr uint32_t SourceWindow = 6;

template<typename Unit>
bool copyGuestSourceWindow(const Unit* source, uint32_t sourceMax, Unit* window, uint32_t& copied) {
    const uint32_t wanted = std::min(sourceMax, SourceWindow);
    copied = wanted;
    if (!CesGuest::CopyIn(window, source, copied * sizeof(Unit))) {
        const auto address = reinterpret_cast<std::uintptr_t>(source);
        copied = std::min<uint32_t>(wanted, static_cast<uint32_t>((0x1000 - address % 0x1000) / sizeof(Unit)));
        if (copied == 0 || !CesGuest::CopyIn(window, source, copied * sizeof(Unit))) return false;
    }
    return true;
}

template<typename Source, typename Target, typename Decode, typename Encode>
int convertString(const void* context, const Source* source, uint32_t sourceMax, uint32_t* sourceLen, Target* target, uint32_t targetMax, uint32_t* targetLen, bool counting, Decode decode, Encode encode, bool allowEmptyContext = false) {
    if (sourceLen && !CesGuest::Store(sourceLen, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (targetLen && !CesGuest::Store(targetLen, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (target && targetMax > 0 && !CesGuest::Store(target, Target{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (!context) return CES_ERROR_INVALID_PARAMETER;
    const void* profile = nullptr;
    if (!contextProfile(context, profile)) return CES_ERROR_INVALID_PARAMETER;
    if (allowEmptyContext && !profile && source && target && targetMax > 0) return 0;
    const ClassifiedProfile classified = classifyMbcsProfile(profile);
    if (classified.kind == MbcsKind::Invalid) return CES_ERROR_INVALID_PARAMETER;
    if (!source) return CES_ERROR_INVALID_SRC_BUFFER;
    if (!counting && !target) return CES_ERROR_INVALID_DST_BUFFER;
    uint32_t read = 0;
    uint32_t written = 0;
    int result = 0;
    while (sourceMax == 0 || read < sourceMax) {
        const uint32_t available = sourceMax == 0 ? UINT32_MAX - read : sourceMax - read;
        const uint32_t wanted = std::min(available, SourceWindow);
        Source window[SourceWindow]{};
        uint32_t copied = 0;
        if (!copyGuestSourceWindow(source + read, available, window, copied)) {
            result = CES_ERROR_INVALID_SRC_BUFFER;
            break;
        }
        if (window[0] == 0) break;
        uint32_t length = 0;
        uint32_t code = 0;
        result = decode(classified, window, copied, length, code);
        if (result == CES_ERROR_SRC_BUFFER_END && copied < wanted) result = CES_ERROR_INVALID_SRC_BUFFER;
        if (result != 0) break;
        Target encoded[4];
        uint32_t size = 0;
        if ((result = encode(classified, code, encoded, size)) != 0) break;
        if (!counting) {
            if (written + size >= targetMax) {
                result = CES_ERROR_DST_BUFFER_END;
                break;
            }
            if (!CesGuest::CopyOut(target + written, encoded, size * sizeof(Target))) {
                result = CES_ERROR_INVALID_DST_BUFFER;
                break;
            }
        }
        read += length;
        written += size;
    }
    if (!counting && written < targetMax && !CesGuest::Store(target + written, Target{0})) result = CES_ERROR_INVALID_DST_BUFFER;
    if (sourceLen && !CesGuest::Store(sourceLen, read)) return CES_ERROR_INVALID_DST_BUFFER;
    if (targetLen && !CesGuest::Store(targetLen, written)) return CES_ERROR_INVALID_DST_BUFFER;
    return result;
}

template<typename Unit, typename Decode>
int decodeGuestSource(const Unit* source, uint32_t sourceMax, uint32_t& length, uint32_t& code, Decode decode) {
    Unit window[SourceWindow]{};
    uint32_t copied = 0;
    if (!copyGuestSourceWindow(source, sourceMax, window, copied)) return CES_ERROR_INVALID_SRC_BUFFER;
    const uint32_t wanted = std::min(sourceMax, SourceWindow);
    const int result = decode(window, copied, length, code);
    return result == CES_ERROR_SRC_BUFFER_END && copied < wanted ? CES_ERROR_INVALID_SRC_BUFFER : result;
}

template<typename Unit>
int rejected(int result, uint32_t length, uint32_t* sourceSize, Unit* character, uint32_t* produced) {
    if (length == 0) return result;
    if (sourceSize && !CesGuest::Store(sourceSize, length)) return CES_ERROR_INVALID_DST_BUFFER;
    if (character && !CesGuest::Store(character, Unit{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (produced && !CesGuest::Store(produced, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    return result;
}

constexpr uint8_t ISO2022_RFC1468_TAG[8] = {'I', 'S', 'O', '2', '0', '2', '2', 'R'};
constexpr uint8_t ISO2022_CP50221_TAG[8] = {'I', 'S', 'O', '2', '0', '2', '2', '1'};
constexpr uint8_t ISO2022_CP50222_TAG[8] = {'I', 'S', 'O', '2', '0', '2', '2', '2'};
constexpr uint32_t ISO2022_NO_CHARACTER = 0xFFFFFFFFu;

bool isIso2022(const void* profile) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && (matchesTag(bytes, ISO2022_RFC1468_TAG) || matchesTag(bytes, ISO2022_CP50221_TAG) || matchesTag(bytes, ISO2022_CP50222_TAG));
}

bool iso2022Katakana(const void* profile) {
    uint8_t bytes[8]{};
    return copyProfileTag(profile, bytes) && (matchesTag(bytes, ISO2022_CP50221_TAG) || matchesTag(bytes, ISO2022_CP50222_TAG));
}

bool iso2022ShiftsKatakana(const void* profile) {
    return hasTag(profile, ISO2022_CP50222_TAG);
}

enum class Iso2022Set : uint8_t { Ascii, Roman, Jis0208, Katakana, Other };

struct Iso2022State {
    Iso2022Set set = Iso2022Set::Ascii;
    bool shiftedOut = false;
};

bool isIso2022Rfc1468(const void* profile) {
    return hasTag(profile, ISO2022_RFC1468_TAG);
}

Iso2022State iso2022Start(const void* profile) {
    Iso2022State state;
    state.set = isIso2022Rfc1468(profile) ? Iso2022Set::Roman : Iso2022Set::Ascii;
    return state;
}

int iso2022Designation(const void* profile, Iso2022State& state, const uint8_t* iso, uint32_t isoMax, uint32_t& length) {
    if (isoMax < 3) return CES_ERROR_SRC_BUFFER_END;
    if (iso[1] == 0x26 && iso[2] == 0x40) {
        length = 3;
        return 0;
    }
    if (iso[1] != 0x28 && iso[1] != 0x24) return CES_ERROR_INVALID_ENCODE;
    const bool multibyte = iso[1] == 0x24;
    uint8_t final = iso[2];
    length = 3;
    if (multibyte && final == 0x28) {
        if (isoMax < 4) return CES_ERROR_SRC_BUFFER_END;
        final = iso[3];
        length = 4;
        if (final < 0x40 || final > 0x7E) return CES_ERROR_INVALID_ENCODE;
        state.set = Iso2022Set::Other;
        return 0;
    }
    if (final < 0x40 || final > 0x7E) return CES_ERROR_INVALID_ENCODE;
    if (multibyte) state.set = final == 0x40 || final == 0x42 ? Iso2022Set::Jis0208 : Iso2022Set::Other;
    else if (final == 0x42 || final == 0x4A) state.set = isIso2022Rfc1468(profile) ? Iso2022Set::Roman : Iso2022Set::Ascii;
    else if (final == 0x49 && iso2022Katakana(profile) && !iso2022ShiftsKatakana(profile)) state.set = Iso2022Set::Katakana;
    else state.set = Iso2022Set::Other;
    return 0;
}

int decodeIso2022(const void* profile, Iso2022State& state, const uint8_t* iso, uint32_t isoMax, uint32_t& length, uint32_t& code) {
    const uint8_t lead = iso[0];
    code = ISO2022_NO_CHARACTER;
    if (lead == 0x1B) {
        if (const int result = iso2022Designation(profile, state, iso, isoMax, length); result != 0) return result;
        return isoMax == length ? CES_ERROR_SRC_BUFFER_END : 0;
    }
    length = 1;
    if (lead == 0x0E || lead == 0x0F) {
        if (isoMax < 2) return CES_ERROR_SRC_BUFFER_END;
        if (!iso2022ShiftsKatakana(profile)) return CES_ERROR_ILLEGAL_CODE;
        state.shiftedOut = lead == 0x0E;
        return 0;
    }
    if (lead >= 0x80) return CES_ERROR_INVALID_ENCODE;
    const bool doubleOrKana = state.shiftedOut || state.set == Iso2022Set::Katakana || state.set == Iso2022Set::Jis0208;
    if (lead < 0x20 || (lead == 0x7F && !doubleOrKana) || (lead == 0x20 && state.set == Iso2022Set::Other)) {
        code = lead;
        return 0;
    }
    if (lead == 0x7F) return CES_ERROR_UNASSIGNED_CODE;
    if (state.shiftedOut || state.set == Iso2022Set::Katakana) {
        if (lead == 0x20 || lead > 0x5F) return CES_ERROR_UNASSIGNED_CODE;
        code = 0xFF61 + (lead - 0x21);
        return 0;
    }
    if (state.set == Iso2022Set::Ascii) {
        code = lead;
        return 0;
    }
    if (state.set == Iso2022Set::Roman) {
        code = sjisX0208Single(lead);
        return 0;
    }
    if (state.set == Iso2022Set::Other) return CES_ERROR_ILLEGAL_CODE;
    if (lead == 0x20) return CES_ERROR_UNASSIGNED_CODE;
    if (isoMax < 2) return CES_ERROR_SRC_BUFFER_END;
    const uint8_t trail = iso[1];
    if (trail < 0x21 || trail > 0x7F) return CES_ERROR_INVALID_ENCODE;
    const uint32_t index = (lead - 0x21) * 94 + (trail - 0x21);
    if (index >= 94 * 94) return CES_ERROR_UNASSIGNED_CODE;
    length = 2;
    code = jisX0208ToUnicode(isIso2022Rfc1468(profile) ? JisStrict::Sjis : JisStrict::None, index);
    return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
}

uint32_t iso2022Designate(Iso2022State& state, Iso2022Set set, uint8_t* out) {
    if (state.set == set) return 0;
    state.set = set;
    out[0] = 0x1B;
    out[1] = set == Iso2022Set::Jis0208 ? 0x24 : 0x28;
    out[2] = set == Iso2022Set::Katakana ? 0x49 : 0x42;
    return 3;
}

uint32_t iso2022ShiftIn(Iso2022State& state, uint8_t* out) {
    if (!state.shiftedOut) return 0;
    state.shiftedOut = false;
    state.set = Iso2022Set::Other;
    out[0] = 0x0F;
    return 1;
}

const std::array<uint16_t, 65536>& iso2022CpReverse() {
    static const auto reverse = [] {
        auto table = jisReverse(JisStrict::None);
        for (const JisChange& change : JIS_X0208_CHANGES) {
            if (table[change.code] == JIS_UNASSIGNED) table[change.code] = static_cast<uint16_t>(jisIndex(change.jis));
        }
        for (const JisChange& fallback : JIS_X0208_EUC_FALLBACKS) {
            if (table[fallback.code] == JIS_UNASSIGNED) table[fallback.code] = static_cast<uint16_t>(jisIndex(fallback.jis));
        }
        if (table[0xFF3C] == JIS_UNASSIGNED) table[0xFF3C] = static_cast<uint16_t>(jisIndex(JIS_X0208_BACKSLASH_CELL));
        return table;
    }();
    return reverse;
}

int encodeIso2022(const void* profile, Iso2022State& state, uint32_t code, uint8_t* out, uint32_t& length) {
    length = 0;
    const bool rfc1468 = isIso2022Rfc1468(profile);
    if (code == 0xFEFF) return 0;
    if (code == 0x0E || code == 0x0F || (code >= 0x80 && code <= 0x9F)) return CES_ERROR_UNSUPPORTED_CODE;
    const Iso2022Set single = rfc1468 ? Iso2022Set::Roman : Iso2022Set::Ascii;
    const bool roman = rfc1468 && (code == 0x00A5 || code == 0x203E);
    if ((code < 0x80 && !(rfc1468 && (code == 0x5C || code == 0x7E))) || roman) {
        const bool control = code < 0x20 || code == 0x7F;
        length += iso2022ShiftIn(state, out + length);
        if (!control || code == 0x0A || code == 0x0D) length += iso2022Designate(state, single, out + length);
        out[length++] = roman ? (code == 0x00A5 ? 0x5C : 0x7E) : static_cast<uint8_t>(code);
        return 0;
    }
    if (code >= 0xFF61 && code <= 0xFF9F) {
        if (!iso2022Katakana(profile)) return CES_ERROR_UNSUPPORTED_CODE;
        if (iso2022ShiftsKatakana(profile)) {
            if (!state.shiftedOut) {
                state.shiftedOut = true;
                out[length++] = 0x0E;
            }
        } else {
            length += iso2022Designate(state, Iso2022Set::Katakana, out + length);
        }
        out[length++] = static_cast<uint8_t>(0x21 + (code - 0xFF61));
        return 0;
    }
    if (code > 0xFFFF) return CES_ERROR_UNASSIGNED_CODE;
    uint16_t cell = 0;
    bool supplementary = false;
    if (!lookupJisReverse(rfc1468 ? jisReverse(JisStrict::Sjis) : iso2022CpReverse(), code, cell, supplementary) || supplementary) {
        return CES_ERROR_UNASSIGNED_CODE;
    }
    length += iso2022ShiftIn(state, out + length);
    length += iso2022Designate(state, Iso2022Set::Jis0208, out + length);
    out[length++] = static_cast<uint8_t>(0x21 + cell / 94);
    out[length++] = static_cast<uint8_t>(0x21 + cell % 94);
    return 0;
}

template<typename Source, typename Decode>
int toIso2022(const void* context, const Source* source, uint32_t sourceMax, uint32_t* sourceLen, uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, Decode decode) {
    if (!context) return CES_ERROR_INVALID_PARAMETER;
    const void* profile = nullptr;
    if (!contextProfile(context, profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!isIso2022(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!source) return CES_ERROR_INVALID_SRC_BUFFER;
    Iso2022State state = iso2022Start(profile);
    uint32_t read = 0;
    uint32_t written = 0;
    const auto fail = [&](int result) {
        if (sourceLen && !CesGuest::Store(sourceLen, read)) return static_cast<int>(CES_ERROR_INVALID_DST_BUFFER);
        if (isoLen && !CesGuest::Store(isoLen, written)) return static_cast<int>(CES_ERROR_INVALID_DST_BUFFER);
        return result;
    };
    const auto emit = [&](const uint8_t* encoded, uint32_t size) {
        if (iso) {
            if (written + size > isoMax) return CES_ERROR_DST_BUFFER_END;
            if (!CesGuest::CopyOut(iso + written, encoded, size)) return CES_ERROR_INVALID_DST_BUFFER;
        }
        written += size;
        return 0;
    };
    while (read < sourceMax) {
        const uint32_t available = sourceMax - read;
        const uint32_t wanted = std::min(available, SourceWindow);
        Source window[SourceWindow]{};
        uint32_t copied = 0;
        if (!copyGuestSourceWindow(source + read, available, window, copied)) return fail(CES_ERROR_INVALID_SRC_BUFFER);
        if (window[0] == 0) break;
        uint32_t length = 0;
        uint32_t code = 0;
        int result = decode(window, copied, length, code);
        if (result == CES_ERROR_SRC_BUFFER_END && copied < wanted) result = CES_ERROR_INVALID_SRC_BUFFER;
        if (result != 0) return fail(result == CES_ERROR_INVALID_ENCODE && code >= 0xD800 && code <= 0xDFFF ? CES_ERROR_ILLEGAL_CODE : result);
        if (code == 0x1B) {
            if (read + length >= sourceMax) return fail(CES_ERROR_SRC_BUFFER_END);
            if (length >= copied) return fail(CES_ERROR_INVALID_SRC_BUFFER);
            return fail(window[length] != 0 ? CES_ERROR_ILLEGAL_CODE : CES_ERROR_SRC_BUFFER_END);
        }
        uint8_t encoded[8];
        uint32_t size = 0;
        if (const int result = encodeIso2022(profile, state, code, encoded, size); result != 0) return fail(result);
        if (const int result = emit(encoded, size); result != 0) return fail(result);
        read += length;
    }
    uint8_t tail[4];
    uint32_t tailSize = iso2022ShiftIn(state, tail);
    tailSize += iso2022Designate(state, iso2022Start(profile).set, tail + tailSize);
    if (const int result = emit(tail, tailSize); result != 0) return fail(result);
    if (sourceLen && !CesGuest::Store(sourceLen, read)) return CES_ERROR_INVALID_DST_BUFFER;
    if (isoLen && !CesGuest::Store(isoLen, written)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

template<typename Target, typename Encode>
int fromIso2022(const void* context, const uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, Target* target, uint32_t targetMax, uint32_t* targetLen, Encode encode) {
    if (!context) return CES_ERROR_INVALID_PARAMETER;
    const void* profile = nullptr;
    if (!contextProfile(context, profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!isIso2022(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!iso) return CES_ERROR_INVALID_SRC_BUFFER;
    Iso2022State state = iso2022Start(profile);
    uint32_t read = 0;
    uint32_t consumed = 0;
    uint32_t written = 0;
    const auto fail = [&](int result) {
        if (isoLen && !CesGuest::Store(isoLen, consumed)) return static_cast<int>(CES_ERROR_INVALID_DST_BUFFER);
        if (targetLen && !CesGuest::Store(targetLen, written)) return static_cast<int>(CES_ERROR_INVALID_DST_BUFFER);
        return result;
    };
    while (read < isoMax) {
        const uint32_t available = isoMax - read;
        const uint32_t wanted = std::min(available, SourceWindow);
        uint8_t window[SourceWindow]{};
        uint32_t copied = 0;
        if (!copyGuestSourceWindow(iso + read, available, window, copied)) return fail(CES_ERROR_INVALID_SRC_BUFFER);
        if (window[0] == 0) break;
        uint32_t length = 0;
        uint32_t code = 0;
        int result = decodeIso2022(profile, state, window, copied, length, code);
        if (result == CES_ERROR_SRC_BUFFER_END && copied < wanted) result = CES_ERROR_INVALID_SRC_BUFFER;
        if (result != 0) return fail(result);
        read += length;
        if (code == ISO2022_NO_CHARACTER) continue;
        consumed = read;
        Target encoded[4];
        const uint32_t size = encode(code, encoded);
        if (size == 0) return fail(CES_ERROR_UNASSIGNED_CODE);
        if (target) {
            if (written + size > targetMax) return fail(CES_ERROR_DST_BUFFER_END);
            if (!CesGuest::CopyOut(target + written, encoded, size * sizeof(Target))) return fail(CES_ERROR_INVALID_DST_BUFFER);
        }
        written += size;
    }
    if (isoLen && !CesGuest::Store(isoLen, consumed)) return CES_ERROR_INVALID_DST_BUFFER;
    if (targetLen && !CesGuest::Store(targetLen, written)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int mbcsToUtf8(bool accepted, const void* profile, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen, uint8_t* utf8, uint32_t utf8Max, uint32_t* utf8Len) {
    if (!accepted) return CES_ERROR_INVALID_PARAMETER;
    if (!mbcs) return CES_ERROR_INVALID_SRC_BUFFER;
    if (mbcsMax == 0) return CES_ERROR_SRC_BUFFER_END;
    if (!utf8) return CES_ERROR_INVALID_DST_BUFFER;
    uint32_t consumed = 0;
    uint32_t code = 0;
    if (const int result = decodeGuestSource(mbcs, mbcsMax, consumed, code, [profile](const uint8_t* bytes, uint32_t max, uint32_t& used, uint32_t& value) { return decodeMbcs(profile, bytes, max, used, value); }); result != 0) return rejected<uint8_t>(result, consumed, mbcsLen, nullptr, utf8Len);
    uint8_t encoded[4];
    const uint32_t produced = encodeUtf8(code, encoded);
    if (utf8Max < produced) return CES_ERROR_DST_BUFFER_END;
    if (!CesGuest::CopyOut(utf8, encoded, produced)) return CES_ERROR_INVALID_DST_BUFFER;
    if (mbcsLen && !CesGuest::Store(mbcsLen, consumed)) return CES_ERROR_INVALID_DST_BUFFER;
    if (utf8Len && !CesGuest::Store(utf8Len, produced)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

constexpr bool NATIVE_BIG_ENDIAN = std::endian::native == std::endian::big;

template<typename Unit, bool BigEndian>
uint32_t loadUnit(const Unit* source) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(source);
    uint32_t code = 0;
    for (uint32_t i = 0; i < sizeof(Unit); ++i) code |= uint32_t(bytes[i]) << (8 * (BigEndian ? sizeof(Unit) - 1 - i : i));
    return code;
}

template<typename Unit, bool BigEndian>
void storeUnit(Unit* target, uint32_t code) {
    auto* bytes = reinterpret_cast<uint8_t*>(target);
    for (uint32_t i = 0; i < sizeof(Unit); ++i) bytes[i] = static_cast<uint8_t>(code >> (8 * (BigEndian ? sizeof(Unit) - 1 - i : i)));
}

template<typename Unit, bool BigEndian>
bool storeGuestUnit(Unit* target, uint32_t code) {
    Unit value{};
    storeUnit<Unit, BigEndian>(&value, code);
    return CesGuest::Store(target, value);
}

bool isScalar(uint32_t code) {
    return code <= 0x10FFFF && (code < 0xD800 || code > 0xDFFF);
}

int scalarError(uint32_t code) {
    if (code > 0x10FFFF) return CES_ERROR_INVALID_ENCODE;
    return code >= 0xD800 && code <= 0xDFFF ? CES_ERROR_ILLEGAL_CODE : 0;
}

template<bool BigEndian>
int decodeUtf16(const uint16_t* utf16, uint32_t utf16max, uint32_t& length, uint32_t& code) {
    code = loadUnit<uint16_t, BigEndian>(utf16);
    length = 1;
    if (code >= 0xDC00 && code <= 0xDFFF) return CES_ERROR_INVALID_ENCODE;
    if (code >= 0xD800 && code <= 0xDBFF) {
        if (utf16max < 2) return CES_ERROR_SRC_BUFFER_END;
        const uint32_t low = loadUnit<uint16_t, BigEndian>(utf16 + 1);
        if (low < 0xDC00 || low > 0xDFFF) return CES_ERROR_INVALID_ENCODE;
        code = 0x10000 + ((code - 0xD800) << 10) + low - 0xDC00;
        length = 2;
    }
    return 0;
}

int decodeProfiled(bool (*matches)(const void*), const void* profile, const uint8_t* source, uint32_t sourceMax, const void* target, uint32_t& length, uint32_t& code) {
    if (!matches(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!source) return CES_ERROR_INVALID_SRC_BUFFER;
    if (sourceMax == 0) return CES_ERROR_SRC_BUFFER_END;
    if (!target) return CES_ERROR_INVALID_DST_BUFFER;
    return decodeGuestSource(source, sourceMax, length, code, [profile](const uint8_t* bytes, uint32_t max, uint32_t& used, uint32_t& value) { return decodeMbcs(profile, bytes, max, used, value); });
}


int profiledToUcs2(bool (*matches)(const void*), const void* profile, const uint8_t* source, uint32_t sourceMax, uint32_t* sourceSize, uint16_t* ucs2) {
    uint32_t length = 0;
    uint32_t code = 0;
    if (const int result = decodeProfiled(matches, profile, source, sourceMax, ucs2, length, code); result != 0) return rejected(result, length, sourceSize, ucs2, nullptr);
    if (code > 0xFFFF) return CES_ERROR_UNASSIGNED_CODE;
    if (!CesGuest::Store(ucs2, static_cast<uint16_t>(code))) return CES_ERROR_INVALID_DST_BUFFER;
    if (sourceSize && !CesGuest::Store(sourceSize, length)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int profiledToUtf8(bool (*matches)(const void*), const void* profile, const uint8_t* source, uint32_t sourceMax, uint32_t* sourceSize, uint8_t* utf8, uint32_t utf8max, uint32_t* utf8Len) {
    uint32_t length = 0;
    uint32_t code = 0;
    if (const int result = decodeProfiled(matches, profile, source, sourceMax, utf8, length, code); result != 0) return rejected<uint8_t>(result, length, sourceSize, nullptr, utf8Len);
    uint8_t encoded[4];
    const uint32_t produced = encodeUtf8(code, encoded);
    if (utf8max < produced) return CES_ERROR_DST_BUFFER_END;
    if (!CesGuest::CopyOut(utf8, encoded, produced)) return CES_ERROR_INVALID_DST_BUFFER;
    if (sourceSize && !CesGuest::Store(sourceSize, length)) return CES_ERROR_INVALID_DST_BUFFER;
    if (utf8Len && !CesGuest::Store(utf8Len, produced)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

template<bool BigEndian>
int profiledToUtf16(bool (*matches)(const void*), const void* profile, const uint8_t* source, uint32_t sourceMax, uint32_t* sourceSize, uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len) {
    uint32_t length = 0;
    uint32_t code = 0;
    if (const int result = decodeProfiled(matches, profile, source, sourceMax, utf16, length, code); result != 0) return rejected<uint16_t>(result, length, sourceSize, nullptr, utf16Len);
    const uint32_t units = code < 0x10000 ? 1 : 2;
    if (utf16max < units) return CES_ERROR_DST_BUFFER_END;
    uint16_t encoded[2]{};
    if (units == 1) {
        storeUnit<uint16_t, BigEndian>(encoded, code);
    } else {
        storeUnit<uint16_t, BigEndian>(encoded, 0xD800 | (code - 0x10000) >> 10);
        storeUnit<uint16_t, BigEndian>(encoded + 1, 0xDC00 | (code & 0x3FF));
    }
    if (!CesGuest::CopyOut(utf16, encoded, units * sizeof(uint16_t))) return CES_ERROR_INVALID_DST_BUFFER;
    if (sourceSize && !CesGuest::Store(sourceSize, length)) return CES_ERROR_INVALID_DST_BUFFER;
    if (utf16Len && !CesGuest::Store(utf16Len, units)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

template<bool BigEndian>
int profiledToUtf32(bool (*matches)(const void*), const void* profile, const uint8_t* source, uint32_t sourceMax, uint32_t* sourceSize, uint32_t* utf32) {
    uint32_t length = 0;
    uint32_t code = 0;
    if (const int result = decodeProfiled(matches, profile, source, sourceMax, utf32, length, code); result != 0) return rejected(result, length, sourceSize, utf32, nullptr);
    if (!storeGuestUnit<uint32_t, BigEndian>(utf32, code)) return CES_ERROR_INVALID_DST_BUFFER;
    if (sourceSize && !CesGuest::Store(sourceSize, length)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int encodeProfiled(const void* profile, uint32_t code, uint8_t* target, uint32_t targetMax, uint32_t* targetSize) {
    uint8_t encoded[4];
    uint32_t size = 0;
    if (const int result = encodeMbcs(profile, code, encoded, size); result != 0) return result;
    if (targetMax < size) return CES_ERROR_DST_BUFFER_END;
    if (!CesGuest::CopyOut(target, encoded, size)) return CES_ERROR_INVALID_DST_BUFFER;
    if (targetSize && !CesGuest::Store(targetSize, size)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int scalarToProfiled(bool (*matches)(const void*), uint32_t code, const void* profile, uint8_t* target, uint32_t targetMax, uint32_t* targetSize) {
    if (!matches(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!target) return CES_ERROR_INVALID_DST_BUFFER;
    int result = scalarError(code);
    uint8_t encoded[4];
    uint32_t size = 0;
    if (result == 0) result = encodeMbcs(profile, code, encoded, size);
    if (result == 0 && targetMax < size) result = CES_ERROR_DST_BUFFER_END;
    if (result == 0 && !CesGuest::CopyOut(target, encoded, size)) return CES_ERROR_INVALID_DST_BUFFER;
    if (targetSize && !CesGuest::Store(targetSize, result == 0 || result == CES_ERROR_DST_BUFFER_END ? size : 0u)) return CES_ERROR_INVALID_DST_BUFFER;
    return result;
}

template<bool BigEndian>
int utf32ToProfiled(bool (*matches)(const void*), const uint32_t* utf32, const void* profile, uint8_t* target, uint32_t targetMax, uint32_t* targetSize) {
    if (!matches(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!utf32) return CES_ERROR_INVALID_SRC_BUFFER;
    uint32_t unit = 0;
    if (!CesGuest::CopyIn(&unit, utf32, sizeof(unit))) return CES_ERROR_INVALID_SRC_BUFFER;
    return scalarToProfiled(matches, loadUnit<uint32_t, BigEndian>(&unit), profile, target, targetMax, targetSize);
}

template<bool ReportRejectedCharacter = false, typename Source, typename Decode>
int bufferToProfiled(bool (*matches)(const void*), const Source* source, uint32_t sourceMax, uint32_t* sourceLen, const void* profile, uint8_t* target, uint32_t targetMax, uint32_t* targetSize, Decode decode) {
    if (!matches(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!source) return CES_ERROR_INVALID_SRC_BUFFER;
    if (sourceMax == 0) return CES_ERROR_SRC_BUFFER_END;
    if (!target) return CES_ERROR_INVALID_DST_BUFFER;
    uint32_t length = 0;
    uint32_t code = 0;
    const int decoded = decodeGuestSource(source, sourceMax, length, code, decode);
    const int result = decoded == 0 ? encodeProfiled(profile, code, target, targetMax, targetSize) : decoded;
    if (result != 0) {
        if constexpr (ReportRejectedCharacter) {
            if (result == CES_ERROR_ILLEGAL_CODE || result == CES_ERROR_UNASSIGNED_CODE) {
                return rejected<uint8_t>(result, length, sourceLen, nullptr, targetSize);
            }
        }
        return result;
    }
    if (sourceLen && !CesGuest::Store(sourceLen, length)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int decodeUtf32(const uint32_t* utf32, uint32_t, uint32_t& length, uint32_t& code) {
    length = 1;
    code = utf32[0];
    return isScalar(code) ? 0 : CES_ERROR_INVALID_ENCODE;
}

uint32_t encodeUtf32(uint32_t code, uint32_t* utf32) {
    utf32[0] = code;
    return 1;
}

template<auto Decode, typename Unit>
int unitSource(const ClassifiedProfile&, const Unit* source, uint32_t sourceMax, uint32_t& length, uint32_t& code) {
    return Decode(source, sourceMax, length, code);
}

template<auto Encode, typename Unit>
int unitTarget(const ClassifiedProfile&, uint32_t code, Unit* target, uint32_t& length) {
    length = Encode(code, target);
    return length != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
}

int sbcToUnit(const uint8_t* profile, uint8_t sbc, uint32_t& code) {
    if (!profile) return CES_ERROR_INVALID_PROFILE;
    if (!isSbc(profile)) return CES_ERROR_INVALID_PARAMETER;
    return sbcError(profile, sbc, code);
}

template<bool BigEndian>
int sbcToUtf16(const uint8_t* profile, uint8_t sbc, uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len) {
    uint32_t code = 0;
    if (const int result = sbcToUnit(profile, sbc, code); result != 0) {
        if (result == CES_ERROR_INVALID_PARAMETER) return result;
        if (utf16 && utf16max >= 1 && !storeGuestUnit<uint16_t, BigEndian>(utf16, uint16_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        if (utf16Len && !CesGuest::Store(utf16Len, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        return result;
    }
    if (!utf16) return CES_ERROR_INVALID_DST_BUFFER;
    if (utf16max < 1) {
        if (utf16Len && !CesGuest::Store(utf16Len, uint32_t{1})) return CES_ERROR_INVALID_DST_BUFFER;
        return CES_ERROR_DST_BUFFER_END;
    }
    if (!storeGuestUnit<uint16_t, BigEndian>(utf16, code)) return CES_ERROR_INVALID_DST_BUFFER;
    if (utf16Len && !CesGuest::Store(utf16Len, uint32_t{1})) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

template<bool BigEndian>
int sbcToUtf32(const uint8_t* profile, uint8_t sbc, uint32_t* utf32) {
    uint32_t code = 0;
    if (const int result = sbcToUnit(profile, sbc, code); result != 0) {
        if (result == CES_ERROR_INVALID_PARAMETER) return result;
        if (utf32 && !storeGuestUnit<uint32_t, BigEndian>(utf32, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        return result;
    }
    if (!utf32) return CES_ERROR_INVALID_DST_BUFFER;
    return storeGuestUnit<uint32_t, BigEndian>(utf32, code) ? 0 : CES_ERROR_INVALID_DST_BUFFER;
}

int scalarToSbc(uint32_t code, const uint8_t* profile, uint8_t* sbc) {
    if (!profile) {
        if (sbc && !CesGuest::Store(sbc, uint8_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        return CES_ERROR_INVALID_PROFILE;
    }
    if (!isSbc(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!sbc) return CES_ERROR_INVALID_DST_BUFFER;
    if (const int scalar = scalarError(code); scalar != 0) {
        if (!CesGuest::Store(sbc, uint8_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        return scalar;
    }
    uint8_t local = 0;
    if (!unicodeToSbc(profile, code, local)) {
        if (!CesGuest::Store(sbc, uint8_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        return CES_ERROR_UNASSIGNED_CODE;
    }
    return CesGuest::Store(sbc, local) ? 0 : CES_ERROR_INVALID_DST_BUFFER;
}

template<bool BigEndian>
int utf16ToSbc(const uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len, const uint8_t* profile, uint8_t* sbc) {
    if (!profile) {
        if (sbc && !CesGuest::Store(sbc, uint8_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        if (utf16 && utf16max > 0 && utf16Len) {
            uint32_t length = 0;
            uint32_t code = 0;
            const int decoded = decodeGuestSource(utf16, utf16max, length, code, decodeUtf16<BigEndian>);
            if (decoded == CES_ERROR_SRC_BUFFER_END) length = 2;
            if (decoded == 0 || decoded == CES_ERROR_SRC_BUFFER_END) {
                if (!CesGuest::Store(utf16Len, length)) return CES_ERROR_INVALID_DST_BUFFER;
            }
        }
        return CES_ERROR_INVALID_PROFILE;
    }
    if (!isSbc(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!utf16) return CES_ERROR_INVALID_SRC_BUFFER;
    if (utf16max == 0) return CES_ERROR_SRC_BUFFER_END;
    if (!sbc) return CES_ERROR_INVALID_DST_BUFFER;
    uint32_t length = 0;
    uint32_t code = 0;
    const int decoded = decodeGuestSource(utf16, utf16max, length, code, decodeUtf16<BigEndian>);
    if (decoded != 0) {
        const uint32_t consumed = decoded == CES_ERROR_SRC_BUFFER_END ? 2 : length;
        if (!CesGuest::Store(sbc, uint8_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        if (utf16Len && !CesGuest::Store(utf16Len, consumed)) return CES_ERROR_INVALID_DST_BUFFER;
        return decoded == CES_ERROR_INVALID_ENCODE && code >= 0xD800 && code <= 0xDFFF ? CES_ERROR_ILLEGAL_CODE : decoded;
    }
    uint8_t local = 0;
    if (!unicodeToSbc(profile, code, local)) {
        if (!CesGuest::Store(sbc, uint8_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        if (utf16Len && !CesGuest::Store(utf16Len, length)) return CES_ERROR_INVALID_DST_BUFFER;
        return CES_ERROR_UNASSIGNED_CODE;
    }
    if (!CesGuest::Store(sbc, local)) return CES_ERROR_INVALID_DST_BUFFER;
    if (utf16Len && !CesGuest::Store(utf16Len, length)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

template<bool BigEndian>
int utf32ToSbc(const uint32_t* utf32, const uint8_t* profile, uint8_t* sbc) {
    if (!profile) {
        if (sbc && !CesGuest::Store(sbc, uint8_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        return CES_ERROR_INVALID_PROFILE;
    }
    if (!isSbc(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!utf32) return CES_ERROR_INVALID_SRC_BUFFER;
    uint32_t unit = 0;
    if (!CesGuest::CopyIn(&unit, utf32, sizeof(unit))) return CES_ERROR_INVALID_SRC_BUFFER;
    return scalarToSbc(loadUnit<uint32_t, BigEndian>(&unit), profile, sbc);
}

std::string hexCode(uint32_t value) {
    char digits[8];
    const auto end = std::to_chars(digits, digits + sizeof digits, value, 16).ptr;
    return "0x" + std::string(digits, end);
}

constexpr uint32_t JISCS_PLANE1 = 0x03010000;
constexpr uint32_t JISCS_X0213_PLANE2 = 0x03020000;
constexpr uint32_t JISCS_X0212 = 0x04000000;

bool isJiscsProfileBytes(const uint8_t* bytes) {
    return isSjisBytes(bytes) || isEucJpBytes(bytes) || matchesTag(bytes, EUC_JIS2004_TAG) || matchesTag(bytes, SJIS2004_TAG);
}

bool isJisGraphic(uint32_t byte) {
    return byte >= 0x21 && byte <= 0x7E;
}

bool isNativeJiscs(uint32_t jiscs) {
    if (jiscs < 0x100 || jiscs > 0xFFFFFF) return false;
    return ((jiscs > 0xFFFF ? jiscs >> 16 : jiscs >> 8) & 0xFF) >= 0x80;
}

bool isMeasuredJiscs(uint32_t jiscs) {
    return jiscs <= 0xFF || isNativeJiscs(jiscs) || (jiscs >> 16 <= 2 && isJisGraphic(jiscs >> 8 & 0xFF) && isJisGraphic(jiscs & 0xFF));
}

JisStrict jisX0208Strictness(const void* profile) {
    return isSjisX0208(profile) ? JisStrict::Sjis : isEucJpX0208(profile) ? JisStrict::Euc : JisStrict::None;
}

bool isNativeJiscsLead(const void* profile, uint8_t lead) {
    if (isSjis(profile) || isSjis2004(profile)) {
        return (lead >= 0x81 && lead <= 0x9F) || (lead >= 0xE0 && lead <= 0xFC) || (lead >= 0xA1 && lead <= 0xDF);
    }
    return lead == 0x8E || lead == 0x8F || (lead >= 0xA1 && lead <= 0xFE);
}

int nativeJiscsToUnicode(const void* profile, uint32_t jiscs, uint32_t& code) {
    uint8_t mbcs[3];
    const bool three = jiscs > 0xFFFF;
    mbcs[0] = static_cast<uint8_t>(jiscs >> (three ? 16 : 8));
    if (three) {
        mbcs[1] = static_cast<uint8_t>(jiscs >> 8);
        mbcs[2] = static_cast<uint8_t>(jiscs);
    } else {
        mbcs[1] = static_cast<uint8_t>(jiscs);
    }
    if (!isNativeJiscsLead(profile, mbcs[0])) return CES_ERROR_ILLEGAL_CODE;
    uint32_t length = 0;
    const int result = decodeMbcs(profile, mbcs, three ? 3 : 2, length, code);
    if (result == CES_ERROR_SRC_BUFFER_END) throw std::runtime_error("sceCesJiscsToUcs: native code " + hexCode(jiscs) + " ends before its encoding's sequence; its form is not implemented");
    return result;
}

uint32_t jiscsCell(uint32_t base, uint32_t cell) {
    return base | (cell / 94 + 1) << 8 | (cell % 94 + 1);
}

int jiscsToUnicode(const void* profile, uint32_t jiscs, uint32_t& code) {
    if (jiscs <= 0xFF) {
        const auto byte = static_cast<uint8_t>(jiscs);
        if (byte <= 0x9F) code = isSjisX0208(profile) ? sjisX0208Single(byte) : byte;
        else if (byte >= 0xA1 && byte <= 0xDF && hasSs2(profile)) code = 0xFF61 + (byte - 0xA1);
        else return CES_ERROR_UNASSIGNED_CODE;
        return 0;
    }
    if (isNativeJiscs(jiscs)) return nativeJiscsToUnicode(profile, jiscs, code);
    if (jiscs >> 16 != 0) return CES_ERROR_ILLEGAL_CODE;
    const uint32_t index = jisIndex(static_cast<uint16_t>(jiscs));
    code = isJis2004(profile) ? JisX0213::PLANE1[index] : jisX0208ToUnicode(jisX0208Strictness(profile), index);
    return code != 0 ? 0 : CES_ERROR_UNASSIGNED_CODE;
}

int unicodeToJiscs(const void* profile, uint32_t code, uint32_t& jiscs) {
    const bool strictSjis = isSjisX0208(profile);
    if (strictSjis && (code == 0x00A5 || code == 0x203E)) {
        jiscs = code == 0x00A5 ? 0x5C : 0x7E;
        return 0;
    }
    if (code <= 0x9F && !(strictSjis && (code == 0x5C || code == 0x7E))) {
        jiscs = code;
        return 0;
    }
    if (code >= 0xFF61 && code <= 0xFF9F) {
        if (!hasSs2(profile)) return CES_ERROR_UNASSIGNED_CODE;
        jiscs = 0xA1 + (code - 0xFF61);
        return 0;
    }
    if (isJis2004(profile)) {
        uint16_t cell = 0;
        uint8_t plane = 0;
        if (!lookupJis2004(code, cell, plane) || (plane == JIS_X0212_PLANE && isSjis2004(profile))) return CES_ERROR_UNASSIGNED_CODE;
        jiscs = jiscsCell(plane == JIS_X0212_PLANE ? JISCS_X0212 : plane == 2 ? JISCS_X0213_PLANE2 : JISCS_PLANE1, cell);
        return 0;
    }
    const JisStrict strict = jisX0208Strictness(profile);
    if (strict == JisStrict::None) code = jisAlias(code);
    uint16_t cell = 0;
    bool supplementary = false;
    if (!lookupJisReverse(jisReverse(strict), code, cell, supplementary) || (supplementary && !hasSs3(profile))) return CES_ERROR_UNASSIGNED_CODE;
    jiscs = jiscsCell(supplementary ? JISCS_X0212 : JISCS_PLANE1, cell);
    return 0;
}

}

extern "C" {

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp1252(void) {
    return CP1252_PROFILE;
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp1251(void) {
    return CP1251_PROFILE;
}

const void* APS5_VABI sceCesRefersUcsProfileCp1250(void) {
    return CP1250_PROFILE;
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_3(void) {
    return singleByteProfile(SingleByte::Iso8859_3);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_6(void) {
    return singleByteProfile(SingleByte::Iso8859_6);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_7(void) {
    return singleByteProfile(SingleByte::Iso8859_7);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_8(void) {
    return singleByteProfile(SingleByte::Iso8859_8);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_11(void) {
    return singleByteProfile(SingleByte::Iso8859_11);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp857(void) {
    return singleByteProfile(SingleByte::Cp857);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp869(void) {
    return singleByteProfile(SingleByte::Cp869);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp874(void) {
    return singleByteProfile(SingleByte::Cp874);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_1(void) {
    return singleByteProfile(SingleByte::Iso8859_1);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_2(void) {
    return singleByteProfile(SingleByte::Iso8859_2);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_4(void) {
    return singleByteProfile(SingleByte::Iso8859_4);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_5(void) {
    return singleByteProfile(SingleByte::Iso8859_5);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_9(void) {
    return singleByteProfile(SingleByte::Iso8859_9);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_10(void) {
    return singleByteProfile(SingleByte::Iso8859_10);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_13(void) {
    return singleByteProfile(SingleByte::Iso8859_13);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_14(void) {
    return singleByteProfile(SingleByte::Iso8859_14);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_15(void) {
    return singleByteProfile(SingleByte::Iso8859_15);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileIso8859_16(void) {
    return singleByteProfile(SingleByte::Iso8859_16);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp437(void) {
    return singleByteProfile(SingleByte::Cp437);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp737(void) {
    return singleByteProfile(SingleByte::Cp737);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp775(void) {
    return singleByteProfile(SingleByte::Cp775);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp850(void) {
    return singleByteProfile(SingleByte::Cp850);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp858(void) {
    return singleByteProfile(SingleByte::Cp858);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp864(void) {
    return singleByteProfile(SingleByte::Cp864);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp852(void) {
    return singleByteProfile(SingleByte::Cp852);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp855(void) {
    return singleByteProfile(SingleByte::Cp855);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp860(void) {
    return singleByteProfile(SingleByte::Cp860);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp861(void) {
    return singleByteProfile(SingleByte::Cp861);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp862(void) {
    return singleByteProfile(SingleByte::Cp862);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp863(void) {
    return singleByteProfile(SingleByte::Cp863);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp865(void) {
    return singleByteProfile(SingleByte::Cp865);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp866(void) {
    return singleByteProfile(SingleByte::Cp866);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileKoi8R(void) {
    return singleByteProfile(SingleByte::Koi8R);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileKoi8U(void) {
    return singleByteProfile(SingleByte::Koi8U);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp1254(void) {
    return singleByteProfile(SingleByte::Cp1254);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp1256(void) {
    return singleByteProfile(SingleByte::Cp1256);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp1258(void) {
    return singleByteProfile(SingleByte::Cp1258);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp1253(void) {
    return singleByteProfile(SingleByte::Cp1253);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp1255(void) {
    return singleByteProfile(SingleByte::Cp1255);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileCp1257(void) {
    return singleByteProfile(SingleByte::Cp1257);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileAscii(void) {
    return singleByteProfile(SingleByte::Ascii);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileAsciiWithKatakana(void) {
    return singleByteProfile(SingleByte::AsciiWithKatakana);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileBs4730(void) {
    return singleByteProfile(SingleByte::Bs4730);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileGbT1988(void) {
    return singleByteProfile(SingleByte::GbT1988);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileGbT1988Tilde0x7e(void) {
    return singleByteProfile(SingleByte::GbT1988Tilde0x7e);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileJisX0201(void) {
    return singleByteProfile(SingleByte::JisX0201);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileJisX0201Katakana(void) {
    return singleByteProfile(SingleByte::JisX0201Katakana);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileJisX0201Roman(void) {
    return singleByteProfile(SingleByte::JisX0201Roman);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileJisX0201RomanTilde0x7e(void) {
    return singleByteProfile(SingleByte::JisX0201RomanTilde0x7e);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileJisX0201Tilde0x7e(void) {
    return singleByteProfile(SingleByte::JisX0201Tilde0x7e);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileKsX1003(void) {
    return singleByteProfile(SingleByte::KsX1003);
}

const uint8_t* APS5_VABI sceCesRefersUcsProfileKsX1003Tilde0x7e(void) {
    return singleByteProfile(SingleByte::KsX1003Tilde0x7e);
}

void* APS5_VABI sceCesUcsProfileInitSJis1997Cp932(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, SJIS_TAG, sizeof(SJIS_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitSJis1997X0208(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, SJIS_X0208_TAG, sizeof(SJIS_X0208_TAG))) return nullptr;
    return sheet;
}

int APS5_VABI sceCesMbcsUcsContextInit(void* context, const void* profile) {
    if (!context || !profile) return CES_ERROR_INVALID_PARAMETER;
    if (!CesGuest::CopyOut(context, &profile, sizeof(profile))) return CES_ERROR_INVALID_PARAMETER;
    setContextReplacementEntry(context, Replacement{});
    return 0;
}

int APS5_VABI sceCesMbcsUcsContextInitCopy(void* context, const void* source) {
    if (!context || !source) return CES_ERROR_INVALID_PARAMETER;
    const void* profile = nullptr;
    if (!contextProfile(source, profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!CesGuest::CopyOut(context, &profile, sizeof(profile))) return CES_ERROR_INVALID_PARAMETER;
    setContextReplacementEntry(context, contextReplacement(source));
    return 0;
}

int APS5_VABI sceCesMbcsUcsSetMbcsReplacementCharCode(void* context, uint32_t code) {
    return setContextReplacement(context, code, 1);
}

int APS5_VABI sceCesMbcsUcsSetMbcsReplacementCharUCode(void* context, uint32_t ucode) {
    return setContextReplacement(context, ucode, 2);
}

int APS5_VABI sceCesSJisUcsProfileSetSbcs(void* p, const void* sbcs) {
    return setSheetSbcs(p, sbcs, isSjis(p), {singleByteProfile(SingleByte::Ascii), singleByteProfile(SingleByte::JisX0201Roman), singleByteProfile(SingleByte::JisX0201)});
}

int APS5_VABI sceCesEucJpUcsProfileSetSbcs(void* p, const void* sbcs) {
    return setSheetSbcs(p, sbcs, isEucJp(p), {singleByteProfile(SingleByte::Ascii), singleByteProfile(SingleByte::JisX0201Roman)});
}

int APS5_VABI sceCesEucKrUcsProfileSetSbcs(void* p, const void* sbcs) {
    return setSheetSbcs(p, sbcs, isEucKr(p), {singleByteProfile(SingleByte::Ascii), singleByteProfile(SingleByte::KsX1003)});
}

int APS5_VABI sceCesUhcUcsProfileSetSbcs(void* p, const void* sbcs) {
    return setSheetSbcs(p, sbcs, isUhc(p), {singleByteProfile(SingleByte::Ascii), singleByteProfile(SingleByte::KsX1003)});
}

int APS5_VABI sceCesEucCnUcsProfileSetSbcs(void* p, const void* sbcs) {
    return setSheetSbcs(p, sbcs, isEucCn(p), {singleByteProfile(SingleByte::Ascii), singleByteProfile(SingleByte::GbT1988)});
}

int APS5_VABI sceCesGbUcsProfileSetSbcs(void* p, const void* sbcs) {
    return setSheetSbcs(p, sbcs, isGb(p), {singleByteProfile(SingleByte::Ascii), singleByteProfile(SingleByte::GbT1988)});
}

int APS5_VABI sceCesIso2022JpUcsProfileSetSbcs(void* p, const void* sbcs) {
    if (!p || !sbcs) return CES_ERROR_INVALID_PROFILE;
    uint8_t tag[8]{};
    const int readErrno = errno;
    const bool tagCopied = GuestCopyIn_nid_no_patch(tag, p, sizeof(tag));
    errno = readErrno;
    if (!tagCopied || !isIso2022(tag)) return CES_ERROR_INVALID_PROFILE;
    const std::initializer_list<const uint8_t*> accepted = {
        singleByteProfile(SingleByte::Ascii),
        singleByteProfile(SingleByte::JisX0201Roman),
        singleByteProfile(SingleByte::JisX0201)
    };
    if (std::find(accepted.begin(), accepted.end(), static_cast<const uint8_t*>(sbcs)) == accepted.end()) {
        return CES_ERROR_INVALID_PROFILE;
    }
    const uint8_t index = sbcProfileIndex(sbcs);
    if (index == 0) return CES_ERROR_INVALID_PROFILE;
    const int writeErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(static_cast<uint8_t*>(p) + 8, &index, sizeof(index));
    errno = writeErrno;
    return copied ? 0 : CES_ERROR_INVALID_PROFILE;
}

void* APS5_VABI sceCesUcsProfileInitEucJpCp51932(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, EUC_JP_TAG, sizeof(EUC_JP_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitEucJpX0208(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, EUC_JP_X0208_TAG, sizeof(EUC_JP_X0208_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitEucJpX0208Ss2(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, EUC_JP_X0208_SS2_TAG, sizeof(EUC_JP_X0208_SS2_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitEucJpX0208Ss2Ss3(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, EUC_JP_X0208_SS3_TAG, sizeof(EUC_JP_X0208_SS3_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitEucKr(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, EUC_KR_TAG, sizeof(EUC_KR_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitUhc(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, UHC_TAG, sizeof(UHC_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitBig5Cp950(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, BIG5_TAG, sizeof(BIG5_TAG))) return nullptr;
    return sheet;
}

int APS5_VABI sceCesUtf8StrToMbcsStr(void* context, const uint8_t* utf8, uint32_t utf8max, uint32_t* utf8Len, uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen) {
    return convertString(context, utf8, utf8max, utf8Len, mbcs, mbcsMax, mbcsLen, false, unitSource<decodeScalarUtf8, uint8_t>, encodeMbcsClassified);
}

int APS5_VABI sceCesUtf8StrGetMbcsLen(void* context, const uint8_t* utf8, uint32_t utf8max, uint32_t* utf8Len, uint32_t* mbcsLen) {
    return convertString(context, utf8, utf8max, utf8Len, static_cast<uint8_t*>(nullptr), 0, mbcsLen, true, unitSource<decodeScalarUtf8, uint8_t>, encodeMbcsClassified);
}

int APS5_VABI sceCesUcs2StrToMbcsStr(void* context, const uint16_t* ucs2, uint32_t ucs2max, uint32_t* ucs2Len, uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen) {
    return convertString(context, ucs2, ucs2max, ucs2Len, mbcs, mbcsMax, mbcsLen, false, unitSource<decodeUcs2, uint16_t>, encodeMbcsClassified);
}

int APS5_VABI sceCesUcs2StrGetMbcsLen(void* context, const uint16_t* ucs2, uint32_t ucs2max, uint32_t* ucs2Len, uint32_t* mbcsLen) {
    return convertString(context, ucs2, ucs2max, ucs2Len, static_cast<uint8_t*>(nullptr), 0, mbcsLen, true, unitSource<decodeUcs2, uint16_t>, encodeMbcsClassified);
}

int APS5_VABI sceCesMbcsStrToUtf8Str(void* context, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen, uint8_t* utf8, uint32_t utf8max, uint32_t* utf8Len) {
    return convertString(context, mbcs, mbcsMax, mbcsLen, utf8, utf8max, utf8Len, false, decodeMbcsClassified, unitTarget<encodeUtf8, uint8_t>, true);
}

int APS5_VABI sceCesMbcsStrGetUtf8Len(void* context, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen, uint32_t* utf8Len) {
    return convertString(context, mbcs, mbcsMax, mbcsLen, static_cast<uint8_t*>(nullptr), 0, utf8Len, true, decodeMbcsClassified, unitTarget<encodeUtf8, uint8_t>);
}

int APS5_VABI sceCesMbcsStrToUcs2Str(void* context, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen, uint16_t* ucs2, uint32_t ucs2max, uint32_t* ucs2Len) {
    return convertString(context, mbcs, mbcsMax, mbcsLen, ucs2, ucs2max, ucs2Len, false, decodeMbcsClassified, unitTarget<encodeUcs2, uint16_t>);
}

int APS5_VABI sceCesMbcsStrGetUcs2Len(void* context, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen, uint32_t* ucs2Len) {
    return convertString(context, mbcs, mbcsMax, mbcsLen, static_cast<uint16_t*>(nullptr), 0, ucs2Len, true, decodeMbcsClassified, unitTarget<encodeUcs2, uint16_t>);
}

int APS5_VABI sceCesEucJpToUcs2(const void* profile, const uint8_t* euc, uint32_t eucMax, uint32_t* eucSize, uint16_t* ucs2) {
    if (eucSize && !CesGuest::Store(eucSize, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (ucs2 && !CesGuest::Store(ucs2, uint16_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (!profile) return CES_ERROR_INVALID_PROFILE;
    if (!isEucJp(profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!euc || eucMax == 0) return CES_ERROR_INVALID_SRC_BUFFER;
    uint32_t length = 0;
    uint32_t code = 0;
    const int decoded = decodeGuestSource(euc, eucMax, length, code, [profile](const uint8_t* bytes, uint32_t max, uint32_t& used, uint32_t& value) { return decodeEucJp(profile, bytes, max, used, value); });
    if (eucSize && !CesGuest::Store(eucSize, length)) return CES_ERROR_INVALID_DST_BUFFER;
    if (decoded != 0) return decoded;
    if (!ucs2) return CES_ERROR_INVALID_DST_BUFFER;
    if (!CesGuest::Store(ucs2, static_cast<uint16_t>(code))) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesSbcToUtf8(const uint8_t* profile, uint8_t sbc, uint8_t* utf8, uint32_t utf8max, uint32_t* utf8_len) {
    if (utf8_len && !CesGuest::Store(utf8_len, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (!profile) return CES_ERROR_INVALID_PROFILE;
    if (!isSbc(profile)) return CES_ERROR_INVALID_PARAMETER;
    uint32_t code = 0;
    if (const int result = sbcError(profile, sbc, code); result != 0) return result;
    uint8_t encoded[4];
    const uint32_t length = encodeUtf8(code, encoded);
    if (utf8_len && !CesGuest::Store(utf8_len, length)) return CES_ERROR_INVALID_DST_BUFFER;
    if (!utf8) return CES_ERROR_INVALID_DST_BUFFER;
    if (utf8max < length) return CES_ERROR_DST_BUFFER_END;
    if (!CesGuest::CopyOut(utf8, encoded, length)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesUtf8ToSbc(const uint8_t* utf8, uint32_t utf8max, uint32_t* utf8_len, const uint8_t* profile, uint8_t* sbc) {
    if (utf8_len && !CesGuest::Store(utf8_len, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (sbc && !CesGuest::Store(sbc, uint8_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (!utf8 || utf8max == 0) return CES_ERROR_INVALID_SRC_BUFFER;
    uint32_t length = 0;
    uint32_t code = 0;
    const int decoded = decodeGuestSource(utf8, utf8max, length, code, decodeScalarUtf8);
    if (utf8_len && !CesGuest::Store(utf8_len, length)) return CES_ERROR_INVALID_DST_BUFFER;
    if (decoded != 0) return decoded;
    if (!profile) return CES_ERROR_INVALID_PROFILE;
    if (!isSbc(profile)) return CES_ERROR_INVALID_PARAMETER;
    uint8_t value = 0;
    if (!unicodeToSbc(profile, code, value)) return CES_ERROR_UNASSIGNED_CODE;
    if (!sbc) return CES_ERROR_INVALID_DST_BUFFER;
    if (!CesGuest::Store(sbc, value)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesEucJpToUtf8(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucLength, uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length) {
    if (eucLength && !CesGuest::Store(eucLength, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (utf8Length && !CesGuest::Store(utf8Length, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
    if (!profile) return CES_ERROR_INVALID_PROFILE;
    uint8_t ascii = 0;
    if (!isEucJp(profile)) {
        if (!hasSheetTag(profile, SJIS_TAG) || !copyPrintableAscii(eucBuffer, eucMax, ascii)) return CES_ERROR_INVALID_PARAMETER;
        eucBuffer = &ascii;
        eucMax = 1;
    }
    if (!eucBuffer || eucMax == 0) return CES_ERROR_INVALID_SRC_BUFFER;
    uint32_t consumed = 0;
    uint32_t code = 0;
    const int decoded = decodeGuestSource(eucBuffer, eucMax, consumed, code, [profile](const uint8_t* bytes, uint32_t max, uint32_t& used, uint32_t& value) { return decodeEucJp(profile, bytes, max, used, value); });
    if (eucLength && !CesGuest::Store(eucLength, consumed)) return CES_ERROR_INVALID_DST_BUFFER;
    if (decoded != 0) return decoded;
    uint8_t encoded[4];
    const uint32_t produced = encodeUtf8(code, encoded);
    if (utf8Length && !CesGuest::Store(utf8Length, produced)) return CES_ERROR_INVALID_DST_BUFFER;
    if (!utf8Buffer) return CES_ERROR_INVALID_DST_BUFFER;
    if (utf8Max < produced) return CES_ERROR_DST_BUFFER_END;
    if (!CesGuest::CopyOut(utf8Buffer, encoded, produced)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesEucKrToUtf8(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucLength, uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length) {
    return mbcsToUtf8(isEucKr(profile), profile, eucBuffer, eucMax, eucLength, utf8Buffer, utf8Max, utf8Length);
}

int APS5_VABI sceCesBig5ToUtf8(const void* profile, const uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Length, uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length) {
    return mbcsToUtf8(isBig5(profile), profile, big5Buffer, big5Max, big5Length, utf8Buffer, utf8Max, utf8Length);
}

int APS5_VABI sceCesUhcToUtf8(const void* profile, const uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcLength, uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length) {
    return mbcsToUtf8(isUhc(profile), profile, uhcBuffer, uhcMax, uhcLength, utf8Buffer, utf8Max, utf8Length);
}

int APS5_VABI sceCesSJisToUcs2(const void* profile, const uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize, uint16_t* ucs2) {
    return profiledToUcs2(isSjis, profile, sjisBuffer, sjisMax, sjisSize, ucs2);
}

int APS5_VABI sceCesSJisToUtf8(const void* profile, const uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize, uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length) {
    if (!profile || (!sjisBuffer && isSjis(profile))) {
        if (sjisSize && !CesGuest::Store(sjisSize, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        if (utf8Length && !CesGuest::Store(utf8Length, uint32_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        return !profile ? CES_ERROR_INVALID_PROFILE : CES_ERROR_INVALID_SRC_BUFFER;
    }
    uint8_t ascii = 0;
    const bool otherEncoding = hasSheetTag(profile, EUC_JP_TAG) && copyPrintableAscii(sjisBuffer, sjisMax, ascii);
    const auto accepts = otherEncoding ? isEucJp : isSjis;
    if (otherEncoding) {
        sjisBuffer = &ascii;
        sjisMax = 1;
    }
    if (!utf8Buffer) {
        uint8_t encoded[4];
        uint32_t length = 0;
        uint32_t code = 0;
        if (decodeProfiled(accepts, profile, sjisBuffer, sjisMax, encoded, length, code) == 0) {
            if (sjisSize && !CesGuest::Store(sjisSize, length)) return CES_ERROR_INVALID_DST_BUFFER;
            if (utf8Length) CesGuest::Store(utf8Length, encodeUtf8(code, encoded));
            return CES_ERROR_INVALID_DST_BUFFER;
        }
    }
    return profiledToUtf8(accepts, profile, sjisBuffer, sjisMax, sjisSize, utf8Buffer, utf8Max, utf8Length);
}

int APS5_VABI sceCesSJisToUtf16(const void* profile, const uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<NATIVE_BIG_ENDIAN>(isSjis, profile, sjisBuffer, sjisMax, sjisSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesSJisToUtf16be(const void* profile, const uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<true>(isSjis, profile, sjisBuffer, sjisMax, sjisSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesSJisToUtf16le(const void* profile, const uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<false>(isSjis, profile, sjisBuffer, sjisMax, sjisSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesSJisToUtf32(const void* profile, const uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize, uint32_t* utf32) {
    return profiledToUtf32<NATIVE_BIG_ENDIAN>(isSjis, profile, sjisBuffer, sjisMax, sjisSize, utf32);
}

int APS5_VABI sceCesSJisToUtf32be(const void* profile, const uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize, uint32_t* utf32) {
    return profiledToUtf32<true>(isSjis, profile, sjisBuffer, sjisMax, sjisSize, utf32);
}

int APS5_VABI sceCesSJisToUtf32le(const void* profile, const uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize, uint32_t* utf32) {
    return profiledToUtf32<false>(isSjis, profile, sjisBuffer, sjisMax, sjisSize, utf32);
}

int APS5_VABI sceCesEucJpToUtf16(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<NATIVE_BIG_ENDIAN>(isEucJp, profile, eucBuffer, eucMax, eucSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesEucJpToUtf16be(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<true>(isEucJp, profile, eucBuffer, eucMax, eucSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesEucJpToUtf16le(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<false>(isEucJp, profile, eucBuffer, eucMax, eucSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesEucJpToUtf32(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint32_t* utf32) {
    return profiledToUtf32<NATIVE_BIG_ENDIAN>(isEucJp, profile, eucBuffer, eucMax, eucSize, utf32);
}

int APS5_VABI sceCesEucJpToUtf32be(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint32_t* utf32) {
    return profiledToUtf32<true>(isEucJp, profile, eucBuffer, eucMax, eucSize, utf32);
}

int APS5_VABI sceCesEucJpToUtf32le(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint32_t* utf32) {
    return profiledToUtf32<false>(isEucJp, profile, eucBuffer, eucMax, eucSize, utf32);
}

int APS5_VABI sceCesUcs2ToSJis(uint16_t ucs2, const void* profile, uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize) {
    return scalarToProfiled(isSjis, ucs2, profile, sjisBuffer, sjisMax, sjisSize);
}

int APS5_VABI sceCesUtf8ToSJis(const uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length, const void* profile, uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize) {
    return bufferToProfiled<true>(isSjis, utf8Buffer, utf8Max, utf8Length, profile, sjisBuffer, sjisMax, sjisSize, decodeScalarUtf8);
}

int APS5_VABI sceCesUtf16ToSJis(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize) {
    return bufferToProfiled(isSjis, utf16Buffer, utf16Max, utf16Length, profile, sjisBuffer, sjisMax, sjisSize, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesUtf16beToSJis(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize) {
    return bufferToProfiled(isSjis, utf16Buffer, utf16Max, utf16Length, profile, sjisBuffer, sjisMax, sjisSize, decodeUtf16<true>);
}

int APS5_VABI sceCesUtf16leToSJis(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize) {
    return bufferToProfiled(isSjis, utf16Buffer, utf16Max, utf16Length, profile, sjisBuffer, sjisMax, sjisSize, decodeUtf16<false>);
}

int APS5_VABI sceCesUtf32ToSJis(uint32_t utf32, const void* profile, uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize) {
    return scalarToProfiled(isSjis, utf32, profile, sjisBuffer, sjisMax, sjisSize);
}

int APS5_VABI sceCesUtf32beToSJis(const uint32_t* utf32, const void* profile, uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize) {
    return utf32ToProfiled<true>(isSjis, utf32, profile, sjisBuffer, sjisMax, sjisSize);
}

int APS5_VABI sceCesUtf32leToSJis(const uint32_t* utf32, const void* profile, uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize) {
    return utf32ToProfiled<false>(isSjis, utf32, profile, sjisBuffer, sjisMax, sjisSize);
}

int APS5_VABI sceCesUcs2ToEucJp(uint16_t ucs2, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return scalarToProfiled(isEucJp, ucs2, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUtf8ToEucJp(const uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucJp, utf8Buffer, utf8Max, utf8Length, profile, eucBuffer, eucMax, eucSize, decodeScalarUtf8);
}

int APS5_VABI sceCesUtf16ToEucJp(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucJp, utf16Buffer, utf16Max, utf16Length, profile, eucBuffer, eucMax, eucSize, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesUtf16beToEucJp(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucJp, utf16Buffer, utf16Max, utf16Length, profile, eucBuffer, eucMax, eucSize, decodeUtf16<true>);
}

int APS5_VABI sceCesUtf16leToEucJp(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucJp, utf16Buffer, utf16Max, utf16Length, profile, eucBuffer, eucMax, eucSize, decodeUtf16<false>);
}

int APS5_VABI sceCesUtf32ToEucJp(uint32_t utf32, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return scalarToProfiled(isEucJp, utf32, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUtf32beToEucJp(const uint32_t* utf32, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return utf32ToProfiled<true>(isEucJp, utf32, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUtf32leToEucJp(const uint32_t* utf32, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return utf32ToProfiled<false>(isEucJp, utf32, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesSJisCodeToJisX0208(uint16_t sjisCode, uint8_t* ku, uint8_t* ten) {
    if (!ku || !ten) return CES_ERROR_INVALID_DST_BUFFER;
    int row = 0;
    int cell = 0;
    if (!sjisToJis(static_cast<uint8_t>(sjisCode >> 8), static_cast<uint8_t>(sjisCode), row, cell) || row > 94) {
        if (!CesGuest::Store(ku, uint8_t{0}) || !CesGuest::Store(ten, uint8_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        return sjisCode == 0x0020 ? CES_ERROR_UNSUPPORTED_CODE : CES_ERROR_INVALID_ENCODE;
    }
    if (!CesGuest::Store(ku, static_cast<uint8_t>(row))) return CES_ERROR_INVALID_DST_BUFFER;
    if (!CesGuest::Store(ten, static_cast<uint8_t>(cell))) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesJisX0208ToSJisCode(uint8_t ku, uint8_t ten, uint16_t* sjisCode) {
    if (!sjisCode) return CES_ERROR_INVALID_DST_BUFFER;
    if (ku < 1 || ku > 94 || ten < 1 || ten > 94) {
        const bool measuredZero = (ku == 0 && ten == 1) || (ku == 1 && (ten == 0 || ten == 95)) || (ku == 93 && ten == 95);
        const bool measuredCode = ku == 95 && ten == 1;
        if (!measuredZero && !measuredCode) return CES_ERROR_INVALID_ENCODE;
        if (!CesGuest::Store(sjisCode, static_cast<uint16_t>(measuredCode ? 0xF040 : 0))) return CES_ERROR_INVALID_DST_BUFFER;
        return CES_ERROR_ILLEGAL_CODE;
    }
    uint8_t lead = 0;
    uint8_t trail = 0;
    jisToSjis(ku, ten, lead, trail);
    if (!CesGuest::Store(sjisCode, static_cast<uint16_t>(lead << 8 | trail))) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesSJisCodeToJisX0213(uint16_t sjisCode, uint8_t* men, uint8_t* ku, uint8_t* ten) {
    if (!men || !ku || !ten) return CES_ERROR_INVALID_DST_BUFFER;
    int row = 0;
    int cell = 0;
    if (!sjisToJis(static_cast<uint8_t>(sjisCode >> 8), static_cast<uint8_t>(sjisCode), row, cell)) return CES_ERROR_INVALID_ENCODE;
    if (!CesGuest::Store(men, static_cast<uint8_t>(row <= 94 ? 1 : 2))) return CES_ERROR_INVALID_DST_BUFFER;
    if (!CesGuest::Store(ku, static_cast<uint8_t>(row <= 94 ? static_cast<uint8_t>(row) : JIS_X0213_PLANE2_ROWS[row - 95]))) return CES_ERROR_INVALID_DST_BUFFER;
    if (!CesGuest::Store(ten, static_cast<uint8_t>(cell))) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesJisGetLevel(uint8_t plane, uint8_t row, uint8_t cell, uint32_t* level) {
    if (plane < 1 || plane > 2 || row < 1 || row > 94 || cell < 1 || cell > 94) {
        if (level && !CesGuest::Store(level, uint32_t{0})) return CES_ERROR_INVALID_PARAMETER;
        return CES_ERROR_ILLEGAL_CODE;
    }
    if (!level) return CES_ERROR_INVALID_PARAMETER;
    if (!CesGuest::Store(level, static_cast<uint32_t>(jisLevel(plane, row, cell)))) return CES_ERROR_INVALID_PARAMETER;
    return isJisX0213Assigned(plane, row, cell) ? 0 : CES_ERROR_UNASSIGNED_CODE;
}

int APS5_VABI sceCesJisX0213ToSJisCode(uint8_t men, uint8_t ku, uint8_t ten, uint16_t* sjisCode) {
    if (!sjisCode) return CES_ERROR_INVALID_DST_BUFFER;
    if (men < 1 || men > 2 || ku < 1 || ku > 94 || ten < 1 || ten > 94) return CES_ERROR_INVALID_ENCODE;
    int row = ku;
    if (men == 2) {
        const auto* found = std::find(std::begin(JIS_X0213_PLANE2_ROWS), std::end(JIS_X0213_PLANE2_ROWS), ku);
        if (found == std::end(JIS_X0213_PLANE2_ROWS)) return CES_ERROR_INVALID_ENCODE;
        row = 95 + static_cast<int>(found - std::begin(JIS_X0213_PLANE2_ROWS));
    }
    uint8_t lead = 0;
    uint8_t trail = 0;
    jisToSjis(row, ten, lead, trail);
    if (!CesGuest::Store(sjisCode, static_cast<uint16_t>(lead << 8 | trail))) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesSJisGetCode(const uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize, uint16_t* sjisCode) {
    if (!sjisBuffer) return CES_ERROR_INVALID_SRC_BUFFER;
    if (sjisMax == 0) return CES_ERROR_SRC_BUFFER_END;
    if (!sjisCode) return CES_ERROR_INVALID_DST_BUFFER;
    uint8_t bytes[2] = {};
    if (!CesGuest::CopyIn(bytes, sjisBuffer, std::min<uint32_t>(sjisMax, 2))) return CES_ERROR_INVALID_SRC_BUFFER;
    const uint8_t lead = bytes[0];
    if (isSjisSingle(lead)) {
        if (!CesGuest::Store(sjisCode, static_cast<uint16_t>(lead))) return CES_ERROR_INVALID_DST_BUFFER;
        if (sjisSize && !CesGuest::Store(sjisSize, uint32_t{1})) return CES_ERROR_INVALID_DST_BUFFER;
        return 0;
    }
    if (!((lead >= 0x81 && lead <= 0x9F) || (lead >= 0xE0 && lead <= 0xFC))) return CES_ERROR_INVALID_ENCODE;
    if (sjisMax < 2) return CES_ERROR_SRC_BUFFER_END;
    int row = 0;
    int cell = 0;
    if (!sjisToJis(lead, bytes[1], row, cell)) return CES_ERROR_INVALID_ENCODE;
    if (!CesGuest::Store(sjisCode, static_cast<uint16_t>(lead << 8 | bytes[1]))) return CES_ERROR_INVALID_DST_BUFFER;
    if (sjisSize && !CesGuest::Store(sjisSize, uint32_t{2})) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesSJisPutCode(uint16_t sjisCode, uint8_t* sjisBuffer, uint32_t sjisMax, uint32_t* sjisSize) {
    if (!sjisBuffer) return CES_ERROR_INVALID_DST_BUFFER;
    const uint8_t lead = static_cast<uint8_t>(sjisCode >> 8);
    const uint8_t trail = static_cast<uint8_t>(sjisCode);
    int row = 0;
    int cell = 0;
    const uint32_t size = lead == 0 ? 1 : 2;
    if (size == 1 ? !isSjisSingle(trail) : !sjisToJis(lead, trail, row, cell)) return CES_ERROR_INVALID_ENCODE;
    if (sjisMax < size) return CES_ERROR_DST_BUFFER_END;
    uint8_t bytes[2] = {};
    if (size == 2) bytes[0] = lead;
    bytes[size - 1] = trail;
    if (!CesGuest::CopyOut(sjisBuffer, bytes, size)) return CES_ERROR_INVALID_DST_BUFFER;
    if (sjisSize && !CesGuest::Store(sjisSize, size)) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesMbcToUcs2(const void* profile, const uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen, uint16_t* ucs2) {
    return profiledToUcs2(isMbcs, profile, mbcBuffer, mbcMax, mbcLen, ucs2);
}

int APS5_VABI sceCesMbcToUtf8(const void* profile, const uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen, uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Len) {
    return profiledToUtf8(isMbcs, profile, mbcBuffer, mbcMax, mbcLen, utf8Buffer, utf8Max, utf8Len);
}

int APS5_VABI sceCesMbcToUtf16(const void* profile, const uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Len) {
    return profiledToUtf16<NATIVE_BIG_ENDIAN>(isMbcs, profile, mbcBuffer, mbcMax, mbcLen, utf16Buffer, utf16Max, utf16Len);
}

int APS5_VABI sceCesMbcToUtf16be(const void* profile, const uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Len) {
    return profiledToUtf16<true>(isMbcs, profile, mbcBuffer, mbcMax, mbcLen, utf16Buffer, utf16Max, utf16Len);
}

int APS5_VABI sceCesMbcToUtf16le(const void* profile, const uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Len) {
    return profiledToUtf16<false>(isMbcs, profile, mbcBuffer, mbcMax, mbcLen, utf16Buffer, utf16Max, utf16Len);
}

int APS5_VABI sceCesMbcToUtf32(const void* profile, const uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen, uint32_t* utf32) {
    return profiledToUtf32<NATIVE_BIG_ENDIAN>(isMbcs, profile, mbcBuffer, mbcMax, mbcLen, utf32);
}

int APS5_VABI sceCesMbcToUtf32be(const void* profile, const uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen, uint32_t* utf32) {
    return profiledToUtf32<true>(isMbcs, profile, mbcBuffer, mbcMax, mbcLen, utf32);
}

int APS5_VABI sceCesMbcToUtf32le(const void* profile, const uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen, uint32_t* utf32) {
    return profiledToUtf32<false>(isMbcs, profile, mbcBuffer, mbcMax, mbcLen, utf32);
}

int APS5_VABI sceCesUcs2ToMbc(uint16_t ucs2, const void* profile, uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen) {
    return scalarToProfiled(isMbcs, ucs2, profile, mbcBuffer, mbcMax, mbcLen);
}

int APS5_VABI sceCesUtf8ToMbc(const uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Len, const void* profile, uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen) {
    return bufferToProfiled(isMbcs, utf8Buffer, utf8Max, utf8Len, profile, mbcBuffer, mbcMax, mbcLen, decodeScalarUtf8);
}

int APS5_VABI sceCesUtf16ToMbc(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Len, const void* profile, uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen) {
    return bufferToProfiled(isMbcs, utf16Buffer, utf16Max, utf16Len, profile, mbcBuffer, mbcMax, mbcLen, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesUtf16beToMbc(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Len, const void* profile, uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen) {
    return bufferToProfiled(isMbcs, utf16Buffer, utf16Max, utf16Len, profile, mbcBuffer, mbcMax, mbcLen, decodeUtf16<true>);
}

int APS5_VABI sceCesUtf16leToMbc(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Len, const void* profile, uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen) {
    return bufferToProfiled(isMbcs, utf16Buffer, utf16Max, utf16Len, profile, mbcBuffer, mbcMax, mbcLen, decodeUtf16<false>);
}

int APS5_VABI sceCesUtf32ToMbc(uint32_t utf32, const void* profile, uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen) {
    return scalarToProfiled(isMbcs, utf32, profile, mbcBuffer, mbcMax, mbcLen);
}

int APS5_VABI sceCesUtf32beToMbc(const uint32_t* utf32, const void* profile, uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen) {
    return utf32ToProfiled<true>(isMbcs, utf32, profile, mbcBuffer, mbcMax, mbcLen);
}

int APS5_VABI sceCesUtf32leToMbc(const uint32_t* utf32, const void* profile, uint8_t* mbcBuffer, uint32_t mbcMax, uint32_t* mbcLen) {
    return utf32ToProfiled<false>(isMbcs, utf32, profile, mbcBuffer, mbcMax, mbcLen);
}

int APS5_VABI sceCesSbcToUcs2(const uint8_t* profile, uint8_t sbc, uint16_t* ucs2) {
    uint32_t code = 0;
    if (const int result = sbcToUnit(profile, sbc, code); result != 0) {
        if (result == CES_ERROR_INVALID_PARAMETER) return result;
        if (ucs2 && !CesGuest::Store(ucs2, uint16_t{0})) return CES_ERROR_INVALID_DST_BUFFER;
        return result;
    }
    if (!ucs2) return CES_ERROR_INVALID_DST_BUFFER;
    if (!CesGuest::Store(ucs2, static_cast<uint16_t>(code))) return CES_ERROR_INVALID_DST_BUFFER;
    return 0;
}

int APS5_VABI sceCesSbcToUtf16(const uint8_t* profile, uint8_t sbc, uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len) {
    return sbcToUtf16<NATIVE_BIG_ENDIAN>(profile, sbc, utf16, utf16max, utf16Len);
}

int APS5_VABI sceCesSbcToUtf16be(const uint8_t* profile, uint8_t sbc, uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len) {
    return sbcToUtf16<true>(profile, sbc, utf16, utf16max, utf16Len);
}

int APS5_VABI sceCesSbcToUtf16le(const uint8_t* profile, uint8_t sbc, uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len) {
    return sbcToUtf16<false>(profile, sbc, utf16, utf16max, utf16Len);
}

int APS5_VABI sceCesSbcToUtf32(const uint8_t* profile, uint8_t sbc, uint32_t* utf32) {
    return sbcToUtf32<NATIVE_BIG_ENDIAN>(profile, sbc, utf32);
}

int APS5_VABI sceCesSbcToUtf32be(const uint8_t* profile, uint8_t sbc, uint32_t* utf32) {
    return sbcToUtf32<true>(profile, sbc, utf32);
}

int APS5_VABI sceCesSbcToUtf32le(const uint8_t* profile, uint8_t sbc, uint32_t* utf32) {
    return sbcToUtf32<false>(profile, sbc, utf32);
}

int APS5_VABI sceCesUcs2ToSbc(uint16_t ucs2, const uint8_t* profile, uint8_t* sbc) {
    return scalarToSbc(ucs2, profile, sbc);
}

int APS5_VABI sceCesUtf16ToSbc(const uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len, const uint8_t* profile, uint8_t* sbc) {
    return utf16ToSbc<NATIVE_BIG_ENDIAN>(utf16, utf16max, utf16Len, profile, sbc);
}

int APS5_VABI sceCesUtf16beToSbc(const uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len, const uint8_t* profile, uint8_t* sbc) {
    return utf16ToSbc<true>(utf16, utf16max, utf16Len, profile, sbc);
}

int APS5_VABI sceCesUtf16leToSbc(const uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len, const uint8_t* profile, uint8_t* sbc) {
    return utf16ToSbc<false>(utf16, utf16max, utf16Len, profile, sbc);
}

int APS5_VABI sceCesUtf32ToSbc(uint32_t utf32, const uint8_t* profile, uint8_t* sbc) {
    return scalarToSbc(utf32, profile, sbc);
}

int APS5_VABI sceCesUtf32beToSbc(const uint32_t* utf32, const uint8_t* profile, uint8_t* sbc) {
    return utf32ToSbc<true>(utf32, profile, sbc);
}

int APS5_VABI sceCesUtf32leToSbc(const uint32_t* utf32, const uint8_t* profile, uint8_t* sbc) {
    return utf32ToSbc<false>(utf32, profile, sbc);
}

int APS5_VABI sceCesUtf16StrToMbcsStr(void* context, const uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len, uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen) {
    return convertString(context, utf16, utf16max, utf16Len, mbcs, mbcsMax, mbcsLen, false, unitSource<decodeUtf16<NATIVE_BIG_ENDIAN>, uint16_t>, encodeMbcsClassified);
}

int APS5_VABI sceCesUtf16StrGetMbcsLen(void* context, const uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len, uint32_t* mbcsLen) {
    return convertString(context, utf16, utf16max, utf16Len, static_cast<uint8_t*>(nullptr), 0, mbcsLen, true, unitSource<decodeUtf16<NATIVE_BIG_ENDIAN>, uint16_t>, encodeMbcsClassified);
}

int APS5_VABI sceCesMbcsStrToUtf16Str(void* context, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen, uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len) {
    return convertString(context, mbcs, mbcsMax, mbcsLen, utf16, utf16max, utf16Len, false, decodeMbcsClassified, unitTarget<encodeUtf16, uint16_t>);
}

int APS5_VABI sceCesMbcsStrGetUtf16Len(void* context, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen, uint32_t* utf16Len) {
    return convertString(context, mbcs, mbcsMax, mbcsLen, static_cast<uint16_t*>(nullptr), 0, utf16Len, true, decodeMbcsClassified, unitTarget<encodeUtf16, uint16_t>);
}

int APS5_VABI sceCesUtf32StrToMbcsStr(void* context, const uint32_t* utf32, uint32_t utf32max, uint32_t* utf32Len, uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen) {
    return convertString(context, utf32, utf32max, utf32Len, mbcs, mbcsMax, mbcsLen, false, unitSource<decodeUtf32, uint32_t>, encodeMbcsClassified);
}

int APS5_VABI sceCesUtf32StrGetMbcsLen(void* context, const uint32_t* utf32, uint32_t utf32max, uint32_t* utf32Len, uint32_t* mbcsLen) {
    return convertString(context, utf32, utf32max, utf32Len, static_cast<uint8_t*>(nullptr), 0, mbcsLen, true, unitSource<decodeUtf32, uint32_t>, encodeMbcsClassified);
}

int APS5_VABI sceCesMbcsStrToUtf32Str(void* context, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen, uint32_t* utf32, uint32_t utf32max, uint32_t* utf32Len) {
    return convertString(context, mbcs, mbcsMax, mbcsLen, utf32, utf32max, utf32Len, false, decodeMbcsClassified, unitTarget<encodeUtf32, uint32_t>);
}

int APS5_VABI sceCesMbcsStrGetUtf32Len(void* context, const uint8_t* mbcs, uint32_t mbcsMax, uint32_t* mbcsLen, uint32_t* utf32Len) {
    return convertString(context, mbcs, mbcsMax, mbcsLen, static_cast<uint32_t*>(nullptr), 0, utf32Len, true, decodeMbcsClassified, unitTarget<encodeUtf32, uint32_t>);
}

void* APS5_VABI sceCesUcsProfileInitEucCnGb2312(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, EUC_CN_TAG, sizeof(EUC_CN_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitGbkCp936(void* sheet) {
    if (!sheet) return nullptr;
    if (!initGbSheet(sheet, GBK_TAG, 0, 0)) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitGb18030_2000(void* sheet) {
    if (!sheet) return nullptr;
    if (!initGbSheet(sheet, GB18030_2000_TAG, GB18030_2000.defaultRange, 1)) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitGb18030_2005(void* sheet) {
    if (!sheet) return nullptr;
    if (!initGbSheet(sheet, GB18030_2005_TAG, GB18030_2005.defaultRange, 1)) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitGb18030_2022(void* sheet) {
    const int savedErrno = errno;
    if (!sheet) {
        errno = savedErrno;
        return nullptr;
    }
    if (!initGbSheet(sheet, GB18030_2022_TAG, GB18030_2022.defaultRange, 1)) {
        errno = savedErrno;
        return nullptr;
    }
    errno = savedErrno;
    return sheet;
}

int APS5_VABI sceCesGbUcsProfileSet4ByteCharRange(void* profile, int range) {
    if (!profile) return CES_ERROR_INVALID_PROFILE;
    uint8_t tag[8]{};
    const int readErrno = errno;
    const bool tagCopied = GuestCopyIn_nid_no_patch(tag, profile, sizeof(tag));
    errno = readErrno;
    if (!tagCopied || isEucCn(tag) || isGbk(tag)) return CES_ERROR_INVALID_PROFILE;
    if (!isGb18030(tag)) throw std::runtime_error("sceCesGbUcsProfileSet4ByteCharRange: a profile other than the GB 18030, GBK and EUC-CN ones is not implemented");
    if (!gb18030Range(range)) return CES_ERROR_INVALID_PARAMETER;
    const uint8_t value = static_cast<uint8_t>(range);
    const int writeErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(static_cast<uint8_t*>(profile) + GB_RANGE_BYTE, &value, sizeof(value));
    errno = writeErrno;
    return copied ? 0 : CES_ERROR_INVALID_PROFILE;
}

int APS5_VABI sceCesGbUcsProfileSetUdaMapping(void* profile, int udaMapping) {
    if (!profile) return CES_ERROR_INVALID_PROFILE;
    uint8_t tag[8]{};
    const int readErrno = errno;
    const bool tagCopied = GuestCopyIn_nid_no_patch(tag, profile, sizeof(tag));
    errno = readErrno;
    if (!tagCopied || isEucCn(tag)) return CES_ERROR_INVALID_PROFILE;
    if (!isGb(tag)) throw std::runtime_error("sceCesGbUcsProfileSetUdaMapping: a profile other than the GB 18030, GBK and EUC-CN ones is not implemented");
    if (udaMapping != 0 && udaMapping != 1) return CES_ERROR_INVALID_PARAMETER;
    const uint8_t value = static_cast<uint8_t>(udaMapping);
    const int writeErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(static_cast<uint8_t*>(profile) + GB_UDA_BYTE, &value, sizeof(value));
    errno = writeErrno;
    return copied ? 0 : CES_ERROR_INVALID_PROFILE;
}

int APS5_VABI sceCesEucCnToUcs2(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* ucs2) {
    return profiledToUcs2(isEucCn, profile, eucBuffer, eucMax, eucSize, ucs2);
}

int APS5_VABI sceCesEucCnToUtf8(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length) {
    return profiledToUtf8(isEucCn, profile, eucBuffer, eucMax, eucSize, utf8Buffer, utf8Max, utf8Length);
}

int APS5_VABI sceCesEucCnToUtf16(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<NATIVE_BIG_ENDIAN>(isEucCn, profile, eucBuffer, eucMax, eucSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesEucCnToUtf16be(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<true>(isEucCn, profile, eucBuffer, eucMax, eucSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesEucCnToUtf16le(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<false>(isEucCn, profile, eucBuffer, eucMax, eucSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesEucCnToUtf32(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint32_t* utf32) {
    return profiledToUtf32<NATIVE_BIG_ENDIAN>(isEucCn, profile, eucBuffer, eucMax, eucSize, utf32);
}

int APS5_VABI sceCesEucCnToUtf32be(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint32_t* utf32) {
    return profiledToUtf32<true>(isEucCn, profile, eucBuffer, eucMax, eucSize, utf32);
}

int APS5_VABI sceCesEucCnToUtf32le(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint32_t* utf32) {
    return profiledToUtf32<false>(isEucCn, profile, eucBuffer, eucMax, eucSize, utf32);
}

int APS5_VABI sceCesUcs2ToEucCn(uint16_t ucs2, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return scalarToProfiled(isEucCn, ucs2, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUtf8ToEucCn(const uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucCn, utf8Buffer, utf8Max, utf8Length, profile, eucBuffer, eucMax, eucSize, decodeScalarUtf8);
}

int APS5_VABI sceCesUtf16ToEucCn(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucCn, utf16Buffer, utf16Max, utf16Length, profile, eucBuffer, eucMax, eucSize, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesUtf16beToEucCn(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucCn, utf16Buffer, utf16Max, utf16Length, profile, eucBuffer, eucMax, eucSize, decodeUtf16<true>);
}

int APS5_VABI sceCesUtf16leToEucCn(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucCn, utf16Buffer, utf16Max, utf16Length, profile, eucBuffer, eucMax, eucSize, decodeUtf16<false>);
}

int APS5_VABI sceCesUtf32ToEucCn(uint32_t utf32, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return scalarToProfiled(isEucCn, utf32, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUtf32beToEucCn(const uint32_t* utf32, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return utf32ToProfiled<true>(isEucCn, utf32, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUtf32leToEucCn(const uint32_t* utf32, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return utf32ToProfiled<false>(isEucCn, utf32, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesGbToUcs2(const void* profile, const uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize, uint16_t* ucs2) {
    return profiledToUcs2(isGb, profile, gbBuffer, gbMax, gbSize, ucs2);
}

int APS5_VABI sceCesGbToUtf8(const void* profile, const uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize, uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length) {
    return profiledToUtf8(isGb, profile, gbBuffer, gbMax, gbSize, utf8Buffer, utf8Max, utf8Length);
}

int APS5_VABI sceCesGbToUtf16(const void* profile, const uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<NATIVE_BIG_ENDIAN>(isGb, profile, gbBuffer, gbMax, gbSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesGbToUtf16be(const void* profile, const uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<true>(isGb, profile, gbBuffer, gbMax, gbSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesGbToUtf16le(const void* profile, const uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<false>(isGb, profile, gbBuffer, gbMax, gbSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesGbToUtf32(const void* profile, const uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize, uint32_t* utf32) {
    return profiledToUtf32<NATIVE_BIG_ENDIAN>(isGb, profile, gbBuffer, gbMax, gbSize, utf32);
}

int APS5_VABI sceCesGbToUtf32be(const void* profile, const uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize, uint32_t* utf32) {
    return profiledToUtf32<true>(isGb, profile, gbBuffer, gbMax, gbSize, utf32);
}

int APS5_VABI sceCesGbToUtf32le(const void* profile, const uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize, uint32_t* utf32) {
    return profiledToUtf32<false>(isGb, profile, gbBuffer, gbMax, gbSize, utf32);
}

int APS5_VABI sceCesUcs2ToGb(uint16_t ucs2, const void* profile, uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize) {
    return scalarToProfiled(isGb, ucs2, profile, gbBuffer, gbMax, gbSize);
}

int APS5_VABI sceCesUtf8ToGb(const uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length, const void* profile, uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize) {
    return bufferToProfiled(isGb, utf8Buffer, utf8Max, utf8Length, profile, gbBuffer, gbMax, gbSize, decodeScalarUtf8);
}

int APS5_VABI sceCesUtf16ToGb(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize) {
    return bufferToProfiled(isGb, utf16Buffer, utf16Max, utf16Length, profile, gbBuffer, gbMax, gbSize, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesUtf16beToGb(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize) {
    return bufferToProfiled(isGb, utf16Buffer, utf16Max, utf16Length, profile, gbBuffer, gbMax, gbSize, decodeUtf16<true>);
}

int APS5_VABI sceCesUtf16leToGb(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize) {
    return bufferToProfiled(isGb, utf16Buffer, utf16Max, utf16Length, profile, gbBuffer, gbMax, gbSize, decodeUtf16<false>);
}

int APS5_VABI sceCesUtf32ToGb(uint32_t utf32, const void* profile, uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize) {
    return scalarToProfiled(isGb, utf32, profile, gbBuffer, gbMax, gbSize);
}

int APS5_VABI sceCesUtf32beToGb(const uint32_t* utf32, const void* profile, uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize) {
    return utf32ToProfiled<true>(isGb, utf32, profile, gbBuffer, gbMax, gbSize);
}

int APS5_VABI sceCesUtf32leToGb(const uint32_t* utf32, const void* profile, uint8_t* gbBuffer, uint32_t gbMax, uint32_t* gbSize) {
    return utf32ToProfiled<false>(isGb, utf32, profile, gbBuffer, gbMax, gbSize);
}

int APS5_VABI sceCesEucKrToUcs2(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* ucs2) {
    return profiledToUcs2(isEucKr, profile, eucBuffer, eucMax, eucSize, ucs2);
}

int APS5_VABI sceCesEucKrToUtf16(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<NATIVE_BIG_ENDIAN>(isEucKr, profile, eucBuffer, eucMax, eucSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesEucKrToUtf16be(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<true>(isEucKr, profile, eucBuffer, eucMax, eucSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesEucKrToUtf16le(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<false>(isEucKr, profile, eucBuffer, eucMax, eucSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesEucKrToUtf32(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint32_t* utf32) {
    return profiledToUtf32<NATIVE_BIG_ENDIAN>(isEucKr, profile, eucBuffer, eucMax, eucSize, utf32);
}

int APS5_VABI sceCesEucKrToUtf32be(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint32_t* utf32) {
    return profiledToUtf32<true>(isEucKr, profile, eucBuffer, eucMax, eucSize, utf32);
}

int APS5_VABI sceCesEucKrToUtf32le(const void* profile, const uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize, uint32_t* utf32) {
    return profiledToUtf32<false>(isEucKr, profile, eucBuffer, eucMax, eucSize, utf32);
}

int APS5_VABI sceCesUhcToUcs2(const void* profile, const uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize, uint16_t* ucs2) {
    return profiledToUcs2(isUhc, profile, uhcBuffer, uhcMax, uhcSize, ucs2);
}

int APS5_VABI sceCesUhcToUtf16(const void* profile, const uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<NATIVE_BIG_ENDIAN>(isUhc, profile, uhcBuffer, uhcMax, uhcSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesUhcToUtf16be(const void* profile, const uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<true>(isUhc, profile, uhcBuffer, uhcMax, uhcSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesUhcToUtf16le(const void* profile, const uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<false>(isUhc, profile, uhcBuffer, uhcMax, uhcSize, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesUhcToUtf32(const void* profile, const uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize, uint32_t* utf32) {
    return profiledToUtf32<NATIVE_BIG_ENDIAN>(isUhc, profile, uhcBuffer, uhcMax, uhcSize, utf32);
}

int APS5_VABI sceCesUhcToUtf32be(const void* profile, const uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize, uint32_t* utf32) {
    return profiledToUtf32<true>(isUhc, profile, uhcBuffer, uhcMax, uhcSize, utf32);
}

int APS5_VABI sceCesUhcToUtf32le(const void* profile, const uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize, uint32_t* utf32) {
    return profiledToUtf32<false>(isUhc, profile, uhcBuffer, uhcMax, uhcSize, utf32);
}

int APS5_VABI sceCesBig5ToUcs2(const void* profile, const uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size, uint16_t* ucs2) {
    return profiledToUcs2(isBig5, profile, big5Buffer, big5Max, big5Size, ucs2);
}

int APS5_VABI sceCesBig5ToUtf16(const void* profile, const uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<NATIVE_BIG_ENDIAN>(isBig5, profile, big5Buffer, big5Max, big5Size, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesBig5ToUtf16be(const void* profile, const uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<true>(isBig5, profile, big5Buffer, big5Max, big5Size, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesBig5ToUtf16le(const void* profile, const uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size, uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length) {
    return profiledToUtf16<false>(isBig5, profile, big5Buffer, big5Max, big5Size, utf16Buffer, utf16Max, utf16Length);
}

int APS5_VABI sceCesBig5ToUtf32(const void* profile, const uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size, uint32_t* utf32) {
    return profiledToUtf32<NATIVE_BIG_ENDIAN>(isBig5, profile, big5Buffer, big5Max, big5Size, utf32);
}

int APS5_VABI sceCesBig5ToUtf32be(const void* profile, const uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size, uint32_t* utf32) {
    return profiledToUtf32<true>(isBig5, profile, big5Buffer, big5Max, big5Size, utf32);
}

int APS5_VABI sceCesBig5ToUtf32le(const void* profile, const uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size, uint32_t* utf32) {
    return profiledToUtf32<false>(isBig5, profile, big5Buffer, big5Max, big5Size, utf32);
}

int APS5_VABI sceCesUcs2ToEucKr(uint16_t ucs2, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return scalarToProfiled(isEucKr, ucs2, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUtf8ToEucKr(const uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucKr, utf8Buffer, utf8Max, utf8Length, profile, eucBuffer, eucMax, eucSize, decodeScalarUtf8);
}

int APS5_VABI sceCesUtf16ToEucKr(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucKr, utf16Buffer, utf16Max, utf16Length, profile, eucBuffer, eucMax, eucSize, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesUtf16beToEucKr(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucKr, utf16Buffer, utf16Max, utf16Length, profile, eucBuffer, eucMax, eucSize, decodeUtf16<true>);
}

int APS5_VABI sceCesUtf16leToEucKr(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return bufferToProfiled(isEucKr, utf16Buffer, utf16Max, utf16Length, profile, eucBuffer, eucMax, eucSize, decodeUtf16<false>);
}

int APS5_VABI sceCesUtf32ToEucKr(uint32_t utf32, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return scalarToProfiled(isEucKr, utf32, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUtf32beToEucKr(const uint32_t* utf32, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return utf32ToProfiled<true>(isEucKr, utf32, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUtf32leToEucKr(const uint32_t* utf32, const void* profile, uint8_t* eucBuffer, uint32_t eucMax, uint32_t* eucSize) {
    return utf32ToProfiled<false>(isEucKr, utf32, profile, eucBuffer, eucMax, eucSize);
}

int APS5_VABI sceCesUcs2ToUhc(uint16_t ucs2, const void* profile, uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize) {
    return scalarToProfiled(isUhc, ucs2, profile, uhcBuffer, uhcMax, uhcSize);
}

int APS5_VABI sceCesUtf8ToUhc(const uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length, const void* profile, uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize) {
    return bufferToProfiled(isUhc, utf8Buffer, utf8Max, utf8Length, profile, uhcBuffer, uhcMax, uhcSize, decodeScalarUtf8);
}

int APS5_VABI sceCesUtf16ToUhc(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize) {
    return bufferToProfiled(isUhc, utf16Buffer, utf16Max, utf16Length, profile, uhcBuffer, uhcMax, uhcSize, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesUtf16beToUhc(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize) {
    return bufferToProfiled(isUhc, utf16Buffer, utf16Max, utf16Length, profile, uhcBuffer, uhcMax, uhcSize, decodeUtf16<true>);
}

int APS5_VABI sceCesUtf16leToUhc(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize) {
    return bufferToProfiled(isUhc, utf16Buffer, utf16Max, utf16Length, profile, uhcBuffer, uhcMax, uhcSize, decodeUtf16<false>);
}

int APS5_VABI sceCesUtf32ToUhc(uint32_t utf32, const void* profile, uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize) {
    return scalarToProfiled(isUhc, utf32, profile, uhcBuffer, uhcMax, uhcSize);
}

int APS5_VABI sceCesUtf32beToUhc(const uint32_t* utf32, const void* profile, uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize) {
    return utf32ToProfiled<true>(isUhc, utf32, profile, uhcBuffer, uhcMax, uhcSize);
}

int APS5_VABI sceCesUtf32leToUhc(const uint32_t* utf32, const void* profile, uint8_t* uhcBuffer, uint32_t uhcMax, uint32_t* uhcSize) {
    return utf32ToProfiled<false>(isUhc, utf32, profile, uhcBuffer, uhcMax, uhcSize);
}

int APS5_VABI sceCesUcs2ToBig5(uint16_t ucs2, const void* profile, uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size) {
    return scalarToProfiled(isBig5, ucs2, profile, big5Buffer, big5Max, big5Size);
}

int APS5_VABI sceCesUtf8ToBig5(const uint8_t* utf8Buffer, uint32_t utf8Max, uint32_t* utf8Length, const void* profile, uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size) {
    return bufferToProfiled(isBig5, utf8Buffer, utf8Max, utf8Length, profile, big5Buffer, big5Max, big5Size, decodeScalarUtf8);
}

int APS5_VABI sceCesUtf16ToBig5(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size) {
    return bufferToProfiled(isBig5, utf16Buffer, utf16Max, utf16Length, profile, big5Buffer, big5Max, big5Size, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesUtf16beToBig5(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size) {
    return bufferToProfiled(isBig5, utf16Buffer, utf16Max, utf16Length, profile, big5Buffer, big5Max, big5Size, decodeUtf16<true>);
}

int APS5_VABI sceCesUtf16leToBig5(const uint16_t* utf16Buffer, uint32_t utf16Max, uint32_t* utf16Length, const void* profile, uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size) {
    return bufferToProfiled(isBig5, utf16Buffer, utf16Max, utf16Length, profile, big5Buffer, big5Max, big5Size, decodeUtf16<false>);
}

int APS5_VABI sceCesUtf32ToBig5(uint32_t utf32, const void* profile, uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size) {
    return scalarToProfiled(isBig5, utf32, profile, big5Buffer, big5Max, big5Size);
}

int APS5_VABI sceCesUtf32beToBig5(const uint32_t* utf32, const void* profile, uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size) {
    return utf32ToProfiled<true>(isBig5, utf32, profile, big5Buffer, big5Max, big5Size);
}

int APS5_VABI sceCesUtf32leToBig5(const uint32_t* utf32, const void* profile, uint8_t* big5Buffer, uint32_t big5Max, uint32_t* big5Size) {
    return utf32ToProfiled<false>(isBig5, utf32, profile, big5Buffer, big5Max, big5Size);
}


void* APS5_VABI sceCesUcsProfileInitEucJis2004(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, EUC_JIS2004_TAG, sizeof(EUC_JIS2004_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitSJis2004X0213(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, SJIS2004_TAG, sizeof(SJIS2004_TAG))) return nullptr;
    return sheet;
}

int APS5_VABI sceCesJiscsToUcs(const void* profile, uint32_t jiscs, uint32_t* ucs) {
    if (jiscs != 0x10000 && jiscs != 0x30000 && jiscs != 0x1002422 && !isMeasuredJiscs(jiscs)) throw std::runtime_error("sceCesJiscsToUcs: code " + hexCode(jiscs) + " is neither a single byte, a native JIS sequence, nor a row and cell 0x21-0x7E of planes 0-2; its form is not implemented");
    if (ucs) {
        const uint32_t zero = 0;
        const int savedErrno = errno;
        if (!GuestCopyOut_nid_no_patch(ucs, &zero, sizeof(zero))) {
            errno = savedErrno;
            return CES_ERROR_INVALID_DST_BUFFER;
        }
    }
    if (!profile) {
        if (jiscs == 0x8FA2AF) GuestFault_nid_no_patch(__func__);
        return CES_ERROR_INVALID_PROFILE;
    }
    uint8_t profileBytes[8]{};
    if (!copyProfileTag(profile, profileBytes)) return CES_ERROR_INVALID_PARAMETER;
    if (!isJiscsProfileBytes(profileBytes)) throw std::runtime_error("sceCesJiscsToUcs: a profile other than the eight JIS profiles is not implemented");
    uint32_t code = 0;
    const int result = jiscsToUnicode(profile, jiscs, code);
    if (result != 0) return result;
    if (!ucs) return CES_ERROR_INVALID_DST_BUFFER;
    const int savedErrno = errno;
    if (!GuestCopyOut_nid_no_patch(ucs, &code, sizeof(code))) {
        errno = savedErrno;
        return CES_ERROR_INVALID_DST_BUFFER;
    }
    return 0;
}

int APS5_VABI sceCesUcsToJiscs(uint32_t ucs, const void* profile, uint32_t* jiscs) {
    if (jiscs) {
        const uint32_t zero = 0;
        const int savedErrno = errno;
        if (!GuestCopyOut_nid_no_patch(jiscs, &zero, sizeof(zero))) {
            errno = savedErrno;
            return CES_ERROR_INVALID_DST_BUFFER;
        }
    }
    if (!isScalar(ucs)) return CES_ERROR_ILLEGAL_CODE;
    if (ucs > 0xFFFF && ucs >> 16 != 2) throw std::runtime_error("sceCesUcsToJiscs: code point " + hexCode(ucs) + " outside the BMP and plane 2 is not implemented");
    if (!profile) return CES_ERROR_INVALID_PROFILE;
    uint8_t profileBytes[8]{};
    if (!copyProfileTag(profile, profileBytes)) return CES_ERROR_INVALID_PARAMETER;
    if (!isJiscsProfileBytes(profileBytes)) throw std::runtime_error("sceCesUcsToJiscs: a profile other than the eight JIS profiles is not implemented");
    if (ucs > 0xFFFF && !isJis2004(profile)) return CES_ERROR_UNASSIGNED_CODE;
    uint32_t code = 0;
    const int result = unicodeToJiscs(profile, ucs, code);
    if (result != 0) return result;
    if (!jiscs) return CES_ERROR_INVALID_DST_BUFFER;
    const int savedErrno = errno;
    if (!GuestCopyOut_nid_no_patch(jiscs, &code, sizeof(code))) {
        errno = savedErrno;
        return CES_ERROR_INVALID_DST_BUFFER;
    }
    return 0;
}

void* APS5_VABI sceCesUcsProfileInitIso2022JpRfc1468(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, ISO2022_RFC1468_TAG, sizeof(ISO2022_RFC1468_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitIso2022JpCp50221(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, ISO2022_CP50221_TAG, sizeof(ISO2022_CP50221_TAG))) return nullptr;
    return sheet;
}

void* APS5_VABI sceCesUcsProfileInitIso2022JpCp50222(void* sheet) {
    if (!sheet) return nullptr;
    if (!CesGuest::CopyOut(sheet, ISO2022_CP50222_TAG, sizeof(ISO2022_CP50222_TAG))) return nullptr;
    return sheet;
}

int APS5_VABI sceCesIso2022UcsContextInit(void* context, const void* profile) {
    if (!context) return CES_ERROR_INVALID_PARAMETER;
    if (!profile) {
        uint8_t zeros[0x100] = {};
        (void)CesGuest::CopyOut(context, zeros, sizeof(zeros));
        return CES_ERROR_INVALID_PARAMETER;
    }
    if (!CesGuest::CopyOut(context, &profile, sizeof(profile))) return CES_ERROR_INVALID_PARAMETER;
    return 0;
}

int APS5_VABI sceCesIso2022UcsContextInitCopy(void* context, const void* source) {
    if (!context || !source) return CES_ERROR_INVALID_PARAMETER;
    const void* profile = nullptr;
    if (!contextProfile(source, profile)) return CES_ERROR_INVALID_PARAMETER;
    if (!CesGuest::CopyOut(context, &profile, sizeof(profile))) return CES_ERROR_INVALID_PARAMETER;
    return 0;
}

int APS5_VABI sceCesUtf8StrToIso2022Str(void* context, const uint8_t* utf8, uint32_t utf8max, uint32_t* utf8Len, uint8_t* iso, uint32_t isoMax, uint32_t* isoLen) {
    if (!iso) return CES_ERROR_INVALID_DST_BUFFER;
    return toIso2022(context, utf8, utf8max, utf8Len, iso, isoMax, isoLen, decodeIso2022Utf8);
}

int APS5_VABI sceCesUtf8StrGetIso2022Len(void* context, const uint8_t* utf8, uint32_t utf8max, uint32_t* utf8Len, uint32_t* isoLen) {
    return toIso2022(context, utf8, utf8max, utf8Len, static_cast<uint8_t*>(nullptr), 0, isoLen, decodeIso2022Utf8);
}

int APS5_VABI sceCesIso2022StrToUtf8Str(void* context, const uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, uint8_t* utf8, uint32_t utf8max, uint32_t* utf8Len) {
    if (!utf8) return CES_ERROR_INVALID_DST_BUFFER;
    return fromIso2022(context, iso, isoMax, isoLen, utf8, utf8max, utf8Len, encodeUtf8);
}

int APS5_VABI sceCesIso2022StrGetUtf8Len(void* context, const uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, uint32_t* utf8Len) {
    return fromIso2022(context, iso, isoMax, isoLen, static_cast<uint8_t*>(nullptr), 0, utf8Len, encodeUtf8);
}

int APS5_VABI sceCesUcs2StrToIso2022Str(void* context, const uint16_t* ucs2, uint32_t ucs2max, uint32_t* ucs2Len, uint8_t* iso, uint32_t isoMax, uint32_t* isoLen) {
    if (!iso) return CES_ERROR_INVALID_DST_BUFFER;
    return toIso2022(context, ucs2, ucs2max, ucs2Len, iso, isoMax, isoLen, decodeUcs2);
}

int APS5_VABI sceCesUcs2StrGetIso2022Len(void* context, const uint16_t* ucs2, uint32_t ucs2max, uint32_t* ucs2Len, uint32_t* isoLen) {
    return toIso2022(context, ucs2, ucs2max, ucs2Len, static_cast<uint8_t*>(nullptr), 0, isoLen, decodeUcs2);
}

int APS5_VABI sceCesIso2022StrToUcs2Str(void* context, const uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, uint16_t* ucs2, uint32_t ucs2max, uint32_t* ucs2Len) {
    if (!ucs2) return CES_ERROR_INVALID_DST_BUFFER;
    return fromIso2022(context, iso, isoMax, isoLen, ucs2, ucs2max, ucs2Len, encodeUcs2);
}

int APS5_VABI sceCesIso2022StrGetUcs2Len(void* context, const uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, uint32_t* ucs2Len) {
    return fromIso2022(context, iso, isoMax, isoLen, static_cast<uint16_t*>(nullptr), 0, ucs2Len, encodeUcs2);
}

int APS5_VABI sceCesUtf16StrToIso2022Str(void* context, const uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len, uint8_t* iso, uint32_t isoMax, uint32_t* isoLen) {
    if (!iso) return CES_ERROR_INVALID_DST_BUFFER;
    return toIso2022(context, utf16, utf16max, utf16Len, iso, isoMax, isoLen, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesUtf16StrGetIso2022Len(void* context, const uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len, uint32_t* isoLen) {
    return toIso2022(context, utf16, utf16max, utf16Len, static_cast<uint8_t*>(nullptr), 0, isoLen, decodeUtf16<NATIVE_BIG_ENDIAN>);
}

int APS5_VABI sceCesIso2022StrToUtf16Str(void* context, const uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, uint16_t* utf16, uint32_t utf16max, uint32_t* utf16Len) {
    if (!utf16) return CES_ERROR_INVALID_DST_BUFFER;
    return fromIso2022(context, iso, isoMax, isoLen, utf16, utf16max, utf16Len, encodeUtf16);
}

int APS5_VABI sceCesIso2022StrGetUtf16Len(void* context, const uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, uint32_t* utf16Len) {
    return fromIso2022(context, iso, isoMax, isoLen, static_cast<uint16_t*>(nullptr), 0, utf16Len, encodeUtf16);
}

int APS5_VABI sceCesUtf32StrToIso2022Str(void* context, const uint32_t* utf32, uint32_t utf32max, uint32_t* utf32Len, uint8_t* iso, uint32_t isoMax, uint32_t* isoLen) {
    if (!iso) return CES_ERROR_INVALID_DST_BUFFER;
    return toIso2022(context, utf32, utf32max, utf32Len, iso, isoMax, isoLen, decodeUtf32);
}

int APS5_VABI sceCesUtf32StrGetIso2022Len(void* context, const uint32_t* utf32, uint32_t utf32max, uint32_t* utf32Len, uint32_t* isoLen) {
    return toIso2022(context, utf32, utf32max, utf32Len, static_cast<uint8_t*>(nullptr), 0, isoLen, decodeUtf32);
}

int APS5_VABI sceCesIso2022StrToUtf32Str(void* context, const uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, uint32_t* utf32, uint32_t utf32max, uint32_t* utf32Len) {
    if (!utf32) return CES_ERROR_INVALID_DST_BUFFER;
    return fromIso2022(context, iso, isoMax, isoLen, utf32, utf32max, utf32Len, encodeUtf32);
}

int APS5_VABI sceCesIso2022StrGetUtf32Len(void* context, const uint8_t* iso, uint32_t isoMax, uint32_t* isoLen, uint32_t* utf32Len) {
    return fromIso2022(context, iso, isoMax, isoLen, static_cast<uint32_t*>(nullptr), 0, utf32Len, encodeUtf32);
}

}
