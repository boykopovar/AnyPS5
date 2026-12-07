#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace {

constexpr std::uint32_t UtextMagic = 0x345ad82c;
constexpr std::int32_t UtextHeapAllocated = 1;
constexpr std::int32_t UtextExtraHeapAllocated = 2;
constexpr std::int32_t UtextOpen = 4;

constexpr std::int32_t ProviderLengthIsExpensive = 1 << 1;
constexpr std::int32_t ProviderStableChunks = 1 << 2;
constexpr std::int32_t ProviderWritable = 1 << 3;
constexpr std::int32_t ProviderHasMetaData = 1 << 4;
constexpr std::int32_t ProviderOwnsText = 1 << 5;

constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t IndexOutOfBoundsError = 8;
constexpr std::int32_t NoWritePermission = 30;
constexpr std::int32_t Sentinel = -1;

constexpr std::int32_t Utf8ChunkCapacity = 128;
constexpr std::int32_t Utf8MaxChunkBytes = 250;

struct GuestUText;

struct GuestUTextFuncs {
    std::int32_t tableSize;
    std::int32_t reserved1;
    std::int32_t reserved2;
    std::int32_t reserved3;
    UText* (APS5_VABI* clone)(UText*, const UText*, std::int8_t, std::int32_t*);
    std::int64_t (APS5_VABI* nativeLength)(UText*);
    std::int8_t (APS5_VABI* access)(UText*, std::int64_t, std::int8_t);
    std::int32_t (APS5_VABI* extract)(UText*, std::int64_t, std::int64_t, char16_t*, std::int32_t, std::int32_t*);
    std::int32_t (APS5_VABI* replace)(UText*, std::int64_t, std::int64_t, const char16_t*, std::int32_t, std::int32_t*);
    void (APS5_VABI* copy)(UText*, std::int64_t, std::int64_t, std::int64_t, std::int8_t, std::int32_t*);
    std::int64_t (APS5_VABI* mapOffsetToNative)(const UText*);
    std::int32_t (APS5_VABI* mapNativeIndexToUTF16)(const UText*, std::int64_t);
    void (APS5_VABI* close)(UText*);
    void (APS5_VABI* spare1)(UText*);
    void (APS5_VABI* spare2)(UText*);
    void (APS5_VABI* spare3)(UText*);
};

struct GuestUText {
    std::uint32_t magic;
    std::int32_t flags;
    std::int32_t providerProperties;
    std::int32_t sizeOfStruct;
    std::int64_t chunkNativeLimit;
    std::int32_t extraSize;
    std::int32_t nativeIndexingLimit;
    std::int64_t chunkNativeStart;
    std::int32_t chunkOffset;
    std::int32_t chunkLength;
    const char16_t* chunkContents;
    const GuestUTextFuncs* pFuncs;
    void* pExtra;
    const void* context;
    const void* p;
    const void* q;
    const void* r;
    void* privP;
    std::int64_t a;
    std::int32_t b;
    std::int32_t c;
    std::int64_t privA;
    std::int32_t privB;
    std::int32_t privC;
};

static_assert(sizeof(GuestUText) == 144);
static_assert(offsetof(GuestUText, pFuncs) == 56);
static_assert(offsetof(GuestUText, pExtra) == 64);
static_assert(offsetof(GuestUText, context) == 72);
static_assert(offsetof(GuestUTextFuncs, close) == 80);

struct Utf8ChunkBuffer {
    char16_t chunk[Utf8ChunkCapacity];
    std::uint8_t nativeIndexMap[Utf8ChunkCapacity + 1];
    std::uint8_t utf16IndexMap[Utf8MaxChunkBytes + 5];
};

GuestUText* AsGuest(UText* ut) {
    return reinterpret_cast<GuestUText*>(ut);
}

const GuestUText* AsGuest(const UText* ut) {
    return reinterpret_cast<const GuestUText*>(ut);
}

bool IsLeadSurrogate(char16_t c) {
    return (c & 0xfc00u) == 0xd800u;
}

bool IsTrailSurrogate(char16_t c) {
    return (c & 0xfc00u) == 0xdc00u;
}

std::int32_t CombineSurrogates(char16_t lead, char16_t trail) {
    return static_cast<std::int32_t>(0x10000u + ((static_cast<std::uint32_t>(lead) & 0x3ffu) << 10) + (static_cast<std::uint32_t>(trail) & 0x3ffu));
}

bool IsUtf8Trail(std::uint8_t b) {
    return (b & 0xc0u) == 0x80u;
}

