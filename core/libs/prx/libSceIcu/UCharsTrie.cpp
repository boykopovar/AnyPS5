// Derived from icu4c/source/common/ucharstrie.cpp and unicode/ucharstrie.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ucharstrie.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/ucharstrie.h
//
// The upstream ucharstrie.cpp notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   created by: Markus W. Scherer
//
// The upstream ucharstrie.h notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2012, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   created by: Markus W. Scherer

#include "prx/libSceIcu/UCharsTrie.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>

namespace {

using Position = const char16_t*;

constexpr std::int32_t NoMatch = 0;
constexpr std::int32_t NoValue = 1;
constexpr std::int32_t FinalValue = 2;
constexpr std::int32_t IntermediateValue = 3;

constexpr std::int32_t MaxLinearBranch = 5;
constexpr std::int32_t MinLinearMatch = 0x30;
constexpr std::int32_t MinValueLead = 0x40;
constexpr std::int32_t NodeTypeMask = MinValueLead - 1;
constexpr std::int32_t ValueIsFinal = 0x8000;
constexpr std::int32_t ValueMask = 0x7fff;

constexpr std::int32_t TwoUnitValue = 0x4000;
constexpr std::int32_t ThreeUnitValue = 0x7fff;
constexpr std::int32_t TwoUnitNodeValue = 0x4040;
constexpr std::int32_t ThreeUnitNodeValue = 0x7fc0;
constexpr std::int32_t TwoUnitDelta = 0xfc00;
constexpr std::int32_t ThreeUnitDelta = 0xffff;

constexpr int RemainingShift = 59;
constexpr std::uint64_t PositionMask = (std::uint64_t{1} << RemainingShift) - 1;
constexpr std::size_t TrieFields = offsetof(Icu::UCharsTrie, remainingMatchLength) + sizeof(std::int32_t);

constexpr std::size_t AppendCodeUnitSlot = 3;
constexpr std::size_t ReserveCapacitySlot = 6;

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

std::int32_t UnitAt(Position position, const char* caller) {
    char16_t unit = 0;
    Read(&unit, position, sizeof(unit), caller);
    return unit;
}

std::int32_t PairAt(Position position, const char* caller) {
    char16_t units[2] = {};
    Read(units, position, sizeof(units), caller);
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(units[0]) << 16 | units[1]);
}

std::int32_t ValueOf(std::int32_t node) {
    return IntermediateValue - (node >> 15);
}

std::int32_t NodeResult(std::int32_t node) {
    return node >= MinValueLead ? ValueOf(node) : NoValue;
}

std::int32_t ReadValue(Position position, std::int32_t lead, const char* caller) {
    if (lead < TwoUnitValue) return lead;
    if (lead < ThreeUnitValue) return (lead - TwoUnitValue) << 16 | UnitAt(position, caller);
    return PairAt(position, caller);
}

Position SkipValue(Position position, std::int32_t lead) {
    if (lead < TwoUnitValue) return position;
    return position + (lead < ThreeUnitValue ? 1 : 2);
}

Position SkipValue(Position position, const char* caller) {
    return SkipValue(position + 1, UnitAt(position, caller) & ValueMask);
}

std::int32_t ReadNodeValue(Position position, std::int32_t lead, const char* caller) {
    if (lead < TwoUnitNodeValue) return (lead >> 6) - 1;
    if (lead < ThreeUnitNodeValue) return ((lead & ThreeUnitNodeValue) - TwoUnitNodeValue) << 10 | UnitAt(position, caller);
    return PairAt(position, caller);
}

Position SkipNodeValue(Position position, std::int32_t lead) {
    if (lead < TwoUnitNodeValue) return position;
    return position + (lead < ThreeUnitNodeValue ? 1 : 2);
}

Position SkipDelta(Position position, const char* caller) {
    const auto lead = UnitAt(position++, caller);
    if (lead < TwoUnitDelta) return position;
    return position + (lead == ThreeUnitDelta ? 2 : 1);
}

Position JumpByDelta(Position position, const char* caller) {
    auto delta = UnitAt(position++, caller);
    if (delta < TwoUnitDelta) return position + delta;
    if (delta == ThreeUnitDelta) return position + 2 + PairAt(position, caller);
    delta = (delta - TwoUnitDelta) << 16 | UnitAt(position, caller);
    return position + 1 + delta;
}

