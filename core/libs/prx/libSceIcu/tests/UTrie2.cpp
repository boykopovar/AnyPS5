#include "prx/libSceIcu/libSceIcu.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t InvalidFormat = 3;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t ValueBits16 = 0;
constexpr std::int32_t ValueBits32 = 1;
constexpr std::int32_t ValueBitsInvalid = 2;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

template <typename TCall>
bool Throws(TCall call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

struct EnumRangeRecord {
    std::int32_t start;
    std::int32_t end;
    std::uint32_t value;
};

struct EnumContext {
    std::uint32_t mask;
    std::int32_t valueCalls;
    std::int32_t stopAfter;
    std::vector<EnumRangeRecord> ranges;
};

std::uint32_t APS5_VABI TransformValue_nid_no_patch(const void* context, std::uint32_t value) {
    auto* state = const_cast<EnumContext*>(static_cast<const EnumContext*>(context));
    ++state->valueCalls;
    return value ^ state->mask;
}

std::int8_t APS5_VABI CollectRange_nid_no_patch(const void* context, std::int32_t start, std::int32_t end, std::uint32_t value) {
    auto* state = const_cast<EnumContext*>(static_cast<const EnumContext*>(context));
    state->ranges.push_back({start, end, value});
    if (state->stopAfter > 0 && static_cast<std::int32_t>(state->ranges.size()) >= state->stopAfter) {
        return 0;
    }
    return 1;
}

struct TestSwapper {
    std::int8_t inIsBigEndian;
    std::uint8_t inCharset;
    std::int8_t outIsBigEndian;
    std::uint8_t outCharset;
    std::uint16_t (APS5_VABI* readUInt16)(std::uint16_t);
    std::uint32_t (APS5_VABI* readUInt32)(std::uint32_t);
    std::int32_t (APS5_VABI* compareInvChars)(const TestSwapper*, const char*, std::int32_t, const char16_t*, std::int32_t);
    void (APS5_VABI* writeUInt16)(std::uint16_t*, std::uint16_t);
    void (APS5_VABI* writeUInt32)(std::uint32_t*, std::uint32_t);
    std::int32_t (APS5_VABI* swapArray16)(const TestSwapper*, const void*, std::int32_t, void*, std::int32_t*);
    std::int32_t (APS5_VABI* swapArray32)(const TestSwapper*, const void*, std::int32_t, void*, std::int32_t*);
    std::int32_t (APS5_VABI* swapArray64)(const TestSwapper*, const void*, std::int32_t, void*, std::int32_t*);
    std::int32_t (APS5_VABI* swapInvChars)(const TestSwapper*, const void*, std::int32_t, void*, std::int32_t*);
    void (APS5_VABI* printError)(void*, const char*, void*);
    void* printErrorContext;
};

std::uint16_t ByteSwap16(std::uint16_t value) {
    return static_cast<std::uint16_t>((value >> 8) | (value << 8));
}

std::uint32_t ByteSwap32(std::uint32_t value) {
    return ((value & 0x000000FFu) << 24) |
           ((value & 0x0000FF00u) << 8) |
           ((value & 0x00FF0000u) >> 8) |
           ((value & 0xFF000000u) >> 24);
}

std::uint16_t APS5_VABI ReadNative16_nid_no_patch(std::uint16_t value) { return value; }
std::uint32_t APS5_VABI ReadNative32_nid_no_patch(std::uint32_t value) { return value; }
std::uint16_t APS5_VABI ReadSwapped16_nid_no_patch(std::uint16_t value) { return ByteSwap16(value); }
std::uint32_t APS5_VABI ReadSwapped32_nid_no_patch(std::uint32_t value) { return ByteSwap32(value); }
void APS5_VABI WriteNative16_nid_no_patch(std::uint16_t* dst, std::uint16_t value) { *dst = value; }
void APS5_VABI WriteNative32_nid_no_patch(std::uint32_t* dst, std::uint32_t value) { *dst = value; }
void APS5_VABI WriteSwapped16_nid_no_patch(std::uint16_t* dst, std::uint16_t value) { *dst = ByteSwap16(value); }
void APS5_VABI WriteSwapped32_nid_no_patch(std::uint32_t* dst, std::uint32_t value) { *dst = ByteSwap32(value); }

std::int32_t APS5_VABI SwapArray16_nid_no_patch(const TestSwapper* ds, const void* inData, std::int32_t length, void* outData,
                                                std::int32_t* status) {
    if (!status || *status > 0) return 0;
    if (!ds || !inData || length < 0 || (length & 1) != 0 || (length > 0 && !outData)) {
        *status = IllegalArgument;
        return 0;
    }
    const auto* src = static_cast<const std::uint16_t*>(inData);
    auto* dst = static_cast<std::uint16_t*>(outData);
    const std::int32_t count = length / 2;
    if (ds->inIsBigEndian == ds->outIsBigEndian) {
        if (src != dst && length > 0) std::memmove(dst, src, static_cast<std::size_t>(length));
    } else {
        for (std::int32_t index = 0; index < count; ++index) {
            dst[index] = ByteSwap16(src[index]);
        }
    }
    return length;
}

std::int32_t APS5_VABI SwapArray32_nid_no_patch(const TestSwapper* ds, const void* inData, std::int32_t length, void* outData,
                                                std::int32_t* status) {
    if (!status || *status > 0) return 0;
    if (!ds || !inData || length < 0 || (length & 3) != 0 || (length > 0 && !outData)) {
        *status = IllegalArgument;
        return 0;
    }
    const auto* src = static_cast<const std::uint32_t*>(inData);
    auto* dst = static_cast<std::uint32_t*>(outData);
    const std::int32_t count = length / 4;
    if (ds->inIsBigEndian == ds->outIsBigEndian) {
        if (src != dst && length > 0) std::memmove(dst, src, static_cast<std::size_t>(length));
    } else {
        for (std::int32_t index = 0; index < count; ++index) {
            dst[index] = ByteSwap32(src[index]);
        }
    }
    return length;
}

TestSwapper MakeSwapper(bool inBigEndian, bool outBigEndian) {
    TestSwapper swapper{};
    swapper.inIsBigEndian = inBigEndian ? 1 : 0;
    swapper.outIsBigEndian = outBigEndian ? 1 : 0;
    swapper.readUInt16 = inBigEndian ? ReadSwapped16_nid_no_patch : ReadNative16_nid_no_patch;
    swapper.readUInt32 = inBigEndian ? ReadSwapped32_nid_no_patch : ReadNative32_nid_no_patch;
    swapper.writeUInt16 = outBigEndian ? WriteSwapped16_nid_no_patch : WriteNative16_nid_no_patch;
    swapper.writeUInt32 = outBigEndian ? WriteSwapped32_nid_no_patch : WriteNative32_nid_no_patch;
    swapper.swapArray16 = SwapArray16_nid_no_patch;
    swapper.swapArray32 = SwapArray32_nid_no_patch;
    return swapper;
}

void TestDummyAndRoundTrip(std::int32_t valueBits, std::uint32_t initialValue, std::uint32_t errorValue) {
    std::int32_t status = Success;
    UTrie2* trie = utrie2_openDummy_nid_postfix(valueBits, initialValue, errorValue, &status);
    Expect(trie != nullptr && status == Success, "utrie2_openDummy");
    Expect(utrie2_isFrozen_nid_postfix(trie) == 1, "dummy trie is frozen");

    const std::uint32_t expectedInit = valueBits == ValueBits16 ? (initialValue & 0xFFFFu) : initialValue;
    const std::uint32_t expectedErr = valueBits == ValueBits16 ? (errorValue & 0xFFFFu) : errorValue;

    Expect(utrie2_get32_nid_postfix(trie, 0) == expectedInit, "get32 U+0000");
    Expect(utrie2_get32_nid_postfix(trie, 0x0041) == expectedInit, "get32 ASCII");
    Expect(utrie2_get32_nid_postfix(trie, 0xD800) == expectedInit, "get32 lead surrogate");
    Expect(utrie2_get32_nid_postfix(trie, 0x10FFFF) == expectedInit, "get32 max code point");
    Expect(utrie2_get32_nid_postfix(trie, -1) == expectedErr, "get32 negative");
    Expect(utrie2_get32_nid_postfix(trie, 0x110000) == expectedErr, "get32 out of range");
    Expect(utrie2_get32FromLeadSurrogateCodeUnit_nid_postfix(trie, 0xD800) == expectedInit, "lead surrogate unit");

    EnumContext enumState{0x55u, 0, 0, {}};
    utrie2_enum_nid_postfix(trie, TransformValue_nid_no_patch, CollectRange_nid_no_patch, &enumState);
    Expect(enumState.valueCalls > 0, "enumValue called");
    Expect(enumState.ranges.size() == 1, "single contiguous range");
    Expect(enumState.ranges[0].start == 0 && enumState.ranges[0].end == 0x10FFFF, "full Unicode range");
    Expect(enumState.ranges[0].value == (expectedInit ^ 0x55u), "transformed enum value");

    EnumContext leadState{0, 0, 0, {}};
    utrie2_enumForLeadSurrogate_nid_postfix(trie, 0xD800, nullptr, CollectRange_nid_no_patch, &leadState);
    Expect(leadState.ranges.size() == 1, "lead surrogate range count");
    Expect(leadState.ranges[0].start == 0x10000 && leadState.ranges[0].end == 0x103FF, "lead surrogate range bounds");
    Expect(leadState.ranges[0].value == expectedInit, "lead surrogate range value");

    EnumContext nonLeadState{0, 0, 0, {}};
    utrie2_enumForLeadSurrogate_nid_postfix(trie, 0x0041, nullptr, CollectRange_nid_no_patch, &nonLeadState);
    Expect(nonLeadState.ranges.empty(), "non-lead surrogate emits no ranges");

    utrie2_enum_nid_postfix(trie, nullptr, nullptr, nullptr);

    const std::uint8_t utf8[] = {0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98, 0x80};
    const std::int32_t nextIdx = utrie2_internalU8NextIndex_nid_postfix(trie, utf8[0], utf8 + 1, utf8 + sizeof(utf8));
    Expect((nextIdx & 7) == 2, "internalU8NextIndex consumes 2 trailing bytes for 3-byte UTF-8");
    const std::int32_t prevIdx = utrie2_internalU8PrevIndex_nid_postfix(trie, utf8[2], utf8, utf8 + 2);
    Expect((prevIdx & 7) == 2, "internalU8PrevIndex consumes 2 preceding bytes for 3-byte UTF-8");

    status = Success;
    const std::int32_t needed = utrie2_serialize_nid_postfix(trie, nullptr, 0, &status);
    Expect(status == BufferOverflow && needed > 0 && (needed & 3) == 0, "serialize preflight");

    std::vector<std::uint32_t> buffer(static_cast<std::size_t>(needed / 4));
    status = Success;
    const std::int32_t written = utrie2_serialize_nid_postfix(trie, buffer.data(), needed, &status);
    Expect(status == Success && written == needed, "serialize full");

    std::int32_t actualLength = 0;
    status = Success;
    UTrie2* reopened = utrie2_openFromSerialized_nid_postfix(valueBits, buffer.data(), written, &actualLength, &status);
    Expect(reopened != nullptr && status == Success && actualLength == written, "openFromSerialized round-trip");
    Expect(utrie2_isFrozen_nid_postfix(reopened) == 1, "reopened trie is frozen");
    Expect(utrie2_get32_nid_postfix(reopened, 0x1234) == expectedInit, "reopened get32");
    Expect(utrie2_get32_nid_postfix(reopened, 0x110000) == expectedErr, "reopened errorValue");

    const std::int32_t wrongBits = valueBits == ValueBits16 ? ValueBits32 : ValueBits16;
    status = Success;
    Expect(utrie2_openFromSerialized_nid_postfix(wrongBits, buffer.data(), written, nullptr, &status) == nullptr &&
               status == InvalidFormat,
           "openFromSerialized mismatched valueBits");

    std::vector<std::uint32_t> bigEndian(buffer.size());
    std::vector<std::uint32_t> roundTripped(buffer.size());
    const TestSwapper toBig = MakeSwapper(false, true);
    const TestSwapper toLittle = MakeSwapper(true, false);

    status = Success;
    const std::int32_t swappedToBig = utrie2_swap_nid_postfix(reinterpret_cast<const UDataSwapper*>(&toBig), buffer.data(),
                                                              written, bigEndian.data(), &status);
    Expect(status == Success && swappedToBig == written, "utrie2_swap LE->BE");

    status = Success;
    const std::int32_t swappedBack = utrie2_swap_nid_postfix(reinterpret_cast<const UDataSwapper*>(&toLittle), bigEndian.data(),
                                                             written, roundTripped.data(), &status);
    Expect(status == Success && swappedBack == written, "utrie2_swap BE->LE");
    Expect(std::memcmp(buffer.data(), roundTripped.data(), static_cast<std::size_t>(written)) == 0,
           "utrie2_swap round-trip bytes match");

    utrie2_close_nid_postfix(reopened);
    utrie2_close_nid_postfix(trie);
}

void TestErrorsAndNulls() {
    utrie2_close_nid_postfix(nullptr);

    std::int32_t failed = IllegalArgument;
    Expect(utrie2_openDummy_nid_postfix(ValueBits16, 0, 0, &failed) == nullptr && failed == IllegalArgument,
           "openDummy preserves incoming error");

    std::int32_t status = Success;
    Expect(utrie2_openDummy_nid_postfix(ValueBitsInvalid, 0, 0, &status) == nullptr && status == IllegalArgument,
           "openDummy invalid valueBits");

    Expect(Throws([] { utrie2_openDummy_nid_postfix(ValueBits16, 0, 0, nullptr); }), "openDummy null error");
    Expect(Throws([] { utrie2_get32_nid_postfix(nullptr, 0); }), "get32 null trie");
    Expect(Throws([] { utrie2_get32FromLeadSurrogateCodeUnit_nid_postfix(nullptr, 0xD800); }), "lead surrogate null trie");
    Expect(Throws([] { utrie2_isFrozen_nid_postfix(nullptr); }), "isFrozen null trie");
    Expect(Throws([] {
               std::int32_t err = Success;
               utrie2_openFromSerialized_nid_postfix(ValueBits16, nullptr, 16, nullptr, &err);
           }),
           "openFromSerialized null data with positive length");
}

void WriteHeader(std::vector<std::uint32_t>& words, std::uint16_t valueBits, std::uint16_t indexLength,
                 std::uint16_t shiftedDataLength, std::uint16_t dataNullOffset) {
    std::vector<std::uint8_t> bytes(words.size() * 4, 0);
    const std::uint32_t signature = 0x54726932u;
    const std::uint16_t index2NullOffset = 0;
    const std::uint16_t shiftedHighStart = 0;
    std::memcpy(bytes.data() + 0, &signature, 4);
    std::memcpy(bytes.data() + 4, &valueBits, 2);
    std::memcpy(bytes.data() + 6, &indexLength, 2);
    std::memcpy(bytes.data() + 8, &shiftedDataLength, 2);
    std::memcpy(bytes.data() + 10, &index2NullOffset, 2);
    std::memcpy(bytes.data() + 12, &dataNullOffset, 2);
    std::memcpy(bytes.data() + 14, &shiftedHighStart, 2);
    std::memcpy(words.data(), bytes.data(), bytes.size());
}

void WriteHeaderWithLayout(std::vector<std::uint32_t>& words, std::uint16_t valueBits, std::uint16_t indexLength,
                           std::uint16_t shiftedDataLength, std::uint16_t index2NullOffset, std::uint16_t dataNullOffset,
                           std::uint16_t shiftedHighStart) {
    std::vector<std::uint8_t> bytes(words.size() * 4, 0);
    const std::uint32_t signature = 0x54726932u;
    std::memcpy(bytes.data() + 0, &signature, 4);
    std::memcpy(bytes.data() + 4, &valueBits, 2);
    std::memcpy(bytes.data() + 6, &indexLength, 2);
    std::memcpy(bytes.data() + 8, &shiftedDataLength, 2);
    std::memcpy(bytes.data() + 10, &index2NullOffset, 2);
    std::memcpy(bytes.data() + 12, &dataNullOffset, 2);
    std::memcpy(bytes.data() + 14, &shiftedHighStart, 2);
    std::memcpy(words.data(), bytes.data(), bytes.size());
}

void TestMalformedSerializedBounds() {
    for (const std::int32_t valueBits : {ValueBits16, ValueBits32}) {
        const std::uint16_t indexLength = 16;
        const std::uint16_t shiftedDataLength = 40;
        const std::size_t dataBytes = (valueBits == ValueBits16 ? 2u : 4u) * (static_cast<std::size_t>(shiftedDataLength) << 2);
        const std::size_t totalBytes = 16u + static_cast<std::size_t>(indexLength) * 2u + dataBytes;
        std::vector<std::uint32_t> badNullOffset((totalBytes + 3u) / 4u, 0);
        const std::uint16_t outOfBoundsOffset = valueBits == ValueBits16 ? static_cast<std::uint16_t>(indexLength + 160u) : 160u;
        WriteHeader(badNullOffset, static_cast<std::uint16_t>(valueBits), indexLength, shiftedDataLength, outOfBoundsOffset);

        std::int32_t status = Success;
        Expect(utrie2_openFromSerialized_nid_postfix(valueBits, badNullOffset.data(), static_cast<std::int32_t>(totalBytes),
                                                     nullptr, &status) == nullptr &&
                   status == InvalidFormat,
               "openFromSerialized rejects out-of-bounds dataNullOffset");

        const std::uint16_t shortShiftedDataLength = 32;
        const std::size_t shortDataBytes =
            (valueBits == ValueBits16 ? 2u : 4u) * (static_cast<std::size_t>(shortShiftedDataLength) << 2);
        const std::size_t shortTotalBytes = 16u + static_cast<std::size_t>(indexLength) * 2u + shortDataBytes;
        std::vector<std::uint32_t> shortData((shortTotalBytes + 3u) / 4u, 0);
        WriteHeader(shortData, static_cast<std::uint16_t>(valueBits), indexLength, shortShiftedDataLength, 0);

        status = Success;
        Expect(utrie2_openFromSerialized_nid_postfix(valueBits, shortData.data(), static_cast<std::int32_t>(shortTotalBytes),
                                                     nullptr, &status) == nullptr &&
                   status == InvalidFormat,
               "openFromSerialized rejects dataLength <= UTRIE2_BAD_UTF8_DATA_OFFSET");
    }
}

struct ReentrantCloseContext {
    UTrie2* trie;
    std::int32_t calls;
};

std::int8_t APS5_VABI CloseDuringEnumRange_nid_no_patch(const void* context, std::int32_t, std::int32_t, std::uint32_t) {
    auto* state = const_cast<ReentrantCloseContext*>(static_cast<const ReentrantCloseContext*>(context));
    ++state->calls;
    utrie2_close_nid_postfix(state->trie);
    return 1;
}

void TestReentrantCloseDuringEnum() {
    std::int32_t status = Success;
    UTrie2* trie = utrie2_openDummy_nid_postfix(ValueBits16, 0x1111u, 0x2222u, &status);
    Expect(trie != nullptr && status == Success, "openDummy for reentrant close");

    ReentrantCloseContext ctx{trie, 0};
    utrie2_enum_nid_postfix(trie, nullptr, CloseDuringEnumRange_nid_no_patch, &ctx);
    Expect(ctx.calls > 0, "reentrant enum callback invoked");
}

void TestIndexLayoutAndBlockValidation() {
    for (const std::int32_t valueBits : {ValueBits16, ValueBits32}) {
        std::int32_t status = Success;
        UTrie2* trie = utrie2_openDummy_nid_postfix(valueBits, 0x1111u, 0x2222u, &status);
        Expect(trie != nullptr && status == Success, "openDummy for layout tests");

        status = Success;
        const std::int32_t needed = utrie2_serialize_nid_postfix(trie, nullptr, 0, &status);
        Expect(status == BufferOverflow && needed > 0, "serialize preflight for layout tests");

        std::vector<std::uint32_t> baseBuffer(static_cast<std::size_t>(needed / 4));
        status = Success;
        const std::int32_t written = utrie2_serialize_nid_postfix(trie, baseBuffer.data(), needed, &status);
        Expect(status == Success && written == needed, "serialize full for layout tests");
        utrie2_close_nid_postfix(trie);

        {
            std::vector<std::uint32_t> badIndexEntry = baseBuffer;
            auto* bytes = reinterpret_cast<std::uint8_t*>(badIndexEntry.data());
            auto* indices = reinterpret_cast<std::uint16_t*>(bytes + 16);
            indices[0] = static_cast<std::uint16_t>(10000u);
            status = Success;
            Expect(utrie2_openFromSerialized_nid_postfix(valueBits, badIndexEntry.data(), written, nullptr, &status) == nullptr &&
                       status == InvalidFormat,
                   "openFromSerialized rejects out-of-range data block reference in index-2");
        }

        {
            std::vector<std::uint32_t> badIndex2Null = baseBuffer;
            auto* bytes = reinterpret_cast<std::uint8_t*>(badIndex2Null.data());
            const std::uint16_t badNull = 2112u;
            std::memcpy(bytes + 10, &badNull, 2);
            status = Success;
            Expect(utrie2_openFromSerialized_nid_postfix(valueBits, badIndex2Null.data(), written, nullptr, &status) == nullptr &&
                       status == InvalidFormat,
                   "openFromSerialized rejects out-of-bounds index2NullOffset");
        }

        {
            std::vector<std::uint32_t> badHighStart = baseBuffer;
            auto* bytes = reinterpret_cast<std::uint8_t*>(badHighStart.data());
            const std::uint16_t highStartShifted = 0x0030u;
            std::memcpy(bytes + 14, &highStartShifted, 2);
            status = Success;
            Expect(utrie2_openFromSerialized_nid_postfix(valueBits, badHighStart.data(), written, nullptr, &status) == nullptr &&
                       status == InvalidFormat,
                   "openFromSerialized rejects inconsistent shiftedHighStart for indexLength");
        }

        {
            const std::uint16_t indexLength = 2112u + 64u;
            const std::uint16_t shiftedDataLength = 49u;
            const std::size_t dataBytes =
                (valueBits == ValueBits16 ? 2u : 4u) * (static_cast<std::size_t>(shiftedDataLength) << 2);
            const std::size_t totalBytes = 16u + static_cast<std::size_t>(indexLength) * 2u + dataBytes;
            std::vector<std::uint32_t> badIndex1((totalBytes + 3u) / 4u, 0);
            const std::uint16_t dataNull = valueBits == ValueBits16 ? indexLength : 0u;
            WriteHeaderWithLayout(badIndex1, static_cast<std::uint16_t>(valueBits), indexLength, shiftedDataLength, 0u, dataNull,
                                  0x0021u);

            auto* bytes = reinterpret_cast<std::uint8_t*>(badIndex1.data());
            auto* indices = reinterpret_cast<std::uint16_t*>(bytes + 16);
            const std::uint16_t validDataBlock = static_cast<std::uint16_t>((valueBits == ValueBits16 ? indexLength : 0u) >> 2);
            const std::uint16_t validUtf8Offset = valueBits == ValueBits16 ? indexLength : 0u;
            for (std::size_t i = 0; i < 2080u; ++i) {
                indices[i] = validDataBlock;
            }
            for (std::size_t i = 2080u; i < 2112u; ++i) {
                indices[i] = validUtf8Offset;
            }
            indices[2112u] = static_cast<std::uint16_t>(indexLength - 16u);
            for (std::size_t i = 2113u; i < indexLength; ++i) {
                indices[i] = validDataBlock;
            }

            status = Success;
            Expect(utrie2_openFromSerialized_nid_postfix(valueBits, badIndex1.data(), static_cast<std::int32_t>(totalBytes),
                                                         nullptr, &status) == nullptr &&
                       status == InvalidFormat,
                   "openFromSerialized rejects out-of-range index-1 block reference");
        }
    }
}

} // namespace

int main() {
    TestDummyAndRoundTrip(ValueBits16, 0x1234u, 0xBEEFu);
    TestDummyAndRoundTrip(ValueBits32, 0x12345678u, 0xDEADBEEFu);
    TestErrorsAndNulls();
    TestMalformedSerializedBounds();
    TestReentrantCloseDuringEnum();
    TestIndexLayoutAndBlockValidation();
    return 0;
}
