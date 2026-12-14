#include "prx/libSceIcu/include/DataSwap.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include "udataswp.h"
#include "utrie.h"
#include "utrie2_impl.h"
#include "ucptrie_impl.h"
#include "uresdata.h"
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error("icu data swap: " + message);
}

struct GuestSwapper;

using SwapFunction = std::int32_t (APS5_VABI*)(const UDataSwapper*, const void*, std::int32_t, void*, std::int32_t*);
using GuestSwap = std::int32_t (APS5_VABI*)(const GuestSwapper*, const void*, std::int32_t, void*, UErrorCode*);

struct GuestSwapper {
    UBool inIsBigEndian;
    std::uint8_t inCharset;
    UBool outIsBigEndian;
    std::uint8_t outCharset;
    std::uint16_t (APS5_VABI* readUInt16)(std::uint16_t);
    std::uint32_t (APS5_VABI* readUInt32)(std::uint32_t);
    std::int32_t (APS5_VABI* compareInvChars)(const GuestSwapper*, const char*, std::int32_t, const char16_t*, std::int32_t);
    void (APS5_VABI* writeUInt16)(std::uint16_t*, std::uint16_t);
    void (APS5_VABI* writeUInt32)(std::uint32_t*, std::uint32_t);
    GuestSwap swapArray16;
    GuestSwap swapArray32;
    GuestSwap swapArray64;
    GuestSwap swapInvChars;
    void (APS5_VABI* printError)(void*, const char*, VaList*);
    void* printErrorContext;
};

UDataSwapper* Reference = nullptr;
GuestSwapper Guest{};
int Context = 0;
int Calls = 0;
bool Mismatch = false;
std::string Messages;
GuestSwapper Inner{};
bool Nesting = false;
int Stray = 0;
const std::vector<std::uint8_t>* Nested = nullptr;
std::int32_t NestedResult = 0;

std::uint16_t APS5_VABI Read16(std::uint16_t value) {
    ++Calls;
    return Reference->readUInt16(value);
}

std::uint32_t APS5_VABI Read32(std::uint32_t value) {
    ++Calls;
    return Reference->readUInt32(value);
}

std::int32_t APS5_VABI Compare(const GuestSwapper* ds, const char* out, std::int32_t outLength, const char16_t* local, std::int32_t localLength) {
    ++Calls;
    Mismatch |= ds != &Guest;
    return Reference->compareInvChars(Reference, out, outLength, local, localLength);
}

void APS5_VABI Write16(std::uint16_t* destination, std::uint16_t value) {
    ++Calls;
    Reference->writeUInt16(destination, value);
}

void APS5_VABI Write32(std::uint32_t* destination, std::uint32_t value) {
    ++Calls;
    Reference->writeUInt32(destination, value);
}

std::uint16_t APS5_VABI InnerRead16(std::uint16_t value) {
    Stray += !Nesting;
    return Reference->readUInt16(value);
}

std::uint32_t APS5_VABI InnerRead32(std::uint32_t value) {
    Stray += !Nesting;
    return Reference->readUInt32(value);
}

template<UDataSwapFn* UDataSwapper::*Member>
std::int32_t APS5_VABI InnerSwap(const GuestSwapper* ds, const void* in, std::int32_t length, void* out, UErrorCode* status) {
    Stray += !Nesting;
    Mismatch |= ds != &Inner;
    return (Reference->*Member)(Reference, in, length, out, status);
}

void SwapNested() {
    const std::vector<std::uint8_t>* data = Nested;
    Nested = nullptr;
    std::vector<std::uint8_t> out(data->size(), 0xa5);
    std::int32_t status = U_ZERO_ERROR;
    Nesting = true;
    NestedResult = ucol_swapInverseUCA_nid_postfix(reinterpret_cast<const UDataSwapper*>(&Inner), data->data(),
        static_cast<std::int32_t>(data->size()), out.data(), &status);
    Nesting = false;
}

template<UDataSwapFn* UDataSwapper::*Member>
std::int32_t APS5_VABI Swap(const GuestSwapper* ds, const void* in, std::int32_t length, void* out, UErrorCode* status) {
    ++Calls;
    Mismatch |= ds != &Guest;
    if (Nested) SwapNested();
    return (Reference->*Member)(Reference, in, length, out, status);
}

void APS5_VABI Print(void* context, const char* format, VaList* arguments) {
    Mismatch |= context != &Context;
    char text[512];
    vsnprintf_nid_postfix(text, sizeof(text), format, arguments);
    Messages += text;
}

const UDataSwapper* Open(bool inBig, bool outBig, std::uint8_t outCharset, bool print = true) {
    if (Reference) udata_closeSwapper(Reference);
    UErrorCode status = U_ZERO_ERROR;
    Reference = udata_openSwapper(inBig, U_ASCII_FAMILY, outBig, outCharset, &status);
    Require(U_SUCCESS(status) && Reference, "udata_openSwapper failed");
    Guest = {inBig, U_ASCII_FAMILY, outBig, outCharset, Read16, Read32, Compare, Write16, Write32, Swap<&UDataSwapper::swapArray16>,
        Swap<&UDataSwapper::swapArray32>, Swap<&UDataSwapper::swapArray64>, Swap<&UDataSwapper::swapInvChars>,
        print ? Print : nullptr, &Context};
    Calls = 0;
    Mismatch = false;
    Messages.clear();
    return reinterpret_cast<const UDataSwapper*>(&Guest);
}