std::int32_t DecodeUtf8At(const std::uint8_t* bytes, std::int64_t& pos, std::int64_t limit) {
    const std::uint8_t b0 = bytes[pos++];
    if (b0 < 0x80u) return static_cast<std::int32_t>(b0);
    if (b0 >= 0xc2u && b0 <= 0xdfu) {
        if (pos < limit && IsUtf8Trail(bytes[pos])) {
            const std::uint8_t b1 = bytes[pos++];
            return static_cast<std::int32_t>(((b0 & 0x1fu) << 6) | (b1 & 0x3fu));
        }
        return 0xfffd;
    }
    if (b0 >= 0xe0u && b0 <= 0xefu) {
        if (pos + 1 < limit) {
            const std::uint8_t b1 = bytes[pos];
            const std::uint8_t b2 = bytes[pos + 1];
            const bool validB1 = (b0 == 0xe0u) ? (b1 >= 0xa0u && b1 <= 0xbfu)
                               : (b0 == 0xedu) ? (b1 >= 0x80u && b1 <= 0x9fu)
                                               : IsUtf8Trail(b1);
            if (validB1 && IsUtf8Trail(b2)) {
                pos += 2;
                return static_cast<std::int32_t>(((b0 & 0x0fu) << 12) | ((b1 & 0x3fu) << 6) | (b2 & 0x3fu));
            }
        }
        return 0xfffd;
    }
    if (b0 >= 0xf0u && b0 <= 0xf4u) {
        if (pos + 2 < limit) {
            const std::uint8_t b1 = bytes[pos];
            const std::uint8_t b2 = bytes[pos + 1];
            const std::uint8_t b3 = bytes[pos + 2];
            const bool validB1 = (b0 == 0xf0u) ? (b1 >= 0x90u && b1 <= 0xbfu)
                               : (b0 == 0xf4u) ? (b1 >= 0x80u && b1 <= 0x8fu)
                                               : IsUtf8Trail(b1);
            if (validB1 && IsUtf8Trail(b2) && IsUtf8Trail(b3)) {
                pos += 3;
                return static_cast<std::int32_t>(((b0 & 0x07u) << 18) | ((b1 & 0x3fu) << 12) | ((b2 & 0x3fu) << 6) | (b3 & 0x3fu));
            }
        }
        return 0xfffd;
    }
    return 0xfffd;
}

std::int64_t PinToRange(std::int64_t index, std::int64_t limit) {
    if (index < 0) return 0;
    if (index > limit) return limit;
    return index;
}

UText* APS5_VABI UcharsClone(UText* dest, const UText* src, std::int8_t deep, std::int32_t* status);
std::int64_t APS5_VABI UcharsLength(UText* ut);
std::int8_t APS5_VABI UcharsAccess(UText* ut, std::int64_t index, std::int8_t forward);
std::int32_t APS5_VABI UcharsExtract(UText* ut, std::int64_t start, std::int64_t limit, char16_t* dest, std::int32_t destCapacity, std::int32_t* status);
void APS5_VABI UcharsClose(UText* ut);

UText* APS5_VABI Utf8Clone(UText* dest, const UText* src, std::int8_t deep, std::int32_t* status);
std::int64_t APS5_VABI Utf8Length(UText* ut);
std::int8_t APS5_VABI Utf8Access(UText* ut, std::int64_t index, std::int8_t forward);
std::int32_t APS5_VABI Utf8Extract(UText* ut, std::int64_t start, std::int64_t limit, char16_t* dest, std::int32_t destCapacity, std::int32_t* status);
std::int64_t APS5_VABI Utf8MapOffsetToNative(const UText* ut);
std::int32_t APS5_VABI Utf8MapNativeIndexToUTF16(const UText* ut, std::int64_t nativeIndex);
void APS5_VABI Utf8Close(UText* ut);

const GuestUTextFuncs UcharsFuncs = {
    static_cast<std::int32_t>(sizeof(GuestUTextFuncs)),
    0,
    0,
    0,
    UcharsClone,
    UcharsLength,
    UcharsAccess,
    UcharsExtract,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    UcharsClose,
    nullptr,
    nullptr,
    nullptr
};

const GuestUTextFuncs Utf8Funcs = {
    static_cast<std::int32_t>(sizeof(GuestUTextFuncs)),
    0,
    0,
    0,
    Utf8Clone,
    Utf8Length,
    Utf8Access,
    Utf8Extract,
    nullptr,
    nullptr,
    Utf8MapOffsetToNative,
    Utf8MapNativeIndexToUTF16,
    Utf8Close,
    nullptr,
    nullptr,
    nullptr
};

std::int64_t EnsureUcharsLength(GuestUText* g) {
    if (g->a >= 0) return g->a;
    const auto* s = static_cast<const char16_t*>(g->context);
    std::int64_t len = g->chunkNativeLimit;
    while (s[len] != 0) ++len;
    g->a = len;
    g->chunkNativeLimit = len;
    g->chunkLength = static_cast<std::int32_t>(len);
    g->nativeIndexingLimit = static_cast<std::int32_t>(len);
    g->providerProperties &= ~ProviderLengthIsExpensive;
    return len;
}

std::int64_t APS5_VABI UcharsLength(UText* ut) {
    return EnsureUcharsLength(AsGuest(ut));
}

std::int8_t APS5_VABI UcharsAccess(UText* ut, std::int64_t index, std::int8_t forward) {
    auto* g = AsGuest(ut);
    const std::int64_t len = EnsureUcharsLength(g);
    const auto* s = static_cast<const char16_t*>(g->context);
    std::int64_t pinned = PinToRange(index, len);
    if (pinned > 0 && pinned < len && IsTrailSurrogate(s[pinned]) && IsLeadSurrogate(s[pinned - 1])) {
        --pinned;
    }
    g->chunkContents = s;
    g->chunkNativeStart = 0;
    g->chunkNativeLimit = len;
    g->chunkLength = static_cast<std::int32_t>(len);
    g->nativeIndexingLimit = static_cast<std::int32_t>(len);
    g->chunkOffset = static_cast<std::int32_t>(pinned);
    return (forward ? (pinned < len) : (pinned > 0)) ? 1 : 0;
}

