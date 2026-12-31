// Derived from icu4c/source/common/utext.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2): the UText
// framework, the UChar string provider and the accessors below.
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utext.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//
//   Copyright (C) 2005-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/UTextAccess.hpp"
#include "prx/libSceIcu/UTextUtf8.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/BreakText.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libSceIcu/TerminateBuffer.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/utf16.h"
#include <cerrno>
#include <string>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

#undef utext_close

UText* SetupUText(UText* text, std::int32_t extraSpace, std::int32_t* status, const char* caller);

static_assert(sizeof(UText) == 144);
static_assert(offsetof(UText, magic) == 0);
static_assert(offsetof(UText, flags) == 4);
static_assert(offsetof(UText, extraSize) == 24);
static_assert(offsetof(UText, chunkNativeStart) == 32);
static_assert(offsetof(UText, chunkContents) == 48);
static_assert(offsetof(UText, pFuncs) == 56);
static_assert(offsetof(UText, pExtra) == 64);
static_assert(offsetof(UText, context) == 72);
static_assert(offsetof(UText, a) == 112);
static_assert(offsetof(UTextFuncs, clone) == 16);
static_assert(offsetof(UTextFuncs, nativeLength) == 24);
static_assert(offsetof(UTextFuncs, access) == 32);
static_assert(offsetof(UTextFuncs, extract) == 40);
static_assert(offsetof(UTextFuncs, replace) == 48);
static_assert(offsetof(UTextFuncs, copy) == 56);
static_assert(offsetof(UTextFuncs, mapOffsetToNative) == 64);
static_assert(offsetof(UTextFuncs, mapNativeIndexToUTF16) == 72);
static_assert(offsetof(UTextFuncs, close) == 80);

namespace {

constexpr std::uint32_t Magic = 0x345ad82c;
constexpr std::int32_t HeapAllocated = 1;
constexpr std::int32_t ExtraHeapAllocated = 2;
constexpr std::int32_t Open = 4;
constexpr std::int32_t ProviderLengthIsExpensive = 1 << 1;
constexpr std::int32_t ProviderStableChunks = 1 << 2;
constexpr std::int32_t ProviderWritable = 1 << 3;
constexpr std::int32_t ProviderHasMetaData = 1 << 4;
constexpr std::int32_t ProviderOwnsText = 1 << 5;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t NoWritePermission = 30;
constexpr std::int32_t Sentinel = -1;
constexpr char16_t EmptyText[] = {0};

struct ExtendedText {
    UText text;
    std::max_align_t extension;
};

std::int32_t LoadStatus(const std::int32_t* status, const char* caller) {
    std::int32_t incoming = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&incoming, status, sizeof(incoming));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(caller);
    return incoming;
}

bool Failed(const std::int32_t* status, const char* caller) {
    return status == nullptr || LoadStatus(status, caller) > 0;
}

void StoreStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(status, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(caller);
}

UText* OpenUChars(UText* text, const char16_t* source, std::int64_t length, std::int32_t* status, const char* caller);

std::int32_t TerminateUChars(char16_t* destination, std::int32_t capacity, std::int32_t length, std::int32_t* status,
                             const char* caller) {
    if (status == nullptr) return u_terminateUChars_nid_postfix(destination, capacity, length, nullptr);
    const std::int32_t incoming = LoadStatus(status, caller);
    std::int32_t local = incoming;
    const std::int32_t result = u_terminateUChars_nid_postfix(destination, capacity, length, &local);
    if (local != incoming) StoreStatus(status, local, caller);
    return result;
}

bool Valid(const UText* text) {
    return text != nullptr && text->magic == Magic;
}

UText* AllocateText(std::size_t bytes) {
    return static_cast<UText*>(uprv_malloc_nid_postfix(bytes));
}

void ReleaseText(void* memory) {
    IcuReleaseMemory_nid_no_patch(memory);
}

std::int32_t Pin(std::int64_t& index, std::int64_t limit) {
    if (index < 0) {
        index = 0;
    } else if (index > limit) {
        index = limit;
    }
    return static_cast<std::int32_t>(index);
}

void AdjustPointer(UText* destination, const void** pointer, const UText* source) {
    auto* target = reinterpret_cast<char*>(const_cast<void*>(*pointer));
    auto* destinationBase = reinterpret_cast<char*>(destination);
    auto* sourceBase = reinterpret_cast<const char*>(source);
    if (target >= reinterpret_cast<const char*>(source->pExtra) &&
        target < reinterpret_cast<const char*>(source->pExtra) + source->extraSize) {
        *pointer = reinterpret_cast<char*>(destination->pExtra) +
            (target - reinterpret_cast<const char*>(source->pExtra));
    } else if (target >= sourceBase && target < sourceBase + source->sizeOfStruct) {
        *pointer = destinationBase + (target - sourceBase);
    }
}

UText* ShallowClone(UText* destination, const UText* source, std::int32_t* status, const char* caller) {
    if (Failed(status, caller)) return nullptr;
    const std::int32_t extraSize = source->extraSize;
    destination = SetupUText(destination, extraSize, status, caller);
    if (Failed(status, caller)) return destination;
    void* destinationExtra = destination->pExtra;
    const std::int32_t flags = destination->flags;
    std::int32_t copySize = source->sizeOfStruct;
    if (copySize > destination->sizeOfStruct) copySize = destination->sizeOfStruct;
    std::memcpy(destination, source, static_cast<std::size_t>(copySize));
    destination->pExtra = static_cast<UText*>(destinationExtra);
    destination->flags = flags;
    if (extraSize > 0 && source->pExtra != nullptr) {
        std::memcpy(destination->pExtra, source->pExtra, static_cast<std::size_t>(extraSize));
    }
    AdjustPointer(destination, &destination->context, source);
    AdjustPointer(destination, &destination->p, source);
    AdjustPointer(destination, &destination->q, source);
    AdjustPointer(destination, &destination->r, source);
    AdjustPointer(destination, reinterpret_cast<const void**>(&destination->chunkContents), source);
    destination->providerProperties &= ~ProviderOwnsText;
    return destination;
}