std::vector<std::uint8_t> Load(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.good(), "cannot read " + path);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::uint64_t Hash(const std::uint8_t* bytes, std::size_t size) {
    std::uint64_t hash = 1469598103934665603ull;
    for (std::size_t index = 0; index < size; ++index) hash = (hash ^ bytes[index]) * 1099511628211ull;
    return hash;
}

std::vector<std::uint8_t> InverseUca() {
    std::vector<std::uint8_t> bytes(108, 0);
    const std::uint8_t header[] = {0x20, 0, 0xda, 0x27, 20, 0, 0, 0, 0, 0, 2, 0, 'I', 'n', 'v', 'C', 2, 1, 0, 0, 6, 0, 0, 0};
    std::memcpy(bytes.data(), header, sizeof(header));
    const std::uint32_t words[] = {76, 3, 4, 32, 68};
    std::memcpy(bytes.data() + 32, words, sizeof(words));
    bytes[52] = 6;
    for (std::uint32_t index = 0; index < 9; ++index) {
        const std::uint32_t word = 0x01020304u + index;
        std::memcpy(bytes.data() + 64 + 4 * index, &word, sizeof(word));
    }
    const std::uint16_t units[] = {0x4142, 0x4344, 0x4546, 0x4748};
    std::memcpy(bytes.data() + 100, units, sizeof(units));
    return bytes;
}

std::vector<std::uint8_t> Bytes(std::size_t n) {
    std::vector<std::uint8_t> v(n);
    for (std::size_t i = 0; i < n; ++i) v[i] = static_cast<std::uint8_t>(i * 7 + 1);
    return v;
}

template <typename Field> void At(std::vector<std::uint8_t>& v, std::size_t off, Field value) {
    std::memcpy(v.data() + off, &value, sizeof(value));
}

std::vector<std::uint8_t> UcptrieImage() {
    const std::size_t index = UCPTRIE_SMALL_INDEX_LENGTH;
    const std::size_t data = 160;
    auto v = Bytes(16 + index * 2 + data * 2);
    At<std::uint32_t>(v, 0, UCPTRIE_SIG);
    At<std::uint16_t>(v, 4, static_cast<std::uint16_t>((UCPTRIE_TYPE_SMALL << 6) | UCPTRIE_VALUE_BITS_16));
    At<std::uint16_t>(v, 6, static_cast<std::uint16_t>(index));
    At<std::uint16_t>(v, 8, static_cast<std::uint16_t>(data));
    At<std::uint16_t>(v, 10, 0xffff);
    return v;
}

std::vector<std::uint8_t> Utrie2Image() {
    const std::size_t index = UTRIE2_INDEX_1_OFFSET;
    const std::size_t data = UTRIE2_DATA_START_OFFSET;
    auto v = Bytes(16 + index * 2 + data * 2);
    At<std::uint32_t>(v, 0, UTRIE2_SIG);
    At<std::uint16_t>(v, 4, UTRIE2_16_VALUE_BITS);
    At<std::uint16_t>(v, 6, static_cast<std::uint16_t>(index));
    At<std::uint16_t>(v, 8, static_cast<std::uint16_t>(data >> 2));
    return v;
}

std::vector<std::uint8_t> UtrieImage() {
    const std::size_t index = UTRIE_BMP_INDEX_LENGTH;
    const std::size_t data = UTRIE_DATA_BLOCK_LENGTH;
    auto v = Bytes(16 + index * 2 + data * 2);
    At<std::uint32_t>(v, 0, 0x54726965u);
    At<std::uint32_t>(v, 4, (static_cast<std::uint32_t>(UTRIE_INDEX_SHIFT) << 4) | UTRIE_SHIFT);
    At<std::int32_t>(v, 8, static_cast<std::int32_t>(index));
    At<std::int32_t>(v, 12, static_cast<std::int32_t>(data));
    return v;
}

