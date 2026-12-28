// Derived from icu4c/source/common/bytestrie.cpp and unicode/bytestrie.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/bytestrie.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/bytestrie.h
//
// The upstream bytestrie.cpp notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   created by: Markus W. Scherer
//
// The upstream bytestrie.h notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2012, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   created by: Markus W. Scherer

#include "prx/libSceIcu/BytesTrie.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/GuestByteSink.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <string_view>

namespace {

using Position = const std::uint8_t*;

constexpr std::int32_t NoMatch = 0;
constexpr std::int32_t NoValue = 1;
constexpr std::int32_t FinalValue = 2;
constexpr std::int32_t IntermediateValue = 3;

constexpr std::int32_t MaxLinearBranch = 5;
constexpr std::int32_t MinLinearMatch = 0x10;
constexpr std::int32_t MinValueLead = 0x20;
constexpr std::int32_t ValueIsFinal = 1;

constexpr std::int32_t OneByteValue = 0x10;
constexpr std::int32_t TwoByteValue = 0x51;
constexpr std::int32_t ThreeByteValue = 0x6c;
constexpr std::int32_t FourByteValue = 0x7e;

constexpr std::int32_t TwoByteDelta = 0xc0;
constexpr std::int32_t ThreeByteDelta = 0xf0;
constexpr std::int32_t FourByteDelta = 0xfe;

constexpr int RemainingShift = 59;
constexpr std::uint64_t PositionMask = (std::uint64_t{1} << RemainingShift) - 1;
constexpr std::size_t TrieFields = offsetof(Icu::BytesTrie, remainingMatchLength) + sizeof(std::int32_t);

void Read(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
}

void Write(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
}

std::int32_t ByteAt(Position position, const char* caller) {
    std::uint8_t byte = 0;
    Read(&byte, position, sizeof(byte), caller);
    return byte;
}

std::int32_t Combine(Position position, std::int32_t count, const char* caller) {
    std::uint8_t bytes[4] = {};
    Read(bytes, position, static_cast<std::size_t>(count), caller);
    std::uint32_t value = 0;
    for (std::int32_t index = 0; index < count; ++index) value = value << 8 | bytes[index];
    return static_cast<std::int32_t>(value);
}

std::int32_t ValueOf(std::int32_t node) {
    return IntermediateValue - (node & ValueIsFinal);
}

std::int32_t NodeResult(std::int32_t node) {
    return node >= MinValueLead ? ValueOf(node) : NoValue;
}

std::int32_t ReadValue(Position position, std::int32_t lead, const char* caller) {
    if (lead < TwoByteValue) return lead - OneByteValue;
    if (lead < ThreeByteValue) return (lead - TwoByteValue) << 8 | Combine(position, 1, caller);
    if (lead < FourByteValue) return (lead - ThreeByteValue) << 16 | Combine(position, 2, caller);
    return Combine(position, lead == FourByteValue ? 3 : 4, caller);
}

Position SkipValue(Position position, std::int32_t lead) {
    if (lead < TwoByteValue << 1) return position;
    if (lead < ThreeByteValue << 1) return position + 1;
    if (lead < FourByteValue << 1) return position + 2;
    return position + 3 + ((lead >> 1) & 1);
}

Position SkipValue(Position position, const char* caller) {
    return SkipValue(position + 1, ByteAt(position, caller));
}

Position SkipDelta(Position position, const char* caller) {
    const auto lead = ByteAt(position++, caller);
    if (lead < TwoByteDelta) return position;
    if (lead < ThreeByteDelta) return position + 1;
    if (lead < FourByteDelta) return position + 2;
    return position + 3 + (lead & 1);
}

Position JumpByDelta(Position position, const char* caller) {
    auto delta = ByteAt(position, caller);
    const auto next = SkipDelta(position++, caller);
    if (delta >= FourByteDelta) delta = Combine(position, delta == FourByteDelta ? 3 : 4, caller);
    else if (delta >= ThreeByteDelta) delta = (delta - ThreeByteDelta) << 16 | Combine(position, 2, caller);
    else if (delta >= TwoByteDelta) delta = (delta - TwoByteDelta) << 8 | Combine(position, 1, caller);
    return next + delta;
}

class Trie {
public:
    Trie(const Icu::BytesTrie* object, const char* function) : caller(function) { Read(&state, object, TrieFields, caller); }

    void Store(Icu::BytesTrie* object) const {
        Write(&object->position, &state.position, TrieFields - offsetof(Icu::BytesTrie, position), caller);
    }

    void Stop() { state.position = nullptr; }