struct IteratorPrefix {
    const void* const* table;
    std::int32_t length;
    std::int32_t position;
    std::int32_t start;
    std::int32_t end;
};

static_assert(sizeof(IteratorPrefix) == 24);

IteratorPrefix ReadIterator(const void* iterator) {
    IteratorPrefix prefix{};
    if (!GuestCopyIn_nid_no_patch(&prefix, iterator, sizeof(prefix)) || !prefix.table) APS5_INVALID_ARG_EX;
    return prefix;
}

template <class Function>
Function IteratorMember(const IteratorPrefix& iterator, std::size_t slot) {
    Function member = nullptr;
    if (!GuestCopyIn_nid_no_patch(&member, iterator.table + slot, sizeof(member)) || !member) APS5_INVALID_ARG_EX;
    return member;
}

void ReleaseIterator(const void* iterator) {
    using Destroy = void (APS5_VABI*)(void*);
    if (iterator) IteratorMember<Destroy>(ReadIterator(iterator), 1)(const_cast<void*>(iterator));
}

void APS5_VABI IteratorClose(UText* text) {
    const auto* owned = text->r;
    text->r = nullptr;
    ReleaseIterator(owned);
}

std::int64_t APS5_VABI IteratorLength(UText* text) {
    return text->a;
}

constexpr std::int32_t IteratorChunk = 16;

std::int8_t APS5_VABI IteratorAccess(UText* text, std::int64_t index, std::int8_t forward) {
    using Seek = char16_t (APS5_VABI*)(void*, std::int32_t);
    using Next = char16_t (APS5_VABI*)(void*);
    std::int64_t clipped = static_cast<std::int32_t>(index);
    const auto position = Pin(clipped, text->a);
    const auto required = position > 0 && (!forward || position == text->a) ? position - 1 : position;
    const auto start = required - required % IteratorChunk;
    if (text->chunkNativeStart != start) {
        auto* iterator = const_cast<void*>(text->context);
        const auto prefix = ReadIterator(iterator);
        const auto seek = IteratorMember<Seek>(prefix, 15);
        const auto next = IteratorMember<Next>(prefix, 5);
        auto* buffer = reinterpret_cast<char16_t*>(text->pExtra);
        if (buffer == text->chunkContents) buffer += IteratorChunk;
        seek(iterator, start);
        const auto remaining = text->a - start;
        for (std::int32_t i = 0; i < IteratorChunk; ++i) {
            buffer[i] = next(iterator);
            if (i > remaining) break;
        }
        text->chunkContents = buffer;
        text->chunkLength = static_cast<std::int32_t>(remaining < IteratorChunk ? remaining : IteratorChunk);
        text->chunkNativeStart = start;
        text->chunkNativeLimit = text->chunkNativeStart + text->chunkLength;
        text->nativeIndexingLimit = text->chunkLength;
    }
    text->chunkOffset = position - start;
    return forward ? text->chunkOffset < text->chunkLength : text->chunkOffset > 0;
}

std::int32_t APS5_VABI IteratorExtract(UText* text, std::int64_t start, std::int64_t limit, char16_t* out,
                                      std::int32_t capacity, std::int32_t* status) {
    if (Failed(status, "utext_extract_nid_postfix")) return 0;
    if (capacity < 0 || (!out && capacity) || start > limit) {
        StoreStatus(status, Icu::IllegalArgument, "utext_extract_nid_postfix");
        return 0;
    }
    using Seek = std::int32_t (APS5_VABI*)(void*, std::int32_t);
    using Next = std::int32_t (APS5_VABI*)(void*);
    auto* iterator = const_cast<void*>(text->context);
    const auto prefix = ReadIterator(iterator);
    const auto end = Pin(limit, text->a);
    IteratorMember<Seek>(prefix, 16)(iterator, Pin(start, text->a));
    std::int64_t pos = ReadIterator(iterator).position;
    if (pos < 0 || pos > text->a) APS5_INVALID_ARG_EX;
    const auto next = IteratorMember<Next>(prefix, 6);
    auto copied = pos;
    std::u16string prefixUnits;
    std::int32_t needed = 0;
    while (pos < end) {
        const auto cp = next(iterator);
        if (static_cast<std::uint32_t>(cp) > 0x10ffffu) APS5_INVALID_ARG_EX;
        const auto size = U16_LENGTH(cp);
        if (size > text->a - pos) APS5_INVALID_ARG_EX;
        pos += size;
        if (size > capacity - needed) {
            needed += size;
            StoreStatus(status, Icu::BufferOverflow, "utext_extract_nid_postfix");
            continue;
        }
        char16_t units[2];
        std::int32_t count = 0;
        U16_APPEND_UNSAFE(units, count, cp);
        prefixUnits.append(units, count);
        needed += count;
        copied = pos;
    }
    IteratorAccess(text, copied, true);
    if (!prefixUnits.empty() && !GuestCopyOut_nid_no_patch(out, prefixUnits.data(), prefixUnits.size() * sizeof(*out))) {
        APS5_INVALID_ARG_EX;
    }
    TerminateUChars(out, capacity, needed, status, "utext_extract_nid_postfix");
    return needed;
}