std::int32_t APS5_VABI UcharsExtract(UText* ut, std::int64_t start, std::int64_t limit, char16_t* dest, std::int32_t destCapacity, std::int32_t* status) {
    if (!status || *status > 0) return 0;
    if (destCapacity < 0 || (dest == nullptr && destCapacity > 0) || start > limit) {
        *status = Icu::IllegalArgument;
        return 0;
    }
    auto* g = AsGuest(ut);
    const std::int64_t len = EnsureUcharsLength(g);
    const auto* s = static_cast<const char16_t*>(g->context);
    const std::int64_t sPos = PinToRange(start, len);
    const std::int64_t lPos = PinToRange(limit, len);
    const std::int32_t count = static_cast<std::int32_t>(lPos - sPos);
    const std::int32_t toCopy = count < destCapacity ? count : destCapacity;
    if (toCopy > 0 && dest != nullptr) {
        std::memcpy(dest, s + sPos, static_cast<std::size_t>(toCopy) * sizeof(char16_t));
    }
    Icu::Terminate(dest, destCapacity, count, status);
    return count;
}

UText* APS5_VABI UcharsClone(UText* dest, const UText* src, std::int8_t deep, std::int32_t* status) {
    if (!status || *status > 0) return nullptr;
    const auto* s = AsGuest(src);
    UText* out = utext_setup(dest, 0, status);
    if (*status > 0 || !out) return out;
    auto* d = AsGuest(out);
    const auto* text = static_cast<const char16_t*>(s->context);
    std::int64_t len = s->a;
    if (deep) {
        if (len < 0) {
            len = 0;
            while (text[len] != 0) ++len;
        }
        auto* copy = static_cast<char16_t*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(len + 1) * sizeof(char16_t)));
        if (!copy) {
            *status = MemoryAllocationError;
            return out;
        }
        if (len > 0) std::memcpy(copy, text, static_cast<std::size_t>(len) * sizeof(char16_t));
        copy[len] = 0;
        d->context = copy;
        d->chunkContents = copy;
        d->providerProperties = ProviderStableChunks | ProviderOwnsText;
    } else {
        d->context = text;
        d->chunkContents = text;
        d->providerProperties = s->providerProperties & ~ProviderOwnsText;
    }
    d->pFuncs = &UcharsFuncs;
    d->a = len;
    d->chunkNativeStart = s->chunkNativeStart;
    d->chunkNativeLimit = deep ? len : s->chunkNativeLimit;
    d->chunkLength = deep ? static_cast<std::int32_t>(len) : s->chunkLength;
    d->nativeIndexingLimit = deep ? static_cast<std::int32_t>(len) : s->nativeIndexingLimit;
    d->chunkOffset = s->chunkOffset;
    return out;
}

void APS5_VABI UcharsClose(UText* ut) {
    auto* g = AsGuest(ut);
    if ((g->providerProperties & ProviderOwnsText) != 0 && g->context != nullptr) {
        IcuReleaseMemory_nid_no_patch(const_cast<void*>(g->context));
        g->context = nullptr;
        g->chunkContents = nullptr;
        g->providerProperties &= ~ProviderOwnsText;
    }
}

std::int64_t EnsureUtf8Length(GuestUText* g) {
    if (g->a >= 0) return g->a;
    const auto* s = static_cast<const std::uint8_t*>(g->context);
    std::int64_t len = 0;
    while (s[len] != 0) ++len;
    g->a = len;
    g->providerProperties &= ~ProviderLengthIsExpensive;
    return len;
}

std::int64_t AlignUtf8Boundary(const std::uint8_t* bytes, std::int64_t index, std::int64_t len) {
    if (index <= 0) return 0;
    if (index >= len) return len;
    std::int64_t p = index;
    int back = 0;
    while (p > 0 && IsUtf8Trail(bytes[p]) && back < 3) {
        --p;
        ++back;
    }
    std::int64_t probe = p;
    DecodeUtf8At(bytes, probe, len);
    if (probe > index) return p;
    return index;
}