class Trie {
public:
    Trie(const Icu::UCharsTrie* object, const char* function) : caller(function) { Read(&state, object, TrieFields, caller); }

    void Store(Icu::UCharsTrie* object) const {
        Write(&object->position, &state.position, TrieFields - offsetof(Icu::UCharsTrie, position), caller);
    }

    void Stop() { state.position = nullptr; }

    std::int32_t Current() const {
        if (!state.position) return NoMatch;
        return state.remainingMatchLength < 0 ? NodeResult(UnitAt(state.position, caller)) : NoValue;
    }

    std::int32_t First(std::int32_t unit) {
        state.remainingMatchLength = -1;
        return NextNode(state.units, unit);
    }

    std::int32_t Next(std::int32_t unit) {
        if (!state.position) return NoMatch;
        if (state.remainingMatchLength < 0) return NextNode(state.position, unit);
        if (unit != UnitAt(state.position, caller)) return Fail();
        ++state.position;
        --state.remainingMatchLength;
        return Current();
    }

    std::int32_t ForCodePoint(std::int32_t codePoint, std::int32_t (Trie::*step)(std::int32_t)) {
        if (codePoint <= 0xffff) return (this->*step)(codePoint);
        const auto lead = static_cast<char16_t>((codePoint >> 10) + 0xd7c0);
        const auto trail = static_cast<char16_t>((codePoint & 0x3ff) | 0xdc00);
        return (this->*step)(lead) & NoValue ? Next(trail) : NoMatch;
    }

    std::int32_t Next(Position text, std::int32_t length) {
        std::int32_t unit = 0;
        if (!Fetch(text, length, unit)) return Current();
        if (!state.position) return NoMatch;
        auto position = state.position;
        auto remaining = state.remainingMatchLength;
        for (;;) {
            while (remaining >= 0) {
                if (unit != UnitAt(position, caller)) return Fail();
                ++position;
                --remaining;
                if (!Fetch(text, length, unit)) {
                    state.remainingMatchLength = remaining;
                    state.position = position;
                    return Current();
                }
            }
            state.remainingMatchLength = remaining;
            auto node = UnitAt(position++, caller);
            for (;;) {
                if (node < MinLinearMatch) {
                    const auto result = Branch(position, node, unit);
                    if (result == NoMatch || !Fetch(text, length, unit)) return result;
                    if (result == FinalValue) return Fail();
                    position = state.position;
                    node = UnitAt(position++, caller);
                } else if (node < MinValueLead) {
                    remaining = node - MinLinearMatch;
                    break;
                } else if (node & ValueIsFinal) {
                    return Fail();
                } else {
                    position = SkipNodeValue(position, node);
                    node &= NodeTypeMask;
                }
            }
        }
    }

    std::int32_t NextNode(Position position, std::int32_t unit) {
        auto node = UnitAt(position++, caller);
        if (node >= MinValueLead) {
            if (node & ValueIsFinal) return Fail();
            position = SkipNodeValue(position, node);
            node &= NodeTypeMask;
        }
        if (node < MinLinearMatch) return Branch(position, node, unit);
        if (unit != UnitAt(position, caller)) return Fail();
        state.remainingMatchLength = node - MinLinearMatch - 1;
        state.position = position + 1;
        return Current();
    }

    std::int32_t Branch(Position position, std::int32_t length, std::int32_t unit) {
        if (length == 0) length = UnitAt(position++, caller);
        ++length;
        while (length > MaxLinearBranch) {
            if (unit < UnitAt(position++, caller)) {
                length >>= 1;
                position = JumpByDelta(position, caller);
            } else {
                length -= length >> 1;
                position = SkipDelta(position, caller);
            }
        }
        do {
            if (unit == UnitAt(position++, caller)) {
                auto node = UnitAt(position, caller);
                if (node & ValueIsFinal) {
                    state.position = position;
                    return FinalValue;
                }
                const auto delta = ReadValue(position + 1, node, caller);
                position = SkipValue(position + 1, node) + delta;
                node = UnitAt(position, caller);
                state.position = position;
                return NodeResult(node);
            }
            --length;
            position = SkipValue(position, caller);
        } while (length > 1);
        if (unit != UnitAt(position++, caller)) return Fail();
        const auto node = UnitAt(position, caller);
        state.position = position;
        return NodeResult(node);
    }

    const Icu::UCharsTrie& State() const { return state; }

private:
    std::int32_t Fail() {
        Stop();
        return NoMatch;
    }