UText* APS5_VABI IteratorClone(UText* destination, const UText* source, std::int8_t deep, std::int32_t* status) {
    if (Failed(status, "utext_clone_nid_postfix")) return nullptr;
    if (deep) {
        StoreStatus(status, Icu::UnsupportedError, "utext_clone_nid_postfix");
        return nullptr;
    }
    if (destination) {
        if (!GuestWritable_nid_no_patch(destination, sizeof(*destination))) APS5_INVALID_ARG_EX;
        if (destination->magic != Magic || destination->sizeOfStruct < static_cast<std::int32_t>(sizeof(UText))) {
            StoreStatus(status, Icu::IllegalArgument, "utext_clone_nid_postfix");
            return destination;
        }
    }
    using Clone = void* (APS5_VABI*)(const void*);
    auto* copy = IteratorMember<Clone>(ReadIterator(source->context), 8)(source->context);
    if (!copy) {
        StoreStatus(status, MemoryAllocationError, "utext_clone_nid_postfix");
        return nullptr;
    }
    UText* result = nullptr;
    try {
        UText staged{};
        alignas(std::max_align_t) char16_t chunks[2 * IteratorChunk]{};
        staged.magic = Magic;
        staged.sizeOfStruct = sizeof(staged);
        staged.extraSize = sizeof(chunks);
        staged.pExtra = reinterpret_cast<UText*>(chunks);
        utext_openCharacterIterator_nid_postfix(&staged, copy, status);
        if (!Failed(status, "utext_clone_nid_postfix")) {
            const auto index = destination == source ? 0 : utext_getNativeIndex_nid_postfix(source);
            utext_setNativeIndex_nid_postfix(&staged, index);
            staged.r = copy;
            result = ShallowClone(destination, &staged, status, "utext_clone_nid_postfix");
            if (!Failed(status, "utext_clone_nid_postfix")) return result;
        }
    } catch (...) {
        ReleaseIterator(copy);
        throw;
    }
    ReleaseIterator(copy);
    return result;
}

const UTextFuncs IteratorFunctions{
    sizeof(UTextFuncs), 0, 0, 0, IteratorClone, IteratorLength, IteratorAccess, IteratorExtract,
    nullptr, nullptr, nullptr, nullptr, IteratorClose, nullptr, nullptr, nullptr
};

void APS5_VABI StringClose(UText* text) {
    if ((text->providerProperties & ProviderOwnsText) != 0) {
        ReleaseText(const_cast<char16_t*>(static_cast<const char16_t*>(text->context)));
        text->context = nullptr;
    }
}

// Number of UTF-16 units readable from text->context. A known length is used as is;
// a NUL-terminated input is walked to its terminator once, and the result is cached
// in text->a, so no access can look at a unit past the terminator.
std::int64_t StringAvailable(UText* text) {
    if (text->a < 0) {
        const auto* string = static_cast<const char16_t*>(text->context);
        std::int64_t length = text->chunkNativeLimit;
        while (string[length] != 0) ++length;
        text->a = length;
        text->chunkNativeLimit = length;
        text->chunkLength = static_cast<std::int32_t>(length);
        text->nativeIndexingLimit = static_cast<std::int32_t>(length);
        text->providerProperties &= ~ProviderLengthIsExpensive;
    }
    return text->a;
}

std::int64_t APS5_VABI StringLength(UText* text) {
    return StringAvailable(text);
}

std::int8_t APS5_VABI StringAccess(UText* text, std::int64_t index, std::int8_t forward) {
    const auto* string = static_cast<const char16_t*>(text->context);
    const std::int64_t available = StringAvailable(text);
    // This provider's chunk is always the whole string, so the fields that describe it
    // are correct before any index is looked at.
    text->chunkNativeStart = 0;
    text->chunkNativeLimit = available;
    text->chunkLength = static_cast<std::int32_t>(available);
    text->nativeIndexingLimit = static_cast<std::int32_t>(available);
    if (index < 0) {
        index = 0;
    } else if (index >= available) {
        // An index past the end is pinned to the end: a forward read has no unit
        // there, a backward read still has the unit before it.
        text->chunkOffset = static_cast<std::int32_t>(available);
        return static_cast<std::int8_t>(forward == 0 && available > 0);
    }
    U16_SET_CP_START(string, 0, index);
    text->chunkOffset = static_cast<std::int32_t>(index);
    return static_cast<std::int8_t>((forward != 0 && index < available) || (forward == 0 && index > 0));
}

std::int32_t APS5_VABI StringExtract(UText* text, std::int64_t start, std::int64_t limit, char16_t* destination,
    std::int32_t destinationCapacity, std::int32_t* status) {
    if (Failed(status, "utext_extract_nid_postfix")) return 0;
    if (destinationCapacity < 0 || (destination == nullptr && destinationCapacity > 0) || start > limit) {
        StoreStatus(status, Icu::IllegalArgument, "utext_extract_nid_postfix");
        return 0;
    }
    // A start at or past the end copies nothing but still terminates the buffer.
    StringAccess(text, start, 1);
    const auto* string = text->chunkContents;
    const std::int32_t start32 = text->chunkOffset;
    const std::int32_t stringLength = static_cast<std::int32_t>(text->a);
    const std::int32_t limit32 = Pin(limit, stringLength);
    std::int32_t written = 0;
    std::int32_t index = start32;
    for (; index < limit32; ++index) {
        if (written < destinationCapacity) {
            destination[written] = string[index];
        } else {
            written = limit32 - start32;
            index = limit32;
            break;
        }
        ++written;
    }
    // If the limit index points to a lead surrogate of a pair, add the trail surrogate
    // to the destination. index < stringLength keeps this read inside the string.
    if (index > 0 && index < stringLength && U16_IS_LEAD(string[index - 1]) && U16_IS_TRAIL(string[index])) {
        if (written < destinationCapacity) destination[written++] = string[index];
        ++index;
    }
    text->chunkOffset = index;
    TerminateUChars(destination, destinationCapacity, written, status, "utext_extract_nid_postfix");
    return written;
}