    std::int32_t Current() const {
        if (!state.position) return NoMatch;
        return Pending(state.position, state.remainingMatchLength);
    }

    std::int32_t First(std::int32_t byte) {
        state.remainingMatchLength = -1;
        return NextNode(state.bytes, byte < 0 ? byte + 0x100 : byte);
    }

    std::int32_t Next(std::int32_t byte) {
        if (!state.position) return NoMatch;
        if (byte < 0) byte += 0x100;
        if (state.remainingMatchLength < 0) return NextNode(state.position, byte);
        if (byte != ByteAt(state.position, caller)) return Fail();
        ++state.position;
        --state.remainingMatchLength;
        return Current();
    }

    std::int32_t Next(const char* text, std::int32_t length) {
        std::int32_t byte = 0;
        if (!Fetch(text, length, byte)) return Current();
        if (!state.position) return NoMatch;
        auto position = state.position;
        auto remaining = state.remainingMatchLength;
        for (;;) {
            while (remaining >= 0) {
                if (byte != ByteAt(position, caller)) return Fail();
                ++position;
                --remaining;
                if (!Fetch(text, length, byte)) {
                    state.remainingMatchLength = remaining;
                    state.position = position;
                    return Current();
                }
            }
            state.remainingMatchLength = remaining;
            for (;;) {
                const auto node = ByteAt(position++, caller);
                if (node < MinLinearMatch) {
                    const auto result = Branch(position, node, byte);
                    if (result == NoMatch || !Fetch(text, length, byte)) return result;
                    if (result == FinalValue) return Fail();
                    position = state.position;
                } else if (node < MinValueLead) {
                    remaining = node - MinLinearMatch;
                    break;
                } else if (node & ValueIsFinal) {
                    return Fail();
                } else {
                    position = SkipValue(position, node);
                }
            }
        }
    }

    std::int32_t NextNode(Position position, std::int32_t byte) {
        for (;;) {
            const auto node = ByteAt(position++, caller);
            if (node < MinLinearMatch) return Branch(position, node, byte);
            if (node < MinValueLead) {
                if (byte != ByteAt(position, caller)) return Fail();
                state.remainingMatchLength = node - MinLinearMatch - 1;
                state.position = position + 1;
                return Current();
            }
            if (node & ValueIsFinal) return Fail();
            position = SkipValue(position, node);
        }
    }

    std::int32_t Branch(Position position, std::int32_t length, std::int32_t byte) {
        if (length == 0) length = ByteAt(position++, caller);
        ++length;
        while (length > MaxLinearBranch) {
            if (byte < ByteAt(position++, caller)) {
                length >>= 1;
                position = JumpByDelta(position, caller);
            } else {
                length -= length >> 1;
                position = SkipDelta(position, caller);
            }
        }
        do {
            if (byte == ByteAt(position++, caller)) {
                auto node = ByteAt(position, caller);
                if (node & ValueIsFinal) {
                    state.position = position;
                    return FinalValue;
                }
                const auto delta = ReadValue(position + 1, node >> 1, caller);
                position = SkipValue(position + 1, node) + delta;
                node = ByteAt(position, caller);
                state.position = position;
                return NodeResult(node);
            }
            --length;
            position = SkipValue(position, caller);
        } while (length > 1);
        if (byte != ByteAt(position++, caller)) return Fail();
        const auto node = ByteAt(position, caller);
        state.position = position;
        return NodeResult(node);
    }

    const Icu::BytesTrie& State() const { return state; }

private:
    std::int32_t Pending(Position position, std::int32_t remaining) const {
        return remaining < 0 ? NodeResult(ByteAt(position, caller)) : NoValue;
    }

    std::int32_t Fail() {
        Stop();
        return NoMatch;
    }

    bool Fetch(const char*& text, std::int32_t& length, std::int32_t& byte) const {
        if (length == 0) return false;
        signed char value = 0;
        Read(&value, text++, sizeof(value), caller);
        byte = value;
        if (length > 0) --length;
        else if (value == 0) return false;
        return true;
    }

    Icu::BytesTrie state{};
    const char* caller;
};

struct Unique {
    bool known;
    bool stored = false;
    std::int32_t value = 0;

