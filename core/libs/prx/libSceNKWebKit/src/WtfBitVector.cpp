#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WtfBitVector.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfObjectDumpExports.hpp"
#include "prx/libSceNKWebKit/src/WtfPrintStream.hpp"

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <vector>

namespace {

using WTF::BitVector;
using OutOfLineBits = WTF::BitVector::OutOfLineBits;

constexpr std::size_t BitsInPointer = sizeof(void*) * 8;
constexpr std::size_t MaxInlineBits = BitsInPointer - 1;
constexpr std::uintptr_t InlineFlag = std::uintptr_t{1} << MaxInlineBits;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

void CopyGuestInBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(destination, source, size))
        GuestFault_nid_no_patch(caller);
}

void CopyGuestOutBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, source, size))
        GuestFault_nid_no_patch(caller);
}

const BitVector* RequireVector(const BitVector* vector) {
    if (!vector) throw std::invalid_argument("null WTF::BitVector");
    return vector;
}

BitVector* RequireVector(BitVector* vector) {
    if (!vector) throw std::invalid_argument("null WTF::BitVector");
    return vector;
}

bool IsInline(std::uintptr_t bitsOrPointer) {
    return bitsOrPointer >> MaxInlineBits;
}

bool IsEmptyOrDeletedValue(std::uintptr_t bitsOrPointer) {
    return bitsOrPointer <= 1;
}

std::uintptr_t MakeInlineBits(std::uintptr_t bits) {
    return bits | InlineFlag;
}

std::uintptr_t CleanseInlineBits(std::uintptr_t bits) {
    return bits & ~InlineFlag;
}

OutOfLineBits* OutOfLine(std::uintptr_t bitsOrPointer) {
    return reinterpret_cast<OutOfLineBits*>(bitsOrPointer << 1);
}

OutOfLineBits* RequireOutOfLine(const BitVector* vector, const char* caller) {
    const std::uintptr_t raw = ReadGuest(&RequireVector(vector)->bitsOrPointer, caller);
    if (IsInline(raw) || IsEmptyOrDeletedValue(raw))
        throw std::invalid_argument("WTF::BitVector slow path requires out-of-line bits");
    return OutOfLine(raw);
}

std::uintptr_t PointerBits(OutOfLineBits* bits) {
    return reinterpret_cast<std::uintptr_t>(bits) >> 1;
}

std::uintptr_t* Words(OutOfLineBits* bits) {
    return reinterpret_cast<std::uintptr_t*>(bits + 1);
}

std::size_t NumWords(std::size_t numBits) {
    return (numBits + BitsInPointer - 1) / BitsInPointer;
}

std::vector<std::uintptr_t> LoadWords(OutOfLineBits* bits, const char* caller) {
    const std::size_t numBits = ReadGuest(&bits->numBits, caller);
    const std::size_t count = NumWords(numBits);
    std::vector<std::uintptr_t> words(count);
    if (count) CopyGuestInBytes(words.data(), Words(bits), count * sizeof(std::uintptr_t), caller);
    return words;
}

std::size_t Size(std::uintptr_t raw, const char* caller) {
    if (IsInline(raw)) return MaxInlineBits;
    return ReadGuest(&OutOfLine(raw)->numBits, caller);
}

bool Get(std::uintptr_t raw, std::size_t bit, const char* caller) {
    if (bit >= Size(raw, caller)) return false;
    if (IsInline(raw)) return raw & (std::uintptr_t{1} << bit);
    const std::uintptr_t word = ReadGuest(&Words(OutOfLine(raw))[bit / BitsInPointer], caller);
    return word & (std::uintptr_t{1} << (bit % BitsInPointer));
}

OutOfLineBits* Create(std::size_t numBits, const char* caller) {
    if (numBits > std::numeric_limits<std::size_t>::max() - (BitsInPointer - 1))
        throw std::length_error("WTF::BitVector size overflows");
    numBits = (numBits + BitsInPointer - 1) & ~(BitsInPointer - 1);
    std::size_t size = sizeof(OutOfLineBits) + sizeof(std::uintptr_t) * (numBits / BitsInPointer);
    auto* const bits = static_cast<OutOfLineBits*>(_ZN3WTF10fastMallocEm(size));
    if (!bits) GuestFault_nid_no_patch(caller);
    WriteGuest(&bits->numBits, numBits, caller);
    return bits;
}

void Destroy(OutOfLineBits* bits) {
    _ZN3WTF8fastFreeEPv(bits);
}