UText* APS5_VABI StringClone(UText* destination, const UText* source, std::int8_t deep, std::int32_t* status) {
    if (Failed(status, "utext_clone_nid_postfix")) return nullptr;
    if (deep != 0) {
        const auto* string = static_cast<const char16_t*>(source->context);
        const std::int64_t length = StringAvailable(const_cast<UText*>(source));
        auto* copy = static_cast<char16_t*>(uprv_malloc_nid_postfix(
            static_cast<std::size_t>(length + 1) * sizeof(char16_t)));
        if (copy == nullptr) {
            StoreStatus(status, MemoryAllocationError, "utext_clone_nid_postfix");
            return nullptr;
        }
        std::memcpy(copy, string, static_cast<std::size_t>(length) * sizeof(char16_t));
        copy[length] = 0;
        std::unique_ptr<void, decltype(&ReleaseText)> owned(copy, ReleaseText);
        destination = OpenUChars(destination, copy, length, status, "utext_clone_nid_postfix");
        if (Failed(status, "utext_clone_nid_postfix")) return destination;
        owned.release();
        destination->providerProperties |= ProviderOwnsText;
        utext_setNativeIndex_nid_postfix(destination, utext_getNativeIndex_nid_postfix(source));
        return destination;
    }
    destination = ShallowClone(destination, source, status, "utext_clone_nid_postfix");
    return destination;
}

void CopyUtf8Chunk(UText* text) {
    const auto chunk = Icu::Utf8Text::Current(text->privP);
    text->chunkContents = chunk.contents;
    text->chunkNativeStart = chunk.start;
    text->chunkNativeLimit = chunk.limit;
    text->chunkOffset = chunk.offset;
    text->chunkLength = chunk.length;
    text->nativeIndexingLimit = chunk.nativeIndexingLimit;
    text->b = chunk.byteLength;
    if (text->b >= 0) text->providerProperties &= ~ProviderLengthIsExpensive;
}

struct Utf8Storage {
    std::shared_ptr<char> bytes;
    std::size_t length = 0;
};

void APS5_VABI Utf8Close(UText* text) {
    Icu::Utf8Text::Close(text->privP);
    text->privP = nullptr;
    delete static_cast<const Utf8Storage*>(text->p);
    text->p = nullptr;
    text->context = nullptr;
}

std::int64_t APS5_VABI Utf8Length(UText* text) {
    text->b = static_cast<std::int32_t>(Icu::Utf8Text::Length(text->privP));
    text->providerProperties &= ~ProviderLengthIsExpensive;
    return text->b;
}

std::int8_t APS5_VABI Utf8Access(UText* text, std::int64_t index, std::int8_t forward) {
    const auto result = Icu::Utf8Text::Access(text->privP, index, forward);
    CopyUtf8Chunk(text);
    return result;
}

std::int32_t APS5_VABI Utf8Extract(UText* text, std::int64_t start, std::int64_t limit, char16_t* output,
                                   std::int32_t capacity, std::int32_t* status) {
    if (Failed(status, "utext_extract_nid_postfix")) return 0;
    std::int32_t local = LoadStatus(status, "utext_extract_nid_postfix");
    const auto length = Icu::Utf8Text::Extract(text->privP, text->chunkOffset, start, limit, output, capacity, local);
    if (local != LoadStatus(status, "utext_extract_nid_postfix")) StoreStatus(status, local, "utext_extract_nid_postfix");
    CopyUtf8Chunk(text);
    return length;
}

std::int64_t APS5_VABI Utf8ByteIndex(const UText* text) {
    return Icu::Utf8Text::ByteIndex(text->privP, text->chunkOffset);
}

std::int32_t APS5_VABI Utf8ChunkOffset(const UText* text, std::int64_t index) {
    return Icu::Utf8Text::ChunkOffset(text->privP, index);
}

UText* OpenUtf8(UText* text, const char* source, std::int64_t length, std::int32_t* status, const Utf8Storage* storage, const char* caller);

UText* APS5_VABI Utf8Clone(UText* destination, const UText* source, std::int8_t deep, std::int32_t* status) {
    if (Failed(status, "utext_clone_nid_postfix")) return nullptr;
    const auto index = utext_getNativeIndex_nid_postfix(source);
    auto length = source->b;
    const auto* bytes = static_cast<const char*>(source->context);
    const auto* storage = static_cast<const Utf8Storage*>(source->p);
    Utf8Storage copy;
    if (deep) {
        length = static_cast<std::int32_t>(Utf8Length(const_cast<UText*>(source)));
        copy.length = static_cast<std::size_t>(length);
        auto* buffer = static_cast<char*>(uprv_malloc_nid_postfix(copy.length + 1));
        if (!buffer) {
            StoreStatus(status, MemoryAllocationError, "utext_clone_nid_postfix");
            return nullptr;
        }
        try {
            copy.bytes.reset(buffer, ReleaseText);
        } catch (const std::bad_alloc&) {
            StoreStatus(status, MemoryAllocationError, "utext_clone_nid_postfix");
            return nullptr;
        }
        std::memcpy(buffer, bytes, copy.length);
        buffer[copy.length] = 0;
        bytes = buffer;
        storage = &copy;
    }
    auto* result = OpenUtf8(destination, bytes, length, status, storage, "utext_clone_nid_postfix");
    if (result && !Failed(status, "utext_clone_nid_postfix") && index != 0) utext_setNativeIndex_nid_postfix(result, index);
    return result;
}

const UTextFuncs Utf8Functions = {
    sizeof(UTextFuncs), 0, 0, 0, Utf8Clone, Utf8Length, Utf8Access, Utf8Extract,
    nullptr, nullptr, Utf8ByteIndex, Utf8ChunkOffset, Utf8Close, nullptr, nullptr, nullptr
};