void CheckDispatcher() {
    const std::vector<std::tuple<std::string, std::vector<std::uint8_t>, std::int32_t, std::uint64_t>> cases = {
        {"Tri3", UcptrieImage(), 464, 0xdd024deaf11073c7ull},
        {"Tri2", Utrie2Image(), 4624, 0xc615ff205eb58d25ull},
        {"Trie", UtrieImage(), 4176, 0x6814b1af7a3487d4ull},
    };
    for (const auto& [label, image, size, hash] : cases) {
        const UDataSwapper* ds = Open(false, true, U_ASCII_FAMILY);
        std::vector<std::uint8_t> out(image.size() * 2, 0xa5);
        std::int32_t status = U_ZERO_ERROR;
        Require(utrie_swapAnyVersion_nid_postfix(ds, image.data(), static_cast<std::int32_t>(image.size()), out.data(), &status) == size,
            std::string("dispatcher ") + label + " size");
        Require(status == 0, std::string("dispatcher ") + label + " status");
        Require(Hash(out.data(), size) == hash, std::string("dispatcher ") + label + " hash");
        Require(utrie_swapAnyVersion_nid_postfix(Open(false, true, U_ASCII_FAMILY), image.data(), -1, nullptr, &status) == 0 &&
            status == U_INVALID_FORMAT_ERROR, std::string("dispatcher ") + label + " cannot identify a generation from length alone");
    }
}

void Expect(const char* name, SwapFunction swap, const std::vector<std::uint8_t>& data, bool inBig, std::uint8_t outCharset,
    std::int32_t size, std::uint64_t hash) {
    const std::string label = name;
    const UDataSwapper* ds = Open(inBig, !inBig, outCharset);
    std::int32_t status = U_ZERO_ERROR;
    Require(swap(ds, data.data(), -1, nullptr, &status) == size && status == U_ZERO_ERROR, label + " preflight");
    std::vector<std::uint8_t> out(data.size(), 0xa5);
    Require(swap(ds, data.data(), static_cast<std::int32_t>(data.size()), out.data(), &status) == size, label + " length");
    Require(status == U_ZERO_ERROR && Hash(out.data(), size) == hash, label + " bytes differ from ICU 68.2");
    Require(Calls > 0 && !Mismatch && Messages.empty(), label + " guest swapper calls");
    std::vector<std::uint8_t> inPlace(data);
    Require(swap(ds, inPlace.data(), size, inPlace.data(), &status) == size && Hash(inPlace.data(), size) == hash, label + " in place");
    if (outCharset != U_ASCII_FAMILY) return;
    ds = Open(!inBig, inBig, U_ASCII_FAMILY);
    std::vector<std::uint8_t> back(data.size(), 0xa5);
    Require(swap(ds, out.data(), size, back.data(), &status) == size && status == U_ZERO_ERROR, label + " reverse swap");
    Require(std::memcmp(back.data(), data.data(), size) == 0, label + " round trip");
}

std::vector<std::uint8_t> Utrie(bool is32, bool latin1Linear) {
    const std::uint32_t options = 5u | (2u << 4) | (is32 ? 0x100u : 0u) | (latin1Linear ? 0x200u : 0u);
    const std::uint32_t header[] = {0x54726965u, options, 2048u, 288u};
    std::vector<std::uint8_t> bytes(sizeof(header) + 2048 * 2 + 288 * (is32 ? 4 : 2));
    std::memcpy(bytes.data(), header, sizeof(header));
    for (std::size_t index = sizeof(header); index < bytes.size(); ++index) bytes[index] = static_cast<std::uint8_t>(index * 31 + 7);
    return bytes;
}

void ExpectUtrie(bool is32, bool latin1Linear) {
    const auto data = Utrie(is32, latin1Linear);
    const auto size = static_cast<std::int32_t>(data.size());
    const std::string label = std::string("utrie_swap ") + (is32 ? "32" : "16") + (latin1Linear ? " linear" : "");
    const UDataSwapper* ds = Open(false, true, U_ASCII_FAMILY);
    UErrorCode hostStatus = U_ZERO_ERROR;
    std::vector<std::uint8_t> expected(data.size(), 0xa5);
    Require(utrie_swap(Reference, data.data(), size, expected.data(), &hostStatus) == size && U_SUCCESS(hostStatus), label + " host");
    std::int32_t status = U_ZERO_ERROR;
    Require(utrie_swap_nid_postfix(ds, data.data(), -1, nullptr, &status) == size && status == U_ZERO_ERROR, label + " preflight");
    std::vector<std::uint8_t> out(data.size(), 0xa5);
    Require(utrie_swap_nid_postfix(ds, data.data(), size, out.data(), &status) == size && status == U_ZERO_ERROR, label + " length");
    Require(out == expected && out != data, label + " bytes differ from host utrie_swap");
    const std::size_t dataStart = 16 + 2048 * 2;
    for (std::size_t index = 0; index < data.size(); ++index) {
        const std::size_t unit = index < 16 || (is32 && index >= dataStart) ? 4 : 2;
        const std::size_t start = index < 16 ? 0 : index < dataStart ? 16 : dataStart;
        const std::size_t offset = (index - start) % unit;
        Require(out[index] == data[index - offset + (unit - 1 - offset)], label + " byte order");
    }
    Require(Calls > 0 && !Mismatch && Messages.empty(), label + " guest swapper calls");
    ds = Open(true, false, U_ASCII_FAMILY);
    std::vector<std::uint8_t> back(data.size(), 0xa5);
    Require(utrie_swap_nid_postfix(ds, out.data(), size, back.data(), &status) == size && back == data, label + " round trip");
}