    bool Accept(std::int32_t candidate) {
        if (known) return candidate == value;
        value = candidate;
        known = stored = true;
        return true;
    }
};

bool FindUnique(Position position, Unique& unique, const char* caller);

Position FindUniqueInBranch(Position position, std::int32_t length, Unique& unique, const char* caller) {
    while (length > MaxLinearBranch) {
        ++position;
        const bool known = unique.known;
        if (!FindUniqueInBranch(JumpByDelta(position, caller), length >> 1, unique, caller)) return nullptr;
        unique.known = known;
        length -= length >> 1;
        position = SkipDelta(position, caller);
    }
    do {
        ++position;
        const auto node = ByteAt(position++, caller);
        const auto value = ReadValue(position, node >> 1, caller);
        position = SkipValue(position, node);
        if (!(node & ValueIsFinal ? unique.Accept(value) : FindUnique(position + value, unique, caller))) return nullptr;
    } while (--length > 1);
    return position + 1;
}

bool FindUnique(Position position, Unique& unique, const char* caller) {
    for (;;) {
        auto node = ByteAt(position++, caller);
        if (node < MinLinearMatch) {
            if (node == 0) node = ByteAt(position++, caller);
            position = FindUniqueInBranch(position, node + 1, unique, caller);
            if (!position) return false;
        } else if (node < MinValueLead) {
            position += node - MinLinearMatch + 1;
        } else {
            if (!unique.Accept(ReadValue(position, node >> 1, caller))) return false;
            if (node & ValueIsFinal) return true;
            position = SkipValue(position, node);
        }
    }
}

template <typename Search>
auto WithUnique(std::int8_t known, std::int32_t* value, const char* caller, Search search) {
    Unique unique{known != 0};
    if (unique.known) Read(&unique.value, value, sizeof(unique.value), caller);
    const auto result = search(unique);
    if (unique.stored) Write(value, &unique.value, sizeof(unique.value), caller);
    return result;
}

void Append(Icu::LocaleByteSink* sink, std::int32_t byte, const char* caller) {
    const char value = static_cast<char>(byte);
    Icu::AppendGuestSink(sink, std::string_view(&value, 1), caller);
}

void AppendBranch(Position position, std::int32_t length, Icu::LocaleByteSink* sink, const char* caller) {
    while (length > MaxLinearBranch) {
        ++position;
        AppendBranch(JumpByDelta(position, caller), length >> 1, sink, caller);
        length -= length >> 1;
        position = SkipDelta(position, caller);
    }
    do {
        Append(sink, ByteAt(position++, caller), caller);
        position = SkipValue(position, caller);
    } while (--length > 1);
    Append(sink, ByteAt(position, caller), caller);
}

void Construct(Icu::BytesTrie* self, void* owned, Position bytes, Position position, std::int32_t remaining, const char* caller) {
    const Icu::BytesTrie value{owned, bytes, position, remaining};
    Write(self, &value, TrieFields, caller);
}

void Destroy(const Icu::BytesTrie* self, const char* caller) {
    void* owned = nullptr;
    Read(&owned, &self->ownedArray, sizeof(owned), caller);
    uprv_free_nid_postfix(owned);
}

}