UText* OpenUtf8(UText* text, const char* source, std::int64_t length, std::int32_t* status, const Utf8Storage* storage, const char* caller) {
    if (!source && length == 0) source = "";
    if (!storage && Valid(text) && (text->flags & Open) && text->pFuncs == &Utf8Functions && text->p) {
        const auto* owner = static_cast<const Utf8Storage*>(text->p);
        const auto offset = reinterpret_cast<std::uintptr_t>(source) - reinterpret_cast<std::uintptr_t>(owner->bytes.get());
        if (offset <= owner->length) {
            if (length > static_cast<std::int64_t>(owner->length + 1 - offset)) {
                StoreStatus(status, Icu::IllegalArgument, caller);
                return nullptr;
            }
            storage = owner;
        }
    }
    std::unique_ptr<Utf8Storage> keep;
    if (storage) {
        keep.reset(new (std::nothrow) Utf8Storage(*storage));
        if (!keep) {
            StoreStatus(status, MemoryAllocationError, caller);
            return nullptr;
        }
    }
    std::int32_t local = LoadStatus(status, caller);
    std::unique_ptr<void, decltype(&Icu::Utf8Text::Close)> handle(
        Icu::Utf8Text::Open(source, length, local), Icu::Utf8Text::Close);
    if (local != LoadStatus(status, caller)) StoreStatus(status, local, caller);
    if (!handle || Failed(status, caller)) return nullptr;
    text = SetupUText(text, 0, status, caller);
    if (!text || Failed(status, caller)) return text;
    text->context = source;
    text->privP = handle.release();
    text->pFuncs = &Utf8Functions;
    if (keep) {
        text->p = keep.release();
        text->providerProperties |= ProviderOwnsText;
    }
    if (length == -1) text->providerProperties |= ProviderLengthIsExpensive;
    CopyUtf8Chunk(text);
    return text;
}

const UTextFuncs StringFunctions = {
    sizeof(UTextFuncs),
    0,
    0,
    0,
    StringClone,
    StringLength,
    StringAccess,
    StringExtract,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    StringClose,
    nullptr,
    nullptr,
    nullptr,
};

void Access(UText* text, std::int64_t index, std::int8_t forward, std::int8_t* result) {
    *result = text->pFuncs->access(text, index, forward);
}

UText* OpenUChars(UText* text, const char16_t* source, std::int64_t length, std::int32_t* status, const char* caller) {
    if (Failed(status, caller)) return nullptr;
    if (source == nullptr && length == 0) source = EmptyText;
    if (source == nullptr || length < -1 || length > INT32_MAX) {
        StoreStatus(status, Icu::IllegalArgument, caller);
        return nullptr;
    }
    text = SetupUText(text, 0, status, caller);
    if (!Failed(status, caller)) {
        text->pFuncs = &StringFunctions;
        text->context = source;
        text->providerProperties = ProviderStableChunks;
        if (length == -1) text->providerProperties |= ProviderLengthIsExpensive;
        text->a = length;
        text->chunkContents = source;
        text->chunkNativeStart = 0;
        text->chunkNativeLimit = length >= 0 ? length : 0;
        text->chunkLength = static_cast<std::int32_t>(text->chunkNativeLimit);
        text->chunkOffset = 0;
        text->nativeIndexingLimit = text->chunkLength;
    }
    return text;
}

}

UText* Icu::ShallowCloneText_nid_no_patch(UText* destination, const UText* source, std::int32_t* status) {
    return ShallowClone(destination, source, status, "utext_clone_nid_postfix");
}

UText* SetupUText(UText* text, std::int32_t extraSpace, std::int32_t* status, const char* caller) {
    if (Failed(status, caller)) return text;
    if (text == nullptr) {
        std::int32_t spaceRequired = static_cast<std::int32_t>(sizeof(UText));
        if (extraSpace > 0) {
            spaceRequired = static_cast<std::int32_t>(sizeof(ExtendedText)) + extraSpace -
                static_cast<std::int32_t>(sizeof(std::max_align_t));
        }
        text = AllocateText(static_cast<std::size_t>(spaceRequired));
        if (text == nullptr) {
            StoreStatus(status, MemoryAllocationError, caller);
            return nullptr;
        }
        std::memset(text, 0, static_cast<std::size_t>(spaceRequired));
        text->magic = Magic;
        text->sizeOfStruct = static_cast<std::int32_t>(sizeof(UText));
        text->flags |= HeapAllocated;
        if (spaceRequired > 0) {
            text->extraSize = extraSpace;
            text->pExtra = reinterpret_cast<UText*>(&reinterpret_cast<ExtendedText*>(text)->extension);
        }
    } else {
        if (text->magic != Magic) {
            StoreStatus(status, Icu::IllegalArgument, caller);
            return text;
        }
        UText* replacement = nullptr;
        if (extraSpace > text->extraSize) {
            replacement = static_cast<UText*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(extraSpace)));
            if (!replacement) {
                StoreStatus(status, MemoryAllocationError, caller);
                return text;
            }
        }
        try {
            if ((text->flags & Open) != 0 && text->pFuncs != nullptr && text->pFuncs->close != nullptr) {
                text->pFuncs->close(text);
            }
        } catch (...) {
            if (replacement) ReleaseText(replacement);
            throw;
        }
        text->flags &= ~Open;
        if (replacement) {
            if ((text->flags & ExtraHeapAllocated) != 0) ReleaseText(text->pExtra);
            text->pExtra = replacement;
            text->extraSize = extraSpace;
            text->flags |= ExtraHeapAllocated;
        }
    }
    if (!Failed(status, caller)) {
        text->flags |= Open;
        text->context = nullptr;
        text->chunkContents = nullptr;
        text->p = nullptr;
        text->q = nullptr;
        text->r = nullptr;
        text->a = 0;
        text->b = 0;
        text->c = 0;
        text->chunkOffset = 0;
        text->chunkLength = 0;
        text->chunkNativeStart = 0;
        text->chunkNativeLimit = 0;
        text->nativeIndexingLimit = 0;
        text->providerProperties = 0;
        text->privA = 0;
        text->privB = 0;
        text->privC = 0;
        text->privP = nullptr;
        if (text->pExtra != nullptr && text->extraSize > 0) {
            std::memset(text->pExtra, 0, static_cast<std::size_t>(text->extraSize));
        }
    }
    return text;
}