void ExpectError(const char* name, SwapFunction swap, const UDataSwapper* ds, const std::vector<std::uint8_t>& data,
    std::int32_t length, std::int32_t expected, const std::string& message) {
    std::vector<std::uint8_t> out(data.size(), 0xa5);
    std::int32_t status = U_ZERO_ERROR;
    Messages.clear();
    Require(swap(ds, data.data(), length, length < 0 ? nullptr : out.data(), &status) == 0, std::string(name) + " length");
    Require(status == expected, std::string(name) + " status " + std::to_string(status));
    Require(Messages == message, std::string(name) + " message " + Messages);
}


std::string HostMessages;

void U_CALLCONV HostPrint(void*, const char* format, va_list arguments) {
    char text[512];
    std::vsnprintf(text, sizeof(text), format, arguments);
    HostMessages += text;
}

void ExpectBundle(const std::string& label, const std::vector<std::uint8_t>& data, bool inBig, std::uint8_t outCharset) {
    const UDataSwapper* ds = Open(inBig, !inBig, outCharset);
    const auto length = static_cast<std::int32_t>(data.size());
    UErrorCode hostStatus = U_ZERO_ERROR;
    std::vector<std::uint8_t> expected(data.size(), 0xa5);
    const std::int32_t size = ures_swap(Reference, data.data(), length, expected.data(), &hostStatus);
    Require(U_SUCCESS(hostStatus) && size > 0 && size <= length, label + " host");
    std::int32_t status = U_ZERO_ERROR;
    Require(ures_swap_nid_postfix(ds, data.data(), -1, nullptr, &status) == size && status == U_ZERO_ERROR, label + " preflight");
    std::vector<std::uint8_t> out(data.size(), 0xa5);
    Require(ures_swap_nid_postfix(ds, data.data(), length, out.data(), &status) == size && status == U_ZERO_ERROR, label + " length");
    Require(out == expected && out != data, label + " bytes differ from host ures_swap");
    Require(Calls > 0 && !Mismatch && Messages.empty(), label + " guest swapper calls");
    std::vector<std::uint8_t> inPlace(data);
    Require(ures_swap_nid_postfix(ds, inPlace.data(), length, inPlace.data(), &status) == size && status == U_ZERO_ERROR &&
        std::memcmp(inPlace.data(), expected.data(), size) == 0, label + " in place");
    if (outCharset != U_ASCII_FAMILY) return;
    ds = Open(!inBig, inBig, U_ASCII_FAMILY);
    std::vector<std::uint8_t> back(data.size(), 0xa5);
    Require(ures_swap_nid_postfix(ds, out.data(), size, back.data(), &status) == size && status == U_ZERO_ERROR, label + " reverse swap");
    Require(std::memcmp(back.data(), data.data(), size) == 0, label + " round trip");
}

void ExpectBundleError(const std::string& label, const std::vector<std::uint8_t>& data, std::int32_t length) {
    const UDataSwapper* ds = Open(true, false, U_ASCII_FAMILY);
    Reference->printError = HostPrint;
    HostMessages.clear();
    UErrorCode hostStatus = U_ZERO_ERROR;
    std::vector<std::uint8_t> expected(data.size(), 0xa5);
    const std::int32_t hostLength = ures_swap(Reference, data.data(), length, length < 0 ? nullptr : expected.data(), &hostStatus);
    Require(U_FAILURE(hostStatus) && !HostMessages.empty(), label + " host");
    std::vector<std::uint8_t> out(data.size(), 0xa5);
    std::int32_t status = U_ZERO_ERROR;
    Require(ures_swap_nid_postfix(ds, data.data(), length, length < 0 ? nullptr : out.data(), &status) == hostLength, label + " length");
    Require(status == hostStatus, label + " status " + std::to_string(status));
    Require(Messages == HostMessages, label + " message " + Messages);
    Require(!Mismatch, label + " guest swapper calls");
}

}