void FillUtf8Chunk(GuestUText* g, std::int64_t startByte, std::int64_t totalLen) {
    auto* buf = static_cast<Utf8ChunkBuffer*>(g->pExtra);
    const auto* bytes = static_cast<const std::uint8_t*>(g->context);
    std::int64_t pos = startByte;
    std::int32_t u16 = 0;
    std::int32_t asciiPrefix = 0;
    bool pureAscii = true;

    while (pos < totalLen && u16 + 2 <= Utf8ChunkCapacity && (pos - startByte) < Utf8MaxChunkBytes) {
        const std::int64_t cpStart = pos;
        const std::int32_t cp = DecodeUtf8At(bytes, pos, totalLen);
        const std::int32_t relStart = static_cast<std::int32_t>(cpStart - startByte);
        const std::int32_t relEnd = static_cast<std::int32_t>(pos - startByte);

        if (cp < 0x80 && (relEnd - relStart) == 1) {
            if (pureAscii) ++asciiPrefix;
        } else {
            pureAscii = false;
        }

        const std::int32_t u16Start = u16;
        if (cp <= 0xffff) {
            buf->chunk[u16] = static_cast<char16_t>(cp);
            buf->nativeIndexMap[u16] = static_cast<std::uint8_t>(relStart);
            ++u16;
        } else {
            const std::uint32_t supp = static_cast<std::uint32_t>(cp - 0x10000);
            buf->chunk[u16] = static_cast<char16_t>(0xd800u + (supp >> 10));
            buf->nativeIndexMap[u16] = static_cast<std::uint8_t>(relStart);
            ++u16;
            buf->chunk[u16] = static_cast<char16_t>(0xdc00u + (supp & 0x3ffu));
            buf->nativeIndexMap[u16] = static_cast<std::uint8_t>(relStart);
            ++u16;
        }
        for (std::int32_t b = relStart; b < relEnd; ++b) {
            buf->utf16IndexMap[b] = static_cast<std::uint8_t>(u16Start);
        }
    }

    const std::int32_t relLimit = static_cast<std::int32_t>(pos - startByte);
    buf->nativeIndexMap[u16] = static_cast<std::uint8_t>(relLimit);
    buf->utf16IndexMap[relLimit] = static_cast<std::uint8_t>(u16);

    g->chunkNativeStart = startByte;
    g->chunkNativeLimit = pos;
    g->chunkLength = u16;
    g->chunkContents = buf->chunk;
    g->nativeIndexingLimit = asciiPrefix;
}

std::int64_t APS5_VABI Utf8Length(UText* ut) {
    return EnsureUtf8Length(AsGuest(ut));
}

std::int8_t APS5_VABI Utf8Access(UText* ut, std::int64_t index, std::int8_t forward) {
    auto* g = AsGuest(ut);
    const std::int64_t len = EnsureUtf8Length(g);
    const auto* bytes = static_cast<const std::uint8_t*>(g->context);

    if (len == 0) {
        FillUtf8Chunk(g, 0, 0);
        g->chunkOffset = 0;
        return 0;
    }

    if (forward) {
        if (index < 0) index = 0;
        if (index >= len) {
            if (g->chunkNativeLimit != len || g->chunkContents == nullptr) {
                std::int64_t start = len > 64 ? AlignUtf8Boundary(bytes, len - 64, len) : 0;
                FillUtf8Chunk(g, start, len);
                while (g->chunkNativeLimit < len) {
                    FillUtf8Chunk(g, g->chunkNativeLimit, len);
                }
            }
            g->chunkOffset = g->chunkLength;
            return 0;
        }
        const std::int64_t aligned = AlignUtf8Boundary(bytes, index, len);
        if (g->chunkContents == nullptr || aligned < g->chunkNativeStart || aligned >= g->chunkNativeLimit) {
            FillUtf8Chunk(g, aligned, len);
        }
        g->chunkOffset = Utf8MapNativeIndexToUTF16(ut, aligned);
        return 1;
    }

    if (index <= 0) {
        if (g->chunkNativeStart != 0 || g->chunkContents == nullptr) {
            FillUtf8Chunk(g, 0, len);
        }
        g->chunkOffset = 0;
        return 0;
    }
    if (index > len) index = len;
    const std::int64_t aligned = AlignUtf8Boundary(bytes, index, len);
    if (g->chunkContents == nullptr || aligned <= g->chunkNativeStart || aligned > g->chunkNativeLimit) {
        std::int64_t start = aligned > 64 ? AlignUtf8Boundary(bytes, aligned - 64, len) : 0;
        FillUtf8Chunk(g, start, len);
        while (g->chunkNativeLimit < aligned) {
            FillUtf8Chunk(g, g->chunkNativeLimit, len);
        }
    }
    g->chunkOffset = Utf8MapNativeIndexToUTF16(ut, aligned);
    return 1;
}

std::int32_t APS5_VABI Utf8Extract(UText* ut, std::int64_t start, std::int64_t limit, char16_t* dest, std::int32_t destCapacity, std::int32_t* status) {
    if (!status || *status > 0) return 0;
    if (destCapacity < 0 || (dest == nullptr && destCapacity > 0) || start > limit) {
        *status = Icu::IllegalArgument;
        return 0;
    }
    auto* g = AsGuest(ut);
    const std::int64_t len = EnsureUtf8Length(g);
    const auto* bytes = static_cast<const std::uint8_t*>(g->context);
    std::int64_t pos = AlignUtf8Boundary(bytes, PinToRange(start, len), len);
    const std::int64_t endPos = AlignUtf8Boundary(bytes, PinToRange(limit, len), len);

    std::int32_t total = 0;
    while (pos < endPos) {
        const std::int32_t cp = DecodeUtf8At(bytes, pos, endPos);
        if (cp <= 0xffff) {
            if (dest != nullptr && total < destCapacity) dest[total] = static_cast<char16_t>(cp);
            ++total;
        } else {
            const std::uint32_t supp = static_cast<std::uint32_t>(cp - 0x10000);
            if (dest != nullptr && total + 1 < destCapacity) {
                dest[total] = static_cast<char16_t>(0xd800u + (supp >> 10));
                dest[total + 1] = static_cast<char16_t>(0xdc00u + (supp & 0x3ffu));
            } else if (dest != nullptr && total < destCapacity) {
                dest[total] = static_cast<char16_t>(0xd800u + (supp >> 10));
            }
            total += 2;
        }
    }
    Icu::Terminate(dest, destCapacity, total, status);
    return total;
}