extern "C" {

UText* APS5_VABI utext_setup_nid_postfix(UText* text, std::int32_t extraSpace, std::int32_t* status) {
    return SetupUText(text, extraSpace, status, __func__);
}

UText* APS5_VABI utext_openUTF8_nid_postfix(UText* text, const char* source, std::int64_t length,
                                            std::int32_t* status) {
    if (Failed(status, __func__)) return nullptr;
    return OpenUtf8(text, source, length, status, nullptr, __func__);
}

UText* APS5_VABI utext_openUChars_nid_postfix(UText* text, const char16_t* source, std::int64_t length,
    std::int32_t* status) {
    return OpenUChars(text, source, length, status, __func__);
}

UText* APS5_VABI utext_openCharacterIterator_nid_postfix(UText* text, void* iterator, std::int32_t* status) {
    if (!status) return nullptr;
    std::int32_t incoming;
    if (!GuestCopyIn_nid_no_patch(&incoming, status, sizeof(incoming))) APS5_INVALID_ARG_EX;
    if (incoming > 0) return nullptr;
    if (!GuestWritable_nid_no_patch(status, sizeof(*status))) APS5_INVALID_ARG_EX;
    if (!iterator) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    const auto prefix = ReadIterator(iterator);
    if (prefix.start > 0) {
        *status = Icu::UnsupportedError;
        return nullptr;
    }
    if (prefix.start < 0 || prefix.end < 0 || prefix.end > prefix.length) {
        *status = Icu::IllegalArgument;
        return nullptr;
    }
    if (text && !GuestWritable_nid_no_patch(text, sizeof(*text))) APS5_INVALID_ARG_EX;
    text = SetupUText(text, 2 * IteratorChunk * sizeof(char16_t), status, __func__);
    if (Failed(status, __func__)) return text;
    text->pFuncs = &IteratorFunctions;
    text->context = iterator;
    text->a = prefix.end;
    text->p = text->pExtra;
    text->q = reinterpret_cast<char16_t*>(text->pExtra) + IteratorChunk;
    text->b = text->c = -1;
    text->chunkContents = reinterpret_cast<char16_t*>(text->pExtra);
    text->chunkNativeStart = -1;
    text->chunkOffset = text->nativeIndexingLimit = 1;
    return text;
}

UText* APS5_VABI utext_clone_nid_postfix(UText* destination, const UText* source, std::int8_t deep,
    std::int8_t readOnly, std::int32_t* status) {
    if (Failed(status, __func__) || !Valid(source) || source->pFuncs == nullptr) return destination;
    UText* result = source->pFuncs->clone(destination, source, deep, status);
    if (Failed(status, __func__)) return result;
    if (result == nullptr) {
        StoreStatus(status, MemoryAllocationError, __func__);
        return result;
    }
    if (readOnly != 0) result->providerProperties &= ~ProviderWritable;
    return result;
}

std::int8_t APS5_VABI utext_equals_nid_postfix(const UText* first, const UText* second) {
    if (!Valid(first) || !Valid(second)) return 0;
    if (first->pFuncs != second->pFuncs) return 0;
    if (first->context != second->context) return 0;
    if (utext_getNativeIndex_nid_postfix(first) != utext_getNativeIndex_nid_postfix(second)) return 0;
    return 1;
}

std::int64_t APS5_VABI utext_nativeLength_nid_postfix(UText* text) {
    if (!Valid(text) || text->pFuncs == nullptr) return 0;
    return text->pFuncs->nativeLength(text);
}

std::int8_t APS5_VABI utext_isLengthExpensive_nid_postfix(const UText* text) {
    if (!Valid(text)) return 0;
    return static_cast<std::int8_t>((text->providerProperties & ProviderLengthIsExpensive) != 0);
}

std::int8_t APS5_VABI utext_isWritable_nid_postfix(const UText* text) {
    if (!Valid(text)) return 0;
    return static_cast<std::int8_t>((text->providerProperties & ProviderWritable) != 0);
}

std::int8_t APS5_VABI utext_hasMetaData_nid_postfix(const UText* text) {
    if (!Valid(text)) return 0;
    return static_cast<std::int8_t>((text->providerProperties & ProviderHasMetaData) != 0);
}

void APS5_VABI utext_freeze_nid_postfix(UText* text) {
    if (!Valid(text)) return;
    text->providerProperties &= ~ProviderWritable;
}

std::int64_t APS5_VABI utext_getNativeIndex_nid_postfix(const UText* text) {
    if (!Valid(text) || text->pFuncs == nullptr) return 0;
    if (text->chunkOffset <= text->nativeIndexingLimit) return text->chunkNativeStart + text->chunkOffset;
    return text->pFuncs->mapOffsetToNative(text);
}

void APS5_VABI utext_setNativeIndex_nid_postfix(UText* text, std::int64_t index) {
    if (!Valid(text) || text->pFuncs == nullptr) return;
    if (index < text->chunkNativeStart || index >= text->chunkNativeLimit) {
        std::int8_t result = 0;
        Access(text, index, 1, &result);
    } else if (static_cast<std::int32_t>(index - text->chunkNativeStart) <= text->nativeIndexingLimit) {
        text->chunkOffset = static_cast<std::int32_t>(index - text->chunkNativeStart);
    } else {
        text->chunkOffset = text->pFuncs->mapNativeIndexToUTF16(text, index);
    }
    if (text->chunkOffset < text->chunkLength) {
        const char16_t current = text->chunkContents[text->chunkOffset];
        if (U16_IS_TRAIL(current)) {
            if (text->chunkOffset == 0) {
                std::int8_t result = 0;
                Access(text, text->chunkNativeStart, 0, &result);
            }
            if (text->chunkOffset > 0) {
                const char16_t lead = text->chunkContents[text->chunkOffset - 1];
                if (U16_IS_LEAD(lead)) --text->chunkOffset;
            }
        }
    }
}

std::int64_t APS5_VABI utext_getPreviousNativeIndex_nid_postfix(UText* text) {
    if (!Valid(text) || text->pFuncs == nullptr) return 0;
    const std::int32_t index = text->chunkOffset - 1;
    if (index >= 0) {
        const char16_t current = text->chunkContents[index];
        if (!U16_IS_TRAIL(current)) {
            if (index <= text->nativeIndexingLimit) return text->chunkNativeStart + index;
            text->chunkOffset = index;
            const std::int64_t result = text->pFuncs->mapOffsetToNative(text);
            ++text->chunkOffset;
            return result;
        }
    }
    if (text->chunkOffset == 0 && text->chunkNativeStart == 0) return 0;
    utext_previous32_nid_postfix(text);
    const std::int64_t result = utext_getNativeIndex_nid_postfix(text);
    utext_next32_nid_postfix(text);
    return result;
}

std::int8_t APS5_VABI utext_moveIndex32_nid_postfix(UText* text, std::int32_t delta) {
    if (!Valid(text) || text->pFuncs == nullptr) return 0;
    if (delta > 0) {
        do {
            if (text->chunkOffset >= text->chunkLength) {
                std::int8_t available = 0;
                Access(text, text->chunkNativeLimit, 1, &available);
                if (available == 0) return 0;
            }
            std::int32_t current = text->chunkContents[text->chunkOffset];
            if (U16_IS_SURROGATE(current)) {
                current = utext_next32_nid_postfix(text);
                if (current == Sentinel) return 0;
            } else {
                ++text->chunkOffset;
            }
        } while (--delta > 0);
    } else if (delta < 0) {
        do {
            if (text->chunkOffset <= 0) {
                std::int8_t available = 0;
                Access(text, text->chunkNativeStart, 0, &available);
                if (available == 0) return 0;
            }
            std::int32_t current = text->chunkContents[text->chunkOffset - 1];
            if (U16_IS_SURROGATE(current)) {
                current = utext_previous32_nid_postfix(text);
                if (current == Sentinel) return 0;
            } else {
                --text->chunkOffset;
            }
        } while (++delta < 0);
    }
    return 1;
}

std::int32_t APS5_VABI utext_current32_nid_postfix(UText* text) {
    if (!Valid(text) || text->pFuncs == nullptr) return Sentinel;
    if (text->chunkOffset == text->chunkLength) {
        std::int8_t available = 0;
        Access(text, text->chunkNativeLimit, 1, &available);
        if (available == 0) return Sentinel;
    }
    std::int32_t current = text->chunkContents[text->chunkOffset];
    if (!U16_IS_LEAD(current)) return current;
    std::int32_t trail = 0;
    if ((text->chunkOffset + 1) < text->chunkLength) {
        trail = text->chunkContents[text->chunkOffset + 1];
    } else {
        const std::int64_t nativePosition = text->chunkNativeLimit;
        std::int8_t available = 0;
        Access(text, nativePosition, 1, &available);
        if (available != 0) trail = text->chunkContents[text->chunkOffset];
        Access(text, nativePosition, 0, &available);
        text->chunkOffset = text->chunkLength - 1;
        if (available == 0) return Sentinel;
    }
    if (U16_IS_TRAIL(trail)) return U16_GET_SUPPLEMENTARY(current, trail);
    return current;
}

std::int32_t APS5_VABI utext_next32_nid_postfix(UText* text) {
    if (!Valid(text) || text->pFuncs == nullptr) return Sentinel;
    if (text->chunkOffset >= text->chunkLength) {
        std::int8_t available = 0;
        Access(text, text->chunkNativeLimit, 1, &available);
        if (available == 0) return Sentinel;
    }
    std::int32_t current = text->chunkContents[text->chunkOffset++];
    if (!U16_IS_LEAD(current)) return current;
    if (text->chunkOffset >= text->chunkLength) {
        std::int8_t available = 0;
        Access(text, text->chunkNativeLimit, 1, &available);
        if (available == 0) return current;
    }
    const std::int32_t trail = text->chunkContents[text->chunkOffset];
    if (!U16_IS_TRAIL(trail)) return current;
    ++text->chunkOffset;
    return U16_GET_SUPPLEMENTARY(current, trail);
}

std::int32_t APS5_VABI utext_previous32_nid_postfix(UText* text) {
    if (!Valid(text) || text->pFuncs == nullptr) return Sentinel;
    if (text->chunkOffset <= 0) {
        std::int8_t available = 0;
        Access(text, text->chunkNativeStart, 0, &available);
        if (available == 0) return Sentinel;
    }
    --text->chunkOffset;
    std::int32_t current = text->chunkContents[text->chunkOffset];
    if (!U16_IS_TRAIL(current)) return current;
    if (text->chunkOffset <= 0) {
        std::int8_t available = 0;
        Access(text, text->chunkNativeStart, 0, &available);
        if (available == 0) return current;
    }
    const std::int32_t lead = text->chunkContents[text->chunkOffset - 1];
    if (!U16_IS_LEAD(lead)) return current;
    --text->chunkOffset;
    return U16_GET_SUPPLEMENTARY(lead, current);
}

std::int32_t APS5_VABI utext_next32From_nid_postfix(UText* text, std::int64_t index) {
    if (!Valid(text) || text->pFuncs == nullptr) return Sentinel;
    if (index < text->chunkNativeStart || index >= text->chunkNativeLimit) {
        std::int8_t available = 0;
        Access(text, index, 1, &available);
        if (available == 0) return Sentinel;
    } else if (index - text->chunkNativeStart <= text->nativeIndexingLimit) {
        text->chunkOffset = static_cast<std::int32_t>(index - text->chunkNativeStart);
    } else {
        text->chunkOffset = text->pFuncs->mapNativeIndexToUTF16(text, index);
    }
    std::int32_t current = text->chunkContents[text->chunkOffset++];
    if (U16_IS_SURROGATE(current)) {
        utext_setNativeIndex_nid_postfix(text, index);
        current = utext_next32_nid_postfix(text);
    }
    return current;
}

std::int32_t APS5_VABI utext_previous32From_nid_postfix(UText* text, std::int64_t index) {
    if (!Valid(text) || text->pFuncs == nullptr) return Sentinel;
    if (index <= text->chunkNativeStart || index > text->chunkNativeLimit) {
        std::int8_t available = 0;
        Access(text, index, 0, &available);
        if (available == 0) return Sentinel;
    } else if (index - text->chunkNativeStart <= text->nativeIndexingLimit) {
        text->chunkOffset = static_cast<std::int32_t>(index - text->chunkNativeStart);
    } else {
        text->chunkOffset = text->pFuncs->mapNativeIndexToUTF16(text, index);
        if (text->chunkOffset == 0) {
            std::int8_t available = 0;
            Access(text, index, 0, &available);
            if (available == 0) return Sentinel;
        }
    }
    --text->chunkOffset;
    std::int32_t current = text->chunkContents[text->chunkOffset];
    if (U16_IS_SURROGATE(current)) {
        utext_setNativeIndex_nid_postfix(text, index);
        current = utext_previous32_nid_postfix(text);
    }
    return current;
}

std::int32_t APS5_VABI utext_char32At_nid_postfix(UText* text, std::int64_t nativeIndex) {
    if (!Valid(text) || text->pFuncs == nullptr) return Sentinel;
    std::int32_t current = Sentinel;
    if (nativeIndex >= text->chunkNativeStart && nativeIndex < text->chunkNativeStart + text->nativeIndexingLimit) {
        text->chunkOffset = static_cast<std::int32_t>(nativeIndex - text->chunkNativeStart);
        current = text->chunkContents[text->chunkOffset];
        if (!U16_IS_SURROGATE(current)) return current;
    }
    utext_setNativeIndex_nid_postfix(text, nativeIndex);
    if (nativeIndex >= text->chunkNativeStart && text->chunkOffset < text->chunkLength) {
        current = text->chunkContents[text->chunkOffset];
        if (U16_IS_SURROGATE(current)) current = utext_current32_nid_postfix(text);
    }
    return current;
}

std::int32_t APS5_VABI utext_extract_nid_postfix(UText* text, std::int64_t start, std::int64_t limit,
    char16_t* destination, std::int32_t destinationCapacity, std::int32_t* status) {
    if (Failed(status, __func__) || !Valid(text) || text->pFuncs == nullptr || text->pFuncs->extract == nullptr) {
        return 0;
    }
    return text->pFuncs->extract(text, start, limit, destination, destinationCapacity, status);
}

std::int32_t APS5_VABI utext_replace_nid_postfix(UText* text, std::int64_t nativeStart, std::int64_t nativeLimit,
    const char16_t* replacement, std::int32_t replacementLength, std::int32_t* status) {
    if (Failed(status, __func__) || !Valid(text) || text->pFuncs == nullptr) return 0;
    if ((text->providerProperties & ProviderWritable) == 0) {
        StoreStatus(status, NoWritePermission, __func__);
        return 0;
    }
    if (text->pFuncs->replace == nullptr) {
        StoreStatus(status, NoWritePermission, __func__);
        return 0;
    }
    return text->pFuncs->replace(text, nativeStart, nativeLimit, replacement, replacementLength, status);
}

void APS5_VABI utext_copy_nid_postfix(UText* text, std::int64_t nativeStart, std::int64_t nativeLimit,
    std::int64_t destinationIndex, std::int8_t move, std::int32_t* status) {
    if (Failed(status, __func__) || !Valid(text) || text->pFuncs == nullptr) return;
    if ((text->providerProperties & ProviderWritable) == 0) {
        StoreStatus(status, NoWritePermission, __func__);
        return;
    }
    if (text->pFuncs->copy == nullptr) {
        StoreStatus(status, NoWritePermission, __func__);
        return;
    }
    text->pFuncs->copy(text, nativeStart, nativeLimit, destinationIndex, move, status);
}

}