void ResizeOutOfLine(BitVector* vector, std::uintptr_t raw, std::size_t numBits, const char* caller) {
    OutOfLineBits* newBits = Create(numBits, caller);
    const std::size_t newNumWords = NumWords(ReadGuest(&newBits->numBits, caller));
    std::vector<std::uintptr_t> buffer(newNumWords, 0);
    if (IsInline(raw)) {
        if (newNumWords) buffer[0] = CleanseInlineBits(raw);
    } else {
        OutOfLineBits* oldBits = OutOfLine(raw);
        const std::size_t oldNumBits = ReadGuest(&oldBits->numBits, caller);
        const std::size_t oldNumWords = NumWords(oldNumBits);
        const std::size_t copyWords = std::min(oldNumWords, newNumWords);
        if (copyWords) CopyGuestInBytes(buffer.data(), Words(oldBits), copyWords * sizeof(std::uintptr_t), caller);
        Destroy(oldBits);
    }
    if (newNumWords) CopyGuestOutBytes(Words(newBits), buffer.data(), newNumWords * sizeof(std::uintptr_t), caller);
    const std::uintptr_t next = PointerBits(newBits);
    WriteGuest(&vector->bitsOrPointer, next, caller);
}

}  // namespace

extern "C" {

OutOfLineBits* APS5_VABI _ZN3WTF9BitVector13OutOfLineBits6createEm(std::size_t numBits) {
    return Create(numBits, __func__);
}

void APS5_VABI _ZN3WTF9BitVector6resizeEm(BitVector* self, std::size_t numBits) {
    BitVector* const vector = RequireVector(self);
    const std::uintptr_t raw = ReadGuest(&vector->bitsOrPointer, __func__);
    if (numBits <= MaxInlineBits) {
        if (IsInline(raw)) return;
        OutOfLineBits* bits = OutOfLine(raw);
        const std::uintptr_t firstWord = ReadGuest(Words(bits), __func__);
        const std::uintptr_t next = MakeInlineBits(firstWord);
        WriteGuest(&vector->bitsOrPointer, next, __func__);
        Destroy(bits);
        return;
    }
    ResizeOutOfLine(vector, raw, numBits, __func__);
}

void APS5_VABI _ZN3WTF9BitVector7setSlowERKS0_(BitVector* self, const BitVector* other) {
    BitVector* const vector = RequireVector(self);
    const std::uintptr_t currentRaw = ReadGuest(&vector->bitsOrPointer, __func__);
    const std::uintptr_t sourceRaw = ReadGuest(&RequireVector(other)->bitsOrPointer, __func__);
    std::uintptr_t newBitsOrPointer;
    if (IsInline(sourceRaw) || IsEmptyOrDeletedValue(sourceRaw)) {
        newBitsOrPointer = sourceRaw;
    } else {
        OutOfLineBits* sourceBits = OutOfLine(sourceRaw);
        const std::size_t sourceNumBits = ReadGuest(&sourceBits->numBits, __func__);
        OutOfLineBits* newBits = Create(sourceNumBits, __func__);
        const std::size_t byteCount = (sourceNumBits + 7) / 8;
        std::vector<std::byte> copy(byteCount);
        CopyGuestInBytes(copy.data(), Words(sourceBits), byteCount, __func__);
        CopyGuestOutBytes(Words(newBits), copy.data(), byteCount, __func__);
        newBitsOrPointer = PointerBits(newBits);
    }
    if (!IsInline(currentRaw) && !IsEmptyOrDeletedValue(currentRaw)) Destroy(OutOfLine(currentRaw));
    WriteGuest(&vector->bitsOrPointer, newBitsOrPointer, __func__);
}

void APS5_VABI _ZN3WTF9BitVector8clearAllEv(BitVector* self) {
    BitVector* const vector = RequireVector(self);
    const std::uintptr_t raw = ReadGuest(&vector->bitsOrPointer, __func__);
    if (IsInline(raw)) {
        const std::uintptr_t next = MakeInlineBits(0);
        WriteGuest(&vector->bitsOrPointer, next, __func__);
        return;
    }
    OutOfLineBits* bits = OutOfLine(raw);
    const std::size_t byteCount = (ReadGuest(&bits->numBits, __func__) + 7) / 8;
    std::vector<std::byte> zeros(byteCount, std::byte{0});
    CopyGuestOutBytes(Words(bits), zeros.data(), byteCount, __func__);
}

void APS5_VABI _ZN3WTF9BitVector9mergeSlowERKS0_(BitVector* self, const BitVector* other) {
    BitVector* const vector = RequireVector(self);
    std::uintptr_t raw = ReadGuest(&vector->bitsOrPointer, __func__);
    const std::uintptr_t sourceRaw = ReadGuest(&RequireVector(other)->bitsOrPointer, __func__);
    if (IsInline(sourceRaw)) {
        if (IsInline(raw)) {
            const std::uintptr_t next = raw | CleanseInlineBits(sourceRaw);
            WriteGuest(&vector->bitsOrPointer, next, __func__);
        } else {
            OutOfLineBits* bits = OutOfLine(raw);
            const std::uintptr_t next = ReadGuest(Words(bits), __func__) | CleanseInlineBits(sourceRaw);
            WriteGuest(Words(bits), next, __func__);
        }
        return;
    }
    const std::size_t sourceSize = Size(sourceRaw, __func__);
    if (sourceSize > Size(raw, __func__)) {
        ResizeOutOfLine(vector, raw, sourceSize, __func__);
        raw = ReadGuest(&vector->bitsOrPointer, __func__);
    }
    OutOfLineBits* bits = OutOfLine(raw);
    const auto sourceWords = LoadWords(OutOfLine(sourceRaw), __func__);
    auto targetWords = LoadWords(bits, __func__);
    for (std::size_t i = std::min(targetWords.size(), sourceWords.size()); i--;) targetWords[i] |= sourceWords[i];
    if (!targetWords.empty()) CopyGuestOutBytes(Words(bits), targetWords.data(), targetWords.size() * sizeof(std::uintptr_t), __func__);
}

void APS5_VABI _ZN3WTF9BitVector11excludeSlowERKS0_(BitVector* self, const BitVector* other) {
    BitVector* const vector = RequireVector(self);
    const std::uintptr_t raw = ReadGuest(&vector->bitsOrPointer, __func__);
    const std::uintptr_t sourceRaw = ReadGuest(&RequireVector(other)->bitsOrPointer, __func__);
    if (IsInline(sourceRaw)) {
        const std::uintptr_t mask = ~CleanseInlineBits(sourceRaw);
        if (IsInline(raw)) {
            const std::uintptr_t next = raw & mask;
            WriteGuest(&vector->bitsOrPointer, next, __func__);
        } else {
            OutOfLineBits* bits = OutOfLine(raw);
            const std::uintptr_t next = ReadGuest(Words(bits), __func__) & mask;
            WriteGuest(Words(bits), next, __func__);
        }
        return;
    }
    const auto sourceWords = LoadWords(OutOfLine(sourceRaw), __func__);
    if (IsInline(raw)) {
        const std::uintptr_t first = sourceWords.empty() ? 0 : sourceWords[0];
        const std::uintptr_t next = (raw & ~first) | InlineFlag;
        WriteGuest(&vector->bitsOrPointer, next, __func__);
        return;
    }
    OutOfLineBits* bits = OutOfLine(raw);
    auto targetWords = LoadWords(bits, __func__);
    for (std::size_t i = std::min(targetWords.size(), sourceWords.size()); i--;) targetWords[i] &= ~sourceWords[i];
    if (!targetWords.empty()) CopyGuestOutBytes(Words(bits), targetWords.data(), targetWords.size() * sizeof(std::uintptr_t), __func__);
}

bool APS5_VABI _ZNK3WTF9BitVector11isEmptySlowEv(const BitVector* self) {
    const auto words = LoadWords(RequireOutOfLine(self, __func__), __func__);
    for (std::uintptr_t word : words) {
        if (word) return false;
    }
    return true;
}

std::size_t APS5_VABI _ZNK3WTF9BitVector12bitCountSlowEv(const BitVector* self) {
    const auto words = LoadWords(RequireOutOfLine(self, __func__), __func__);
    std::size_t result = 0;
    for (std::uintptr_t word : words) result += std::popcount(word);
    return result;
}

std::uintptr_t APS5_VABI _ZNK3WTF9BitVector12hashSlowCaseEv(const BitVector* self) {
    const auto words = LoadWords(RequireOutOfLine(self, __func__), __func__);
    std::uintptr_t result = 0;
    for (std::uintptr_t word : words) result ^= word;
    return result;
}

bool APS5_VABI _ZNK3WTF9BitVector14equalsSlowCaseERKS0_(const BitVector* self, const BitVector* other) {
    const std::uintptr_t raw = ReadGuest(&RequireVector(self)->bitsOrPointer, __func__);
    const std::uintptr_t sourceRaw = ReadGuest(&RequireVector(other)->bitsOrPointer, __func__);
    if (IsInline(raw) != IsInline(sourceRaw)) {
        for (std::size_t i = std::max(Size(raw, __func__), Size(sourceRaw, __func__)); i--;) {
            if (Get(raw, i, __func__) != Get(sourceRaw, i, __func__)) return false;
        }
        return true;
    }
    if (IsInline(raw)) return raw == sourceRaw;
    const auto words = LoadWords(OutOfLine(raw), __func__);
    const auto sourceWords = LoadWords(OutOfLine(sourceRaw), __func__);
    const auto& longer = words.size() < sourceWords.size() ? sourceWords : words;
    const std::size_t minWords = std::min(words.size(), sourceWords.size());
    for (std::size_t i = minWords; i < longer.size(); ++i) {
        if (longer[i]) return false;
    }
    for (std::size_t i = minWords; i--;) {
        if (words[i] != sourceWords[i]) return false;
    }
    return true;
}

void APS5_VABI _ZNK3WTF9BitVector4dumpERNS_11PrintStreamE(const BitVector* self, NKWebKit::WtfDumpAbi::PrintStream* out) {
    const std::uintptr_t raw = ReadGuest(&RequireVector(self)->bitsOrPointer, __func__);
    if (!out) throw std::invalid_argument("null WTF::PrintStream");
    if (IsEmptyOrDeletedValue(raw)) GuestFault_nid_no_patch(__func__);
    const std::size_t size = Size(raw, __func__);
    for (std::size_t bit = 0; bit < size; ++bit) NKWebKit::WtfDumpAbi::Print(*out, Get(raw, bit, __func__) ? "1" : "-");
}

}