std::int64_t APS5_VABI Utf8MapOffsetToNative(const UText* ut) {
    const auto* g = AsGuest(ut);
    const auto* buf = static_cast<const Utf8ChunkBuffer*>(g->pExtra);
    const std::int32_t off = g->chunkOffset < 0 ? 0 : (g->chunkOffset > g->chunkLength ? g->chunkLength : g->chunkOffset);
    return g->chunkNativeStart + buf->nativeIndexMap[off];
}

std::int32_t APS5_VABI Utf8MapNativeIndexToUTF16(const UText* ut, std::int64_t nativeIndex) {
    const auto* g = AsGuest(ut);
    const auto* buf = static_cast<const Utf8ChunkBuffer*>(g->pExtra);
    if (nativeIndex <= g->chunkNativeStart) return 0;
    if (nativeIndex >= g->chunkNativeLimit) return g->chunkLength;
    return buf->utf16IndexMap[nativeIndex - g->chunkNativeStart];
}

UText* APS5_VABI Utf8Clone(UText* dest, const UText* src, std::int8_t deep, std::int32_t* status) {
    if (!status || *status > 0) return nullptr;
    const auto* s = AsGuest(src);
    UText* out = utext_setup(dest, static_cast<std::int32_t>(sizeof(Utf8ChunkBuffer)), status);
    if (*status > 0 || !out) return out;
    auto* d = AsGuest(out);
    const auto* text = static_cast<const char*>(s->context);
    std::int64_t len = s->a;
    if (deep) {
        if (len < 0) {
            len = 0;
            while (text[len] != 0) ++len;
        }
        auto* copy = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(len + 1)));
        if (!copy) {
            *status = MemoryAllocationError;
            return out;
        }
        if (len > 0) std::memcpy(copy, text, static_cast<std::size_t>(len));
        copy[len] = 0;
        d->context = copy;
        d->providerProperties = ProviderStableChunks | ProviderOwnsText;
    } else {
        d->context = text;
        d->providerProperties = s->providerProperties & ~ProviderOwnsText;
    }
    d->pFuncs = &Utf8Funcs;
    d->a = len;
    const std::int64_t nativePos = utext_getNativeIndex_nid_postfix(src);
    Utf8Access(out, nativePos, 1);
    return out;
}

void APS5_VABI Utf8Close(UText* ut) {
    auto* g = AsGuest(ut);
    if ((g->providerProperties & ProviderOwnsText) != 0 && g->context != nullptr) {
        IcuReleaseMemory_nid_no_patch(const_cast<void*>(g->context));
        g->context = nullptr;
        g->providerProperties &= ~ProviderOwnsText;
    }
}

std::int32_t ReadCodePointForward(GuestUText* g) {
    const char16_t c = g->chunkContents[g->chunkOffset++];
    if (IsLeadSurrogate(c) && g->chunkOffset < g->chunkLength) {
        const char16_t trail = g->chunkContents[g->chunkOffset];
        if (IsTrailSurrogate(trail)) {
            ++g->chunkOffset;
            return CombineSurrogates(c, trail);
        }
    }
    return static_cast<std::int32_t>(c);
}

std::int32_t ReadCodePointBackward(GuestUText* g) {
    const char16_t c = g->chunkContents[--g->chunkOffset];
    if (IsTrailSurrogate(c) && g->chunkOffset > 0) {
        const char16_t lead = g->chunkContents[g->chunkOffset - 1];
        if (IsLeadSurrogate(lead)) {
            --g->chunkOffset;
            return CombineSurrogates(lead, c);
        }
    }
    return static_cast<std::int32_t>(c);
}

}