namespace Icu::BreakText {
namespace {

UText* At(const void* input, std::int32_t offset) {
    auto* text = static_cast<UText*>(const_cast<void*>(input));
    if (text->chunkOffset != offset) text->chunkOffset = offset;
    return text;
}

}

Chunk View(const void* input) {
    const auto* text = static_cast<const UText*>(input);
    return {text->chunkContents, text->chunkNativeStart, text->chunkNativeLimit, text->chunkOffset,
            text->chunkLength, text->nativeIndexingLimit, text->providerProperties};
}

void Close(const void* input) {
    auto* text = static_cast<UText*>(const_cast<void*>(input));
    if (text->pFuncs) {
        text = utext_close(text);
    } else if ((text->flags & ExtraHeapAllocated) && text->pExtra) {
        ReleaseText(text->pExtra);
    }
    delete text;
}

void* Clone(const void* input, std::int32_t offset, std::int8_t deep, std::int32_t& status) {
    const auto* source = At(input, offset);
    if (!source->pFuncs || !source->pFuncs->clone) GuestFault_nid_no_patch(__func__);
    std::unique_ptr<UText, decltype(&Close)> destination(new (std::nothrow) UText{}, Close);
    if (!destination) {
        status = MemoryAllocationError;
        return nullptr;
    }
    destination->magic = Magic;
    destination->sizeOfStruct = sizeof(UText);
    auto* result = utext_clone_nid_postfix(destination.get(), source, deep, 1, &status);
    if (status > 0) return nullptr;
    if (result != destination.get() || !result->pFuncs) {
        status = IllegalArgument;
        return nullptr;
    }
    return destination.release();
}

std::int64_t Length(const void* input, std::int32_t offset) {
    return utext_nativeLength_nid_postfix(At(input, offset));
}

std::int8_t Access(const void* input, std::int32_t offset, std::int64_t index, std::int8_t forward) {
    auto* text = At(input, offset);
    return text->pFuncs->access(text, index, forward);
}

std::int32_t Extract(const void* input, std::int32_t offset, std::int64_t start, std::int64_t limit,
                     char16_t* output, std::int32_t capacity, std::int32_t& status) {
    return utext_extract_nid_postfix(At(input, offset), start, limit, output, capacity, &status);
}

std::int64_t MapOffset(const void* input, std::int32_t offset) {
    return utext_getNativeIndex_nid_postfix(At(input, offset));
}

std::int32_t MapIndex(const void* input, std::int32_t offset, std::int64_t index) {
    auto* text = At(input, offset);
    return text->pFuncs->mapNativeIndexToUTF16(text, index);
}

}