    bool Fetch(Position& text, std::int32_t& length, std::int32_t& unit) const {
        if (length == 0) return false;
        unit = UnitAt(text++, caller);
        if (length > 0) --length;
        else if (unit == 0) return false;
        return true;
    }

    Icu::UCharsTrie state{};
    const char* caller;
};

template <typename Step>
std::int32_t Advance(Icu::UCharsTrie* self, const char* caller, Step step) {
    Trie trie(self, caller);
    const auto result = step(trie);
    trie.Store(self);
    return result;
}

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
        const auto node = UnitAt(position++, caller);
        const auto value = ReadValue(position, node & ValueMask, caller);
        position = SkipValue(position, node & ValueMask);
        if (!(node & ValueIsFinal ? unique.Accept(value) : FindUnique(position + value, unique, caller))) return nullptr;
    } while (--length > 1);
    return position + 1;
}

bool FindUnique(Position position, Unique& unique, const char* caller) {
    auto node = UnitAt(position++, caller);
    for (;;) {
        if (node < MinLinearMatch) {
            if (node == 0) node = UnitAt(position++, caller);
            position = FindUniqueInBranch(position, node + 1, unique, caller);
            if (!position) return false;
            node = UnitAt(position++, caller);
        } else if (node < MinValueLead) {
            position += node - MinLinearMatch + 1;
            node = UnitAt(position++, caller);
        } else if (node & ValueIsFinal) {
            return unique.Accept(ReadValue(position, node & ValueMask, caller));
        } else {
            if (!unique.Accept(ReadNodeValue(position, node, caller))) return false;
            position = SkipNodeValue(position, node);
            node &= NodeTypeMask;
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

template <typename Argument>
void CallAppendable(Icu::Appendable* output, std::size_t slot, Argument argument, const char* caller) {
    using Method = std::int8_t (APS5_VABI*)(Icu::Appendable*, Argument);
    const Method* vtable = nullptr;
    Read(&vtable, output, sizeof(vtable), caller);
    Method method = nullptr;
    Read(&method, vtable + slot, sizeof(method), caller);
    if (!method) NotImplemented_nid_no_patch(caller);
    method(output, argument);
}

void AppendUnit(Icu::Appendable* output, Position position, const char* caller) {
    CallAppendable(output, AppendCodeUnitSlot, static_cast<char16_t>(UnitAt(position, caller)), caller);
}

void AppendBranch(Position position, std::int32_t length, Icu::Appendable* output, const char* caller) {
    while (length > MaxLinearBranch) {
        ++position;
        AppendBranch(JumpByDelta(position, caller), length >> 1, output, caller);
        length -= length >> 1;
        position = SkipDelta(position, caller);
    }
    do {
        AppendUnit(output, position++, caller);
        position = SkipValue(position, caller);
    } while (--length > 1);
    AppendUnit(output, position, caller);
}

void Copy(Icu::UCharsTrie* self, const Icu::UCharsTrie* other, const char* caller) {
    auto value = Trie(other, caller).State();
    value.ownedArray = nullptr;
    Write(self, &value, TrieFields, caller);
}

void Destroy(const Icu::UCharsTrie* self, const char* caller) {
    void* owned = nullptr;
    Read(&owned, &self->ownedArray, sizeof(owned), caller);
    uprv_free_nid_postfix(owned);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix(Icu::UCharsTrie* self, const Icu::UCharsTrie* other) {
    Copy(self, other, __func__);
}

void APS5_VABI _ZN6icu_6810UCharsTrieC2ERKS0__nid_postfix(Icu::UCharsTrie* self, const Icu::UCharsTrie* other) {
    Copy(self, other, __func__);
}

void APS5_VABI _ZN6icu_6810UCharsTrieD1Ev_nid_postfix(Icu::UCharsTrie* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_6810UCharsTrieD2Ev_nid_postfix(Icu::UCharsTrie* self) {
    Destroy(self, __func__);
}

Icu::UCharsTrie* APS5_VABI _ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(Icu::UCharsTrie* self, std::uint64_t state) {
    auto value = Trie(self, __func__).State();
    value.position = reinterpret_cast<Position>(reinterpret_cast<std::uintptr_t>(value.units) + (state & PositionMask) * sizeof(char16_t));
    value.remainingMatchLength = static_cast<std::int32_t>(state >> RemainingShift) - 2;
    Write(&self->position, &value.position, TrieFields - offsetof(Icu::UCharsTrie, position), __func__);
    return self;
}

std::int32_t APS5_VABI _ZNK6icu_6810UCharsTrie7currentEv_nid_postfix(const Icu::UCharsTrie* self) {
    return Trie(self, __func__).Current();
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie5firstEi_nid_postfix(Icu::UCharsTrie* self, std::int32_t unit) {
    return Advance(self, __func__, [&](Trie& trie) { return trie.First(unit); });
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie17firstForCodePointEi_nid_postfix(Icu::UCharsTrie* self, std::int32_t codePoint) {
    return Advance(self, __func__, [&](Trie& trie) { return trie.ForCodePoint(codePoint, &Trie::First); });
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie4nextEi_nid_postfix(Icu::UCharsTrie* self, std::int32_t unit) {
    return Advance(self, __func__, [&](Trie& trie) { return trie.Next(unit); });
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie16nextForCodePointEi_nid_postfix(Icu::UCharsTrie* self, std::int32_t codePoint) {
    return Advance(self, __func__, [&](Trie& trie) { return trie.ForCodePoint(codePoint, &Trie::Next); });
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie4nextENS_14ConstChar16PtrEi_nid_postfix(Icu::UCharsTrie* self, const Icu::ConstChar16Ptr* text, std::int32_t length) {
    Icu::ConstChar16Ptr start{};
    Read(&start, text, sizeof(start), __func__);
    return Advance(self, __func__, [&](Trie& trie) { return trie.Next(start.pointer, length); });
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie8nextImplEPKDsi_nid_postfix(Icu::UCharsTrie* self, const char16_t* position, std::int32_t unit) {
    return Advance(self, __func__, [&](Trie& trie) { return trie.NextNode(position, unit); });
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie10branchNextEPKDsii_nid_postfix(Icu::UCharsTrie* self, const char16_t* position, std::int32_t length, std::int32_t unit) {
    return Advance(self, __func__, [&](Trie& trie) { return trie.Branch(position, length, unit); });
}

void APS5_VABI _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(Icu::UCharsTrie* self) {
    const Position stopped = nullptr;
    Write(&self->position, &stopped, sizeof(stopped), __func__);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(const char16_t* position, std::int32_t lead) {
    return ReadValue(position, lead, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(std::int32_t node) {
    return ValueOf(node);
}

const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(const char16_t* position) {
    return JumpByDelta(position, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6810UCharsTrie15findUniqueValueEPKDsaRi_nid_postfix(const char16_t* position, std::int8_t known, std::int32_t* value) {
    const char* caller = __func__;
    return WithUnique(known, value, caller, [&](Unique& unique) { return FindUnique(position, unique, caller); }) ? 1 : 0;
}

const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie25findUniqueValueFromBranchEPKDsiaRi_nid_postfix(const char16_t* position, std::int32_t length, std::int8_t known,
                                                                                                  std::int32_t* value) {
    const char* caller = __func__;
    return WithUnique(known, value, caller, [&](Unique& unique) { return FindUniqueInBranch(position, length, unique, caller); });
}

std::int32_t APS5_VABI _ZNK6icu_6810UCharsTrie13getNextUCharsERNS_10AppendableE_nid_postfix(const Icu::UCharsTrie* self, Icu::Appendable* output) {
    const auto state = Trie(self, __func__).State();
    auto position = state.position;
    if (!position) return 0;
    if (state.remainingMatchLength >= 0) {
        AppendUnit(output, position, __func__);
        return 1;
    }
    auto node = UnitAt(position++, __func__);
    if (node >= MinValueLead) {
        if (node & ValueIsFinal) return 0;
        position = SkipNodeValue(position, node);
        node &= NodeTypeMask;
    }
    if (node < MinLinearMatch) {
        if (node == 0) node = UnitAt(position++, __func__);
        CallAppendable(output, ReserveCapacitySlot, ++node, __func__);
        AppendBranch(position, node, output, __func__);
        return node;
    }
    AppendUnit(output, position, __func__);
    return 1;
}

void APS5_VABI _ZN6icu_6810UCharsTrie19getNextBranchUCharsEPKDsiRNS_10AppendableE_nid_postfix(const char16_t* position, std::int32_t length, Icu::Appendable* output) {
    AppendBranch(position, length, output, __func__);
}

}