int main() {
    const std::string c = ANYPS5_ICU_SOURCE_DIR;
    const std::string j = ANYPS5_ICU4J_DIR;
    const auto uca = Load(c + "/data/in/coll/ucadata-unihan.icu");
    const auto names = Load(c + "/data/in/unames.icu");
    const auto nfkc = Load(c + "/data/in/nfkc.nrm");
    const std::string data = j + "/core/src/main/resources/com/ibm/icu/impl/data/icudata/";
    const auto aliases = Load(j + "/charset/src/main/resources/com/ibm/icu/impl/data/icudata/cnvalias.icu");
    const auto sentences = Load(data + "brkitr/sent.brk");
    const auto thai = Load(data + "brkitr/thaidict.dict");

    Expect("ucol_swap", ucol_swap_nid_postfix, uca, false, U_ASCII_FAMILY, 597156, 0xeb252b3ed693aab3ull);
    Expect("uchar_swapNames", uchar_swapNames_nid_postfix, names, false, U_ASCII_FAMILY, 341800, 0xf232ca23487db496ull);
    Expect("ucnv_swapAliases", ucnv_swapAliases_nid_postfix, aliases, true, U_ASCII_FAMILY, 64002, 0x85027cc94f720382ull);
    Expect("ucnv_swapAliases ebcdic", ucnv_swapAliases_nid_postfix, aliases, true, U_EBCDIC_FAMILY, 64002, 0x32b4da2b6980799full);
    Expect("ubrk_swap", ubrk_swap_nid_postfix, sentences, true, U_ASCII_FAMILY, 19856, 0x2aa99e351b3ec8dbull);
    Expect("udict_swap", udict_swap_nid_postfix, thai, true, U_ASCII_FAMILY, 126136, 0xed9762d97726425full);
    Expect("ucol_swapInverseUCA", ucol_swapInverseUCA_nid_postfix, InverseUca(), false, U_ASCII_FAMILY, 108, 0x6596453c50400663ull);
    Expect("ucptrie_swap", ucptrie_swap_nid_postfix, UcptrieImage(), false, U_ASCII_FAMILY, 464, 0xdd024deaf11073c7ull);
    CheckDispatcher();
    auto version4 = nfkc;
    version4[16] = 4;
    Expect("unorm2_swap", unorm2_swap_nid_postfix, version4, false, U_ASCII_FAMILY, 56124, 0xd10e2e66a389b595ull);

    const UDataSwapper* ds = Open(false, true, U_ASCII_FAMILY);
    const std::string version5 = "unorm2_swap(): data format 4e.72.6d.32 (format version 05) is not recognized as Normalizer2 data\n";
    ExpectError("unorm2_swap version 5", unorm2_swap_nid_postfix, ds, nfkc, static_cast<std::int32_t>(nfkc.size()), U_UNSUPPORTED_ERROR, version5);
    ExpectError("unorm2_swap version 5 preflight", unorm2_swap_nid_postfix, ds, nfkc, -1, U_UNSUPPORTED_ERROR, version5);
    std::vector<std::uint8_t> header(nfkc.size(), 0xa5);
    std::int32_t status = U_ZERO_ERROR;
    unorm2_swap_nid_postfix(ds, nfkc.data(), static_cast<std::int32_t>(nfkc.size()), header.data(), &status);
    Require(Hash(header.data(), 64) == 0xdac5848313196a28ull, "unorm2_swap version 5 header differs from ICU 68.2");
    ExpectError("unorm2_swap version 5 truncated header", unorm2_swap_nid_postfix, ds, nfkc, 28, U_INDEX_OUTOFBOUNDS_ERROR,
        "udata_swapDataHeader(): header size mismatch - headerSize 32 infoSize 20 length 28\n");
    ExpectError("uchar_swapNames short", uchar_swapNames_nid_postfix, ds, names, 40, U_INDEX_OUTOFBOUNDS_ERROR,
        "uchar_swapNames(): too few bytes (8 after header) for unames.icu\n");
    ExpectError("uchar_swapNames truncated", uchar_swapNames_nid_postfix, ds, names, 100, U_INDEX_OUTOFBOUNDS_ERROR,
        "uchar_swapNames(): too few bytes (68 after header) for unames.icu\n");
    ExpectError("ucol_swap on Nrm2", ucol_swap_nid_postfix, ds, nfkc, static_cast<std::int32_t>(nfkc.size()), U_UNSUPPORTED_ERROR,
        "ucol_swap(): data format 4e.72.6d.32 (format version 05.00) is not recognized as collation data\n");
    ExpectError("ucol_swap null swapper", ucol_swap_nid_postfix, nullptr, uca, static_cast<std::int32_t>(uca.size()), U_ILLEGAL_ARGUMENT_ERROR, "");
    Require(!Mismatch, "a guest callback received the host swapper or context");

    std::vector<std::uint8_t> untouched(aliases.size(), 0xa5);
    status = U_BUFFER_OVERFLOW_ERROR;
    Require(ucnv_swapAliases_nid_postfix(ds, aliases.data(), static_cast<std::int32_t>(aliases.size()), untouched.data(), &status) == 0,
        "ucnv_swapAliases ran after a failure");
    Require(status == U_BUFFER_OVERFLOW_ERROR && untouched[0] == 0xa5, "ucnv_swapAliases changed state after a failure");

    Require(ucol_looksLikeCollationBinary_nid_postfix(ds, uca.data(), static_cast<std::int32_t>(uca.size())) == 1, "ucadata not recognized");
    Require(ucol_looksLikeCollationBinary_nid_postfix(ds, nfkc.data(), static_cast<std::int32_t>(nfkc.size())) == 0, "Nrm2 recognized");
    Require(ucol_looksLikeCollationBinary_nid_postfix(nullptr, uca.data(), -1) == 0, "null swapper recognized");
    Require(ucol_looksLikeCollationBinary_nid_postfix(ds, uca.data(), 10) == 1, "short ucadata not recognized as ICU 68.2 does");

    std::vector<std::uint8_t> version3(168, 0);
    const std::uint32_t tableSize = 168;
    const std::uint32_t magic = 0x20030618u;
    std::memcpy(version3.data(), &tableSize, sizeof(tableSize));
    std::memcpy(version3.data() + 16, &magic, sizeof(magic));
    version3[80] = 3;
    Require(ucol_looksLikeCollationBinary_nid_postfix(ds, version3.data(), 168) == 1, "format version 3 collation not recognized");
    Require(ucol_looksLikeCollationBinary_nid_postfix(Open(true, false, U_ASCII_FAMILY), version3.data(), 168) == 0,
        "format version 3 collation recognized with the wrong input byte order");
    version3[65] = 1;
    ds = Open(false, true, U_ASCII_FAMILY);
    Require(ucol_looksLikeCollationBinary_nid_postfix(ds, version3.data(), 168) == 0, "format version 3 byte order flag ignored");
    Require(ucol_looksLikeCollationBinary_nid_postfix(ds, version3.data(), -1) == 0, "format version 3 byte order flag ignored in preflight");

    const auto inverse = InverseUca();
    ds = Open(false, true, U_ASCII_FAMILY);
    Inner = Guest;
    Inner.readUInt16 = InnerRead16;
    Inner.readUInt32 = InnerRead32;
    Inner.swapArray16 = InnerSwap<&UDataSwapper::swapArray16>;
    Inner.swapArray32 = InnerSwap<&UDataSwapper::swapArray32>;
    Inner.swapArray64 = InnerSwap<&UDataSwapper::swapArray64>;
    Inner.swapInvChars = InnerSwap<&UDataSwapper::swapInvChars>;
    Inner.printError = nullptr;
    Nested = &inverse;
    std::vector<std::uint8_t> outer(names.size(), 0xa5);
    status = U_ZERO_ERROR;
    Require(uchar_swapNames_nid_postfix(ds, names.data(), static_cast<std::int32_t>(names.size()), outer.data(), &status) == 341800 &&
        status == U_ZERO_ERROR && Hash(outer.data(), 341800) == 0xf232ca23487db496ull, "swap around a nested swap differs from ICU 68.2");
    Require(!Nested && NestedResult == 108 && Stray == 0 && !Mismatch, "a nested swap left its swapper in place");

    ds = Open(false, true, U_ASCII_FAMILY, false);
    status = U_ZERO_ERROR;
    Require(unorm2_swap_nid_postfix(ds, nfkc.data(), static_cast<std::int32_t>(nfkc.size()), header.data(), &status) == 0 &&
        status == U_UNSUPPORTED_ERROR, "unorm2_swap version 5 without printError");
    for (const bool is32 : {false, true}) {
        for (const bool latin1Linear : {false, true}) ExpectUtrie(is32, latin1Linear);
    }
    const auto trie = Utrie(false, false);
    ds = Open(false, true, U_ASCII_FAMILY);
    ExpectError("utrie_swap short header", utrie_swap_nid_postfix, ds, trie, 15, U_INDEX_OUTOFBOUNDS_ERROR, "");
    ExpectError("utrie_swap truncated", utrie_swap_nid_postfix, ds, trie, static_cast<std::int32_t>(trie.size()) - 1, U_INDEX_OUTOFBOUNDS_ERROR, "");
    auto notTrie = trie;
    notTrie[0] ^= 1;
    ExpectError("utrie_swap signature", utrie_swap_nid_postfix, ds, notTrie, static_cast<std::int32_t>(notTrie.size()), U_INVALID_FORMAT_ERROR, "");
    auto shortLinear = Utrie(false, true);
    const std::uint32_t tooShort = 64;
    std::memcpy(shortLinear.data() + 12, &tooShort, sizeof(tooShort));
    ExpectError("utrie_swap linear Latin-1 too short", utrie_swap_nid_postfix, ds, shortLinear, -1, U_INVALID_FORMAT_ERROR, "");
    ExpectError("utrie_swap null swapper", utrie_swap_nid_postfix, nullptr, trie, static_cast<std::int32_t>(trie.size()), U_ILLEGAL_ARGUMENT_ERROR, "");

    const std::string cnv = j + "/charset/src/main/resources/com/ibm/icu/impl/data/icudata/";
    struct Converter {
        const char* file;
        std::uint8_t charset;
        std::int32_t size;
        std::uint64_t hash;
    };
    const Converter converters[] = {
        {"ibm-37_P100-1995", U_ASCII_FAMILY, 2802, 0x9a1902eb5c293ddfull},
        {"ibm-37_P100-1995", U_EBCDIC_FAMILY, 2802, 0x66af671373027718ull},
        {"gsm-03.38-2009", U_ASCII_FAMILY, 3200, 0x1dc7e48dee46c222ull},
        {"jisx-212", U_ASCII_FAMILY, 71484, 0x67d4a85f52dae050ull},
        {"lmb-excp", U_ASCII_FAMILY, 11532, 0xc8046011d73f6964ull},
        {"cns-11643-1992", U_ASCII_FAMILY, 116068, 0x53803d1f315e0e83ull},
        {"icu-internal-compound-t", U_ASCII_FAMILY, 320932, 0xd5c1b746dd1cc5d3ull},
        {"gb18030-2022", U_ASCII_FAMILY, 233024, 0x3e95b1403245fb0cull},
        {"euc-jp-2007", U_ASCII_FAMILY, 97268, 0x38c014c9a29008f2ull},
        {"ibm-964_P110-1999", U_ASCII_FAMILY, 150372, 0xdd97bb614031bccaull},
        {"ibm-930_P120-1999", U_ASCII_FAMILY, 99780, 0xcd232731942d651eull},
        {"ibm-930_P120-1999", U_EBCDIC_FAMILY, 99780, 0x936adf71de2b6e15ull},
        {"ibm-937_P110-1999", U_ASCII_FAMILY, 1268, 0x6e7d979f74f47216ull},
    };
    for (const Converter& converter : converters) {
        const std::string label = std::string("ucnv_swap ") + converter.file + (converter.charset == U_EBCDIC_FAMILY ? " ebcdic" : "");
        Expect(label.c_str(), ucnv_swap_nid_postfix, Load(cnv + converter.file + ".cnv"), true, converter.charset, converter.size, converter.hash);
    }

    const auto jis = Load(cnv + "jisx-212.cnv");
    const auto lmb = Load(cnv + "lmb-excp.cnv");
    const auto sbcs = Load(cnv + "ibm-37_P100-1995.cnv");
    const auto jisFull = static_cast<std::int32_t>(jis.size());
    ds = Open(true, false, U_ASCII_FAMILY);
    const std::string notCnv = " is not recognized as an ICU .cnv conversion table\n";
    const std::string aliasesMessage = "ucnv_swap(): data format 43.76.41.6c (format version 03.00)" + notCnv;
    ExpectError("ucnv_swap aliases", ucnv_swap_nid_postfix, ds, aliases, static_cast<std::int32_t>(aliases.size()), U_UNSUPPORTED_ERROR, aliasesMessage);
    ExpectError("ucnv_swap aliases preflight", ucnv_swap_nid_postfix, ds, aliases, -1, U_UNSUPPORTED_ERROR, aliasesMessage);
    auto version = jis;
    version[17] = 1;
    const std::string versionMessage = "ucnv_swap(): data format 63.6e.76.74 (format version 06.01)" + notCnv;
    ExpectError("ucnv_swap version", ucnv_swap_nid_postfix, ds, version, jisFull, U_UNSUPPORTED_ERROR, versionMessage);
    ExpectError("ucnv_swap version preflight", ucnv_swap_nid_postfix, ds, version, -1, U_UNSUPPORTED_ERROR, versionMessage);
    ExpectError("ucnv_swap truncated header", ucnv_swap_nid_postfix, ds, jis, 28, U_INDEX_OUTOFBOUNDS_ERROR,
        "udata_swapDataHeader(): header size mismatch - headerSize 144 infoSize 20 length 28\n");
    ExpectError("ucnv_swap short table", ucnv_swap_nid_postfix, ds, jis, 194, U_INDEX_OUTOFBOUNDS_ERROR,
        "ucnv_swap(): too few bytes (50 after header) for an ICU .cnv conversion table\n");
    ExpectError("ucnv_swap short MBCS header", ucnv_swap_nid_postfix, ds, jis, 264, U_INDEX_OUTOFBOUNDS_ERROR,
        "ucnv_swap(): too few bytes (20 after headers) for an ICU MBCS .cnv conversion table\n");
    auto mbcsVersion = jis;
    mbcsVersion[244] = 3;
    const std::string mbcsVersionMessage = "ucnv_swap(): unsupported _MBCSHeader.version 3.4\n";
    ExpectError("ucnv_swap MBCS version", ucnv_swap_nid_postfix, ds, mbcsVersion, jisFull, U_UNSUPPORTED_ERROR, mbcsVersionMessage);
    ExpectError("ucnv_swap MBCS version preflight", ucnv_swap_nid_postfix, ds, mbcsVersion, -1, U_UNSUPPORTED_ERROR, mbcsVersionMessage);
    auto outputType = jis;
    outputType[271] = 7;
    const std::string outputTypeMessage = "ucnv_swap(): unsupported MBCS output type 0x7\n";
    ExpectError("ucnv_swap output type", ucnv_swap_nid_postfix, ds, outputType, jisFull, U_UNSUPPORTED_ERROR, outputTypeMessage);
    ExpectError("ucnv_swap output type preflight", ucnv_swap_nid_postfix, ds, outputType, -1, U_UNSUPPORTED_ERROR, outputTypeMessage);
    auto smallSbcs = sbcs;
    smallSbcs[244] = 5;
    smallSbcs[245] = 3;
    smallSbcs[279] = 0x48;
    const std::string smallMessage = "ucnv_swap(): unsupported combination of makeconv --small with SBCS\n";
    ExpectError("ucnv_swap small SBCS", ucnv_swap_nid_postfix, ds, smallSbcs, static_cast<std::int32_t>(smallSbcs.size()), U_UNSUPPORTED_ERROR,
        smallMessage);
    ExpectError("ucnv_swap small SBCS preflight", ucnv_swap_nid_postfix, ds, smallSbcs, -1, U_UNSUPPORTED_ERROR, smallMessage);
    ExpectError("ucnv_swap extension short header", ucnv_swap_nid_postfix, ds, lmb, 284, U_INDEX_OUTOFBOUNDS_ERROR,
        "ucnv_swap(): too few bytes (40 after headers) for an ICU MBCS .cnv conversion table with extension data\n");
    ExpectError("ucnv_swap short MBCS tables", ucnv_swap_nid_postfix, ds, jis, 284, U_INDEX_OUTOFBOUNDS_ERROR,
        "ucnv_swap(): too few bytes (40 after headers) for an ICU MBCS .cnv conversion table\n");
    ExpectError("ucnv_swap truncated MBCS", ucnv_swap_nid_postfix, ds, jis, 70000, U_INDEX_OUTOFBOUNDS_ERROR,
        "ucnv_swap(): too few bytes (69756 after headers) for an ICU MBCS .cnv conversion table\n");
    ExpectError("ucnv_swap truncated extension", ucnv_swap_nid_postfix, ds, lmb, 11000, U_INDEX_OUTOFBOUNDS_ERROR,
        "ucnv_swap(): too few bytes (10756 after headers) for an ICU MBCS .cnv conversion table with extension data\n");
    ExpectError("ucnv_swap null swapper", ucnv_swap_nid_postfix, nullptr, jis, jisFull, U_ILLEGAL_ARGUMENT_ERROR, "");
    std::vector<std::uint8_t> untouchedCnv(jis.size(), 0xa5);
    status = U_BUFFER_OVERFLOW_ERROR;
    Require(ucnv_swap_nid_postfix(ds, jis.data(), jisFull, untouchedCnv.data(), &status) == 0, "ucnv_swap ran after a failure");
    Require(status == U_BUFFER_OVERFLOW_ERROR && untouchedCnv[0] == 0xa5, "ucnv_swap changed state after a failure");
    Require(!Mismatch, "a guest callback received the host swapper or context during ucnv_swap");

    const auto pool = Load(data + "pool.res");
    const auto english = Load(data + "en.res");
    const auto supplemental = Load(data + "supplementalData.res");
    const auto german = Load(j + "/collate/src/main/resources/com/ibm/icu/impl/data/icudata/coll/de.res");
    ExpectBundle("ures_swap pool bundle", pool, true, U_ASCII_FAMILY);
    ExpectBundle("ures_swap pool keys", english, true, U_ASCII_FAMILY);
    ExpectBundle("ures_swap format version 2", supplemental, true, U_ASCII_FAMILY);
    ExpectBundle("ures_swap format version 2 ebcdic", supplemental, true, U_EBCDIC_FAMILY);
    ExpectBundle("ures_swap collation binary", german, true, U_ASCII_FAMILY);
    const auto englishFull = static_cast<std::int32_t>(english.size());
    ExpectBundleError("ures_swap truncated header", english, 28);
    ExpectBundleError("ures_swap too few bytes", english, 52);
    ExpectBundleError("ures_swap resource top", english, englishFull - 16);
    ExpectBundleError("ures_swap brk", sentences, static_cast<std::int32_t>(sentences.size()));
    ExpectBundleError("ures_swap brk preflight", sentences, -1);
    auto bundleVersion10 = english;
    bundleVersion10[16] = 1;
    bundleVersion10[17] = 0;
    ExpectBundleError("ures_swap format version 1.0", bundleVersion10, englishFull);
    auto bundleVersion4 = english;
    bundleVersion4[16] = 4;
    ExpectBundleError("ures_swap format version 4", bundleVersion4, englishFull);
    auto fewIndexes = english;
    fewIndexes[32 + 7] = 4;
    ExpectBundleError("ures_swap too few indexes", fewIndexes, englishFull);
    ExpectBundleError("ures_swap too few indexes preflight", fewIndexes, -1);
    ds = Open(true, false, U_ASCII_FAMILY);
    ExpectError("ures_swap null swapper", ures_swap_nid_postfix, nullptr, english, englishFull, U_ILLEGAL_ARGUMENT_ERROR, "");
    std::vector<std::uint8_t> untouchedBundle(english.size(), 0xa5);
    status = U_BUFFER_OVERFLOW_ERROR;
    Require(ures_swap_nid_postfix(ds, english.data(), englishFull, untouchedBundle.data(), &status) == 0, "ures_swap ran after a failure");
    Require(status == U_BUFFER_OVERFLOW_ERROR && untouchedBundle[0] == 0xa5, "ures_swap changed state after a failure");
    Require(!Mismatch, "a guest callback received the host swapper or context during ures_swap");
    udata_closeSwapper(Reference);
    return 0;
}