extern "C" {

UText* APS5_VABI utext_close(UText* ut) {
    if (!ut) return nullptr;
    auto* g = AsGuest(ut);
    if (g->magic != UtextMagic || (g->flags & UtextOpen) == 0) return ut;
    if (g->pFuncs != nullptr && g->pFuncs->close != nullptr) {
        g->pFuncs->close(ut);
    }
    g->flags &= ~UtextOpen;
    if ((g->flags & UtextExtraHeapAllocated) != 0) {
        IcuReleaseMemory_nid_no_patch(g->pExtra);
        g->pExtra = nullptr;
        g->flags &= ~UtextExtraHeapAllocated;
        g->extraSize = 0;
    }
    g->pFuncs = nullptr;
    if ((g->flags & UtextHeapAllocated) != 0) {
        g->magic = 0;
        IcuReleaseMemory_nid_no_patch(ut);
        return nullptr;
    }
    return ut;
}

UText* APS5_VABI utext_setup(UText* ut, std::int32_t extraSpace, std::int32_t* status) {
    if (!status || *status > 0) return ut;
    if (extraSpace < 0) {
        *status = Icu::IllegalArgument;
        return ut;
    }

    if (ut == nullptr) {
        const std::size_t totalSize = sizeof(GuestUText) + static_cast<std::size_t>(extraSpace);
        auto* allocated = static_cast<GuestUText*>(uprv_malloc_nid_postfix(totalSize));
        if (!allocated) {
            *status = MemoryAllocationError;
            return nullptr;
        }
        std::memset(allocated, 0, totalSize);
        allocated->magic = UtextMagic;
        allocated->flags = UtextHeapAllocated | UtextOpen;
        allocated->sizeOfStruct = static_cast<std::int32_t>(sizeof(GuestUText));
        if (extraSpace > 0) {
            allocated->extraSize = extraSpace;
            allocated->pExtra = reinterpret_cast<std::uint8_t*>(allocated) + sizeof(GuestUText);
        }
        return reinterpret_cast<UText*>(allocated);
    }

    auto* g = AsGuest(ut);
    if (g->magic != UtextMagic) {
        *status = Icu::IllegalArgument;
        return ut;
    }

    if ((g->flags & UtextOpen) != 0 && g->pFuncs != nullptr && g->pFuncs->close != nullptr) {
        g->pFuncs->close(ut);
    }
    g->flags &= ~UtextOpen;

    if (extraSpace > g->extraSize) {
        if ((g->flags & UtextExtraHeapAllocated) != 0) {
            IcuReleaseMemory_nid_no_patch(g->pExtra);
            g->pExtra = nullptr;
            g->flags &= ~UtextExtraHeapAllocated;
            g->extraSize = 0;
        }
        void* extra = uprv_malloc_nid_postfix(static_cast<std::size_t>(extraSpace));
        if (!extra) {
            *status = MemoryAllocationError;
            return ut;
        }
        std::memset(extra, 0, static_cast<std::size_t>(extraSpace));
        g->pExtra = extra;
        g->extraSize = extraSpace;
        g->flags |= UtextExtraHeapAllocated;
    } else if (g->pExtra != nullptr && g->extraSize > 0) {
        std::memset(g->pExtra, 0, static_cast<std::size_t>(g->extraSize));
    }

    g->flags |= UtextOpen;
    g->providerProperties = 0;
    g->chunkNativeLimit = 0;
    g->nativeIndexingLimit = 0;
    g->chunkNativeStart = 0;
    g->chunkOffset = 0;
    g->chunkLength = 0;
    g->chunkContents = nullptr;
    g->pFuncs = nullptr;
    g->context = nullptr;
    g->p = nullptr;
    g->q = nullptr;
    g->r = nullptr;
    g->privP = nullptr;
    g->a = 0;
    g->b = 0;
    g->c = 0;
    g->privA = 0;
    g->privB = 0;
    g->privC = 0;
    return ut;
}

UText* APS5_VABI utext_openUChars(UText* ut, const char16_t* s, std::int64_t length, std::int32_t* status) {
    if (!status || *status > 0) return nullptr;
    if (s == nullptr && length == 0) {
        static constexpr char16_t empty[] = {0};
        s = empty;
    }
    if (s == nullptr || length < -1 || length > std::numeric_limits<std::int32_t>::max()) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    UText* out = utext_setup(ut, 0, status);
    if (*status > 0 || !out) return out;
    auto* g = AsGuest(out);
    g->pFuncs = &UcharsFuncs;
    g->context = s;
    g->chunkContents = s;
    g->providerProperties = ProviderStableChunks | (length < 0 ? ProviderLengthIsExpensive : 0);
    g->a = length;
    g->chunkNativeStart = 0;
    g->chunkNativeLimit = length >= 0 ? length : 0;
    g->chunkLength = length >= 0 ? static_cast<std::int32_t>(length) : 0;
    g->nativeIndexingLimit = length >= 0 ? static_cast<std::int32_t>(length) : 0;
    g->chunkOffset = 0;
    return out;
}

UText* APS5_VABI utext_openUTF8_nid_postfix(UText* ut, const char* s, std::int64_t length, std::int32_t* status) {
    if (!status || *status > 0) return nullptr;
    if (s == nullptr && length == 0) {
        static constexpr char empty[] = "";
        s = empty;
    }
    if (s == nullptr || length < -1 || length > std::numeric_limits<std::int32_t>::max()) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    UText* out = utext_setup(ut, static_cast<std::int32_t>(sizeof(Utf8ChunkBuffer)), status);
    if (*status > 0 || !out) return out;
    auto* g = AsGuest(out);
    g->pFuncs = &Utf8Funcs;
    g->context = s;
    g->providerProperties = ProviderStableChunks | (length < 0 ? ProviderLengthIsExpensive : 0);
    g->a = length;
    g->chunkNativeStart = 0;
    g->chunkNativeLimit = 0;
    g->chunkLength = 0;
    g->chunkOffset = 0;
    g->chunkContents = nullptr;
    g->nativeIndexingLimit = 0;
    return out;
}

UText* APS5_VABI utext_clone_nid_postfix(UText* dest, const UText* src, std::int8_t deep, std::int8_t readOnly, std::int32_t* status) {
    if (!status || *status > 0) return dest;
    if (!src || AsGuest(src)->magic != UtextMagic || !AsGuest(src)->pFuncs || !AsGuest(src)->pFuncs->clone) {
        *status = Icu::IllegalArgument;
        return dest;
    }
    UText* result = AsGuest(src)->pFuncs->clone(dest, src, deep, status);
    if (*status <= 0 && result && readOnly) {
        AsGuest(result)->providerProperties &= ~ProviderWritable;
    }
    return result;
}

std::int8_t APS5_VABI utext_equals_nid_postfix(const UText* a, const UText* b) {
    if (!a || !b) return 0;
    const auto* ga = AsGuest(a);
    const auto* gb = AsGuest(b);
    if (ga->magic != UtextMagic || gb->magic != UtextMagic) return 0;
    if (ga->pFuncs != gb->pFuncs) return 0;
    if (ga->context != gb->context) return 0;
    return utext_getNativeIndex_nid_postfix(a) == utext_getNativeIndex_nid_postfix(b) ? 1 : 0;
}

std::int64_t APS5_VABI utext_nativeLength_nid_postfix(UText* ut) {
    if (!ut) return 0;
    auto* g = AsGuest(ut);
    if (g->pFuncs && g->pFuncs->nativeLength) return g->pFuncs->nativeLength(ut);
    return 0;
}

std::int8_t APS5_VABI utext_isLengthExpensive_nid_postfix(const UText* ut) {
    if (!ut) return 0;
    return (AsGuest(ut)->providerProperties & ProviderLengthIsExpensive) != 0 ? 1 : 0;
}

std::int64_t APS5_VABI utext_getNativeIndex_nid_postfix(const UText* ut) {
    if (!ut) return 0;
    const auto* g = AsGuest(ut);
    if (g->chunkOffset <= g->nativeIndexingLimit) {
        return g->chunkNativeStart + g->chunkOffset;
    }
    if (g->pFuncs && g->pFuncs->mapOffsetToNative) {
        return g->pFuncs->mapOffsetToNative(ut);
    }
    return g->chunkNativeStart + g->chunkOffset;
}

void APS5_VABI utext_setNativeIndex_nid_postfix(UText* ut, std::int64_t nativeIndex) {
    if (!ut) return;
    auto* g = AsGuest(ut);
    if (nativeIndex < 0) nativeIndex = 0;
    const std::int64_t delta = nativeIndex - g->chunkNativeStart;
    if (g->chunkContents != nullptr && delta >= 0 && delta < g->nativeIndexingLimit) {
        g->chunkOffset = static_cast<std::int32_t>(delta);
        if (g->chunkOffset > 0 && IsTrailSurrogate(g->chunkContents[g->chunkOffset]) && IsLeadSurrogate(g->chunkContents[g->chunkOffset - 1])) {
            --g->chunkOffset;
        }
        return;
    }
    if (g->pFuncs && g->pFuncs->access) {
        g->pFuncs->access(ut, nativeIndex, 1);
    }
}

std::int32_t APS5_VABI utext_current32_nid_postfix(UText* ut) {
    if (!ut) return Sentinel;
    auto* g = AsGuest(ut);
    if (g->chunkContents == nullptr || g->chunkOffset >= g->chunkLength) {
        if (!g->pFuncs || !g->pFuncs->access) return Sentinel;
        if (!g->pFuncs->access(ut, g->chunkNativeLimit, 1)) return Sentinel;
    }
    if (g->chunkOffset >= g->chunkLength || g->chunkContents == nullptr) return Sentinel;
    const char16_t c = g->chunkContents[g->chunkOffset];
    if (IsLeadSurrogate(c) && g->chunkOffset + 1 < g->chunkLength) {
        const char16_t trail = g->chunkContents[g->chunkOffset + 1];
        if (IsTrailSurrogate(trail)) return CombineSurrogates(c, trail);
    }
    return static_cast<std::int32_t>(c);
}

std::int32_t APS5_VABI utext_next32_nid_postfix(UText* ut) {
    if (!ut) return Sentinel;
    auto* g = AsGuest(ut);
    if (g->chunkContents == nullptr || g->chunkOffset >= g->chunkLength) {
        if (!g->pFuncs || !g->pFuncs->access) return Sentinel;
        if (!g->pFuncs->access(ut, g->chunkNativeLimit, 1)) return Sentinel;
    }
    if (g->chunkOffset >= g->chunkLength || g->chunkContents == nullptr) return Sentinel;
    return ReadCodePointForward(g);
}

std::int32_t APS5_VABI utext_previous32_nid_postfix(UText* ut) {
    if (!ut) return Sentinel;
    auto* g = AsGuest(ut);
    if (g->chunkContents == nullptr || g->chunkOffset <= 0) {
        if (!g->pFuncs || !g->pFuncs->access) return Sentinel;
        if (!g->pFuncs->access(ut, g->chunkNativeStart, 0)) return Sentinel;
    }
    if (g->chunkOffset <= 0 || g->chunkContents == nullptr) return Sentinel;
    return ReadCodePointBackward(g);
}

std::int32_t APS5_VABI utext_char32At_nid_postfix(UText* ut, std::int64_t nativeIndex) {
    if (!ut || nativeIndex < 0) return Sentinel;
    utext_setNativeIndex_nid_postfix(ut, nativeIndex);
    return utext_current32_nid_postfix(ut);
}

std::int32_t APS5_VABI utext_next32From_nid_postfix(UText* ut, std::int64_t nativeIndex) {
    if (!ut) return Sentinel;
    utext_setNativeIndex_nid_postfix(ut, nativeIndex);
    return utext_next32_nid_postfix(ut);
}

std::int32_t APS5_VABI utext_previous32From_nid_postfix(UText* ut, std::int64_t nativeIndex) {
    if (!ut) return Sentinel;
    auto* g = AsGuest(ut);
    if (nativeIndex <= 0) {
        utext_setNativeIndex_nid_postfix(ut, 0);
        return Sentinel;
    }
    if (g->pFuncs && g->pFuncs->access) {
        if (!g->pFuncs->access(ut, nativeIndex, 0)) return Sentinel;
    } else {
        utext_setNativeIndex_nid_postfix(ut, nativeIndex);
    }
    if (g->chunkOffset <= 0 || g->chunkContents == nullptr) return Sentinel;
    return ReadCodePointBackward(g);
}

std::int8_t APS5_VABI utext_moveIndex32_nid_postfix(UText* ut, std::int32_t delta) {
    if (!ut) return 0;
    if (delta > 0) {
        for (std::int32_t i = 0; i < delta; ++i) {
            if (utext_next32_nid_postfix(ut) == Sentinel) return 0;
        }
    } else if (delta < 0) {
        for (std::int32_t i = 0; i < -delta; ++i) {
            if (utext_previous32_nid_postfix(ut) == Sentinel) return 0;
        }
    }
    return 1;
}

std::int64_t APS5_VABI utext_getPreviousNativeIndex_nid_postfix(UText* ut) {
    if (!ut) return 0;
    const std::int32_t prev = utext_previous32_nid_postfix(ut);
    const std::int64_t idx = utext_getNativeIndex_nid_postfix(ut);
    if (prev != Sentinel) {
        utext_next32_nid_postfix(ut);
    }
    return idx;
}

std::int32_t APS5_VABI utext_extract_nid_postfix(UText* ut, std::int64_t nativeStart, std::int64_t nativeLimit, char16_t* dest, std::int32_t destCapacity, std::int32_t* status) {
    if (!status || *status > 0) return 0;
    if (!ut || !AsGuest(ut)->pFuncs || !AsGuest(ut)->pFuncs->extract) {
        *status = Icu::IllegalArgument;
        return 0;
    }
    return AsGuest(ut)->pFuncs->extract(ut, nativeStart, nativeLimit, dest, destCapacity, status);
}

std::int8_t APS5_VABI utext_isWritable_nid_postfix(const UText* ut) {
    if (!ut) return 0;
    return (AsGuest(ut)->providerProperties & ProviderWritable) != 0 ? 1 : 0;
}

std::int8_t APS5_VABI utext_hasMetaData_nid_postfix(const UText* ut) {
    if (!ut) return 0;
    return (AsGuest(ut)->providerProperties & ProviderHasMetaData) != 0 ? 1 : 0;
}

std::int32_t APS5_VABI utext_replace_nid_postfix(UText* ut, std::int64_t nativeStart, std::int64_t nativeLimit, const char16_t* replacementText, std::int32_t replacementLength, std::int32_t* status) {
    if (!status || *status > 0) return 0;
    if (!ut) {
        *status = Icu::IllegalArgument;
        return 0;
    }
    auto* g = AsGuest(ut);
    if ((g->providerProperties & ProviderWritable) == 0) {
        *status = NoWritePermission;
        return 0;
    }
    if (!g->pFuncs || !g->pFuncs->replace) {
        *status = Icu::UnsupportedError;
        return 0;
    }
    return g->pFuncs->replace(ut, nativeStart, nativeLimit, replacementText, replacementLength, status);
}

void APS5_VABI utext_copy_nid_postfix(UText* ut, std::int64_t nativeStart, std::int64_t nativeLimit, std::int64_t destIndex, std::int8_t move, std::int32_t* status) {
    if (!status || *status > 0) return;
    if (!ut) {
        *status = Icu::IllegalArgument;
        return;
    }
    auto* g = AsGuest(ut);
    if ((g->providerProperties & ProviderWritable) == 0) {
        *status = NoWritePermission;
        return;
    }
    if (!g->pFuncs || !g->pFuncs->copy) {
        *status = Icu::UnsupportedError;
        return;
    }
    if (nativeStart > nativeLimit || (destIndex > nativeStart && destIndex < nativeLimit)) {
        *status = IndexOutOfBoundsError;
        return;
    }
    g->pFuncs->copy(ut, nativeStart, nativeLimit, destIndex, move, status);
}

void APS5_VABI utext_freeze_nid_postfix(UText* ut) {
    if (!ut) return;
    AsGuest(ut)->providerProperties &= ~ProviderWritable;
}

}