extern "C" {

void APS5_VABI _ZN6icu_689BytesTrieC1EPKv_nid_postfix(Icu::BytesTrie* self, const void* bytes) {
    Construct(self, nullptr, static_cast<Position>(bytes), static_cast<Position>(bytes), -1, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieC2EPvPKv_nid_postfix(Icu::BytesTrie* self, void* adopted, const void* bytes) {
    Construct(self, adopted, static_cast<Position>(bytes), static_cast<Position>(bytes), -1, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(Icu::BytesTrie* self, const Icu::BytesTrie* other) {
    const Trie source(other, __func__);
    Construct(self, nullptr, source.State().bytes, source.State().position, source.State().remainingMatchLength, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieD1Ev_nid_postfix(Icu::BytesTrie* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieD2Ev_nid_postfix(Icu::BytesTrie* self) {
    Destroy(self, __func__);
}

std::uint64_t APS5_VABI _ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(const Icu::BytesTrie* self) {
    const Trie trie(self, __func__);
    const auto& state = trie.State();
    const auto offset = reinterpret_cast<std::uintptr_t>(state.position) - reinterpret_cast<std::uintptr_t>(state.bytes);
    return static_cast<std::uint64_t>(static_cast<std::int64_t>(state.remainingMatchLength) + 2) << RemainingShift | offset;
}

Icu::BytesTrie* APS5_VABI _ZN6icu_689BytesTrie14resetToState64Em_nid_postfix(Icu::BytesTrie* self, std::uint64_t state) {
    const Trie trie(self, __func__);
    const auto* bytes = trie.State().bytes;
    const Icu::BytesTrie value{nullptr, bytes, bytes + (state & PositionMask), static_cast<std::int32_t>(state >> RemainingShift) - 2};
    Write(&self->position, &value.position, TrieFields - offsetof(Icu::BytesTrie, position), __func__);
    return self;
}

std::int32_t APS5_VABI _ZNK6icu_689BytesTrie7currentEv_nid_postfix(const Icu::BytesTrie* self) {
    return Trie(self, __func__).Current();
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie5firstEi_nid_postfix(Icu::BytesTrie* self, std::int32_t byte) {
    Trie trie(self, __func__);
    const auto result = trie.First(byte);
    trie.Store(self);
    return result;
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie4nextEi_nid_postfix(Icu::BytesTrie* self, std::int32_t byte) {
    Trie trie(self, __func__);
    const auto result = trie.Next(byte);
    trie.Store(self);
    return result;
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie4nextEPKci_nid_postfix(Icu::BytesTrie* self, const char* text, std::int32_t length) {
    Trie trie(self, __func__);
    const auto result = trie.Next(text, length);
    trie.Store(self);
    return result;
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie8nextImplEPKhi_nid_postfix(Icu::BytesTrie* self, const std::uint8_t* position, std::int32_t byte) {
    Trie trie(self, __func__);
    const auto result = trie.NextNode(position, byte);
    trie.Store(self);
    return result;
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie10branchNextEPKhii_nid_postfix(Icu::BytesTrie* self, const std::uint8_t* position, std::int32_t length, std::int32_t byte) {
    Trie trie(self, __func__);
    const auto result = trie.Branch(position, length, byte);
    trie.Store(self);
    return result;
}

void APS5_VABI _ZN6icu_689BytesTrie4stopEv_nid_postfix(Icu::BytesTrie* self) {
    Trie trie(self, __func__);
    trie.Stop();
    trie.Store(self);
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie9readValueEPKhi_nid_postfix(const std::uint8_t* position, std::int32_t lead) {
    return ReadValue(position, lead, __func__);
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipValueEPKhi_nid_postfix(const std::uint8_t* position, std::int32_t lead) {
    return SkipValue(position, lead);
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie11jumpByDeltaEPKh_nid_postfix(const std::uint8_t* position) {
    return JumpByDelta(position, __func__);
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(const std::uint8_t* position) {
    return SkipDelta(position, __func__);
}

std::int8_t APS5_VABI _ZN6icu_689BytesTrie15findUniqueValueEPKhaRi_nid_postfix(const std::uint8_t* position, std::int8_t known, std::int32_t* value) {
    const char* caller = __func__;
    return WithUnique(known, value, caller, [&](Unique& unique) { return FindUnique(position, unique, caller); }) ? 1 : 0;
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie25findUniqueValueFromBranchEPKhiaRi_nid_postfix(const std::uint8_t* position, std::int32_t length, std::int8_t known,
                                                                                                      std::int32_t* value) {
    const char* caller = __func__;
    return WithUnique(known, value, caller, [&](Unique& unique) { return FindUniqueInBranch(position, length, unique, caller); });
}

std::int32_t APS5_VABI _ZNK6icu_689BytesTrie12getNextBytesERNS_8ByteSinkE_nid_postfix(const Icu::BytesTrie* self, Icu::LocaleByteSink* sink) {
    const Trie trie(self, __func__);
    auto position = trie.State().position;
    if (!position) return 0;
    if (trie.State().remainingMatchLength >= 0) {
        Append(sink, ByteAt(position, __func__), __func__);
        return 1;
    }
    auto node = ByteAt(position++, __func__);
    if (node >= MinValueLead) {
        if (node & ValueIsFinal) return 0;
        position = SkipValue(position, node);
        node = ByteAt(position++, __func__);
    }
    if (node < MinLinearMatch) {
        if (node == 0) node = ByteAt(position++, __func__);
        AppendBranch(position, ++node, sink, __func__);
        return node;
    }
    Append(sink, ByteAt(position, __func__), __func__);
    return 1;
}

void APS5_VABI _ZN6icu_689BytesTrie18getNextBranchBytesEPKhiRNS_8ByteSinkE_nid_postfix(const std::uint8_t* position, std::int32_t length, Icu::LocaleByteSink* sink) {
    AppendBranch(position, length, sink, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrie6appendERNS_8ByteSinkEi_nid_postfix(Icu::LocaleByteSink* sink, std::int32_t byte) {
    Append(sink, byte, __func__);
}

Icu::BytesTrieIterator* APS5_VABI _ZN6icu_689BytesTrie8IteratoraSERKS1__nid_postfix(Icu::BytesTrieIterator* self, const Icu::BytesTrieIterator* other) {
    Icu::BytesTrieIterator value{};
    Read(&value, other, sizeof(value), __func__);
    Write(self, &value, sizeof(value), __func__);
    return self;
}

}
