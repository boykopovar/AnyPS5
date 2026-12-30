// Derived from the following files of icu4c/source/common@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/bytestrie.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/bytestrie.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ucharstrie.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/ucharstrie.h
//
// The notice of bytestrie.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   *******************************************************************************
//   *   Copyright (C) 2010-2011, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   *******************************************************************************
//
// The notice of bytestrie.h, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   *******************************************************************************
//   *   Copyright (C) 2010-2012, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   *******************************************************************************
//
// The notice of ucharstrie.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   *******************************************************************************
//   *   Copyright (C) 2010-2011, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   *******************************************************************************
//
// The notice of ucharstrie.h, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   *******************************************************************************
//   *   Copyright (C) 2010-2012, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   *******************************************************************************

#include "prx/libSceIcu/StringTrieObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/GuestByteSink.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace {

constexpr std::int32_t NoMatch = 0;
constexpr std::int32_t NoValue = 1;
constexpr std::int32_t FinalValue = 2;
constexpr std::int32_t IntermediateValue = 3;
constexpr std::int32_t MaxBranchLinearSubNodeLength = 5;
constexpr std::int32_t State64RemainingShift = 59;
constexpr std::uint64_t State64PositionMask = (std::uint64_t{1} << State64RemainingShift) - 1u;

template<typename Value>
Value Get(const Value* source, const char* function) {
    Value value;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) GuestFault_nid_no_patch(function);
    return value;
}

template<typename Value>
void Put(Value* destination, Value value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) GuestFault_nid_no_patch(function);
}

template<typename Unit>
std::int32_t Take(const Unit*& position, const char* function) {
    return Get(position++, function);
}

struct AppendableMethods {
    std::uintptr_t destructors[2];
    std::uintptr_t getDynamicClassId;
    std::int8_t (APS5_VABI* appendCodeUnit)(Icu::GuestAppendable*, char16_t);
    std::uintptr_t appendCodePoint;
    std::uintptr_t appendString;
    std::int8_t (APS5_VABI* reserveAppendCapacity)(Icu::GuestAppendable*, std::int32_t);
};

AppendableMethods MethodsOf(Icu::GuestAppendable* output, const char* function) {
    return Get(Get(reinterpret_cast<const AppendableMethods* const*>(output), function), function);
}

struct BytesFormat {
    using Unit = std::uint8_t;
    using Output = Icu::LocaleByteSink;
    static constexpr std::int32_t MinLinearMatch = 0x10;
    static constexpr std::int32_t MinValueLead = 0x20;

    static bool IsFinal(std::int32_t node) { return (node & 1) != 0; }

    static std::int32_t ReadLead(const Unit* position, std::int32_t lead, const char* function) {
        if (lead < 0x51) return lead - 0x10;
        if (lead < 0x6c) return ((lead - 0x51) << 8) | Take(position, function);
        std::uint32_t value = lead < 0x7e ? static_cast<std::uint32_t>(lead - 0x6c) : 0u;
        for (std::int32_t bytes = lead < 0x7e ? 2 : lead == 0x7e ? 3 : 4; bytes > 0; --bytes) value = (value << 8) | static_cast<std::uint32_t>(Take(position, function));
        return static_cast<std::int32_t>(value);
    }

    static std::int32_t ReadBranchValue(const Unit* position, std::int32_t node, const char* function) { return ReadLead(position, node >> 1, function); }
    static std::int32_t ReadNodeValue(const Unit* position, std::int32_t node, const char* function) { return ReadLead(position, node >> 1, function); }

    static const Unit* SkipValue(const Unit* position, std::int32_t node) {
        if (node < 0xa2) return position;
        if (node < 0xd8) return position + 1;
        if (node < 0xfc) return position + 2;
        return position + 3 + ((node >> 1) & 1);
    }

    static std::int32_t AfterNodeValue(const Unit*& position, std::int32_t node, const char* function) {
        position = SkipValue(position, node);
        return Take(position, function);
    }

    static const Unit* JumpByDelta(const Unit* position, const char* function) {
        const auto lead = Take(position, function);
        if (lead < 0xc0) return position + lead;
        std::uint32_t delta = lead < 0xf0 ? static_cast<std::uint32_t>(lead - 0xc0) : lead < 0xfe ? static_cast<std::uint32_t>(lead - 0xf0) : 0u;
        for (std::int32_t bytes = lead < 0xf0 ? 1 : lead < 0xfe ? 2 : lead == 0xfe ? 3 : 4; bytes > 0; --bytes) delta = (delta << 8) | static_cast<std::uint32_t>(Take(position, function));
        return position + static_cast<std::int32_t>(delta);
    }

    static const Unit* SkipDelta(const Unit* position, const char* function) {
        const auto lead = Take(position, function);
        if (lead < 0xc0) return position;
        if (lead < 0xf0) return position + 1;
        if (lead < 0xfe) return position + 2;
        return position + 3 + (lead & 1);
    }

    static void Reserve(Output*, std::int32_t, const char*) {}

    static void Append(Output* output, std::int32_t unit, const char* function) {
        const auto byte = static_cast<char>(unit);
        Icu::AppendGuestSink(output, std::string_view(&byte, 1), function);
    }
};

struct UCharsFormat {
    using Unit = char16_t;
    using Output = Icu::GuestAppendable;
    static constexpr std::int32_t MinLinearMatch = 0x30;
    static constexpr std::int32_t MinValueLead = 0x40;

    static bool IsFinal(std::int32_t node) { return (node & 0x8000) != 0; }

    static std::int32_t ReadPair(const Unit* position, std::uint32_t high, const char* function) {
        return static_cast<std::int32_t>((high << 16) | static_cast<std::uint32_t>(Take(position, function)));
    }

    static std::int32_t ReadLead(const Unit* position, std::int32_t lead, const char* function) {
        if (lead < 0x4000) return lead;
        if (lead < 0x7fff) return ReadPair(position, static_cast<std::uint32_t>(lead - 0x4000), function);
        const auto high = static_cast<std::uint32_t>(Take(position, function));
        return ReadPair(position, high, function);
    }

    static std::int32_t ReadBranchValue(const Unit* position, std::int32_t node, const char* function) { return ReadLead(position, node & 0x7fff, function); }

    static std::int32_t ReadNodeValue(const Unit* position, std::int32_t node, const char* function) {
        if (IsFinal(node)) return ReadLead(position, node & 0x7fff, function);
        if (node < 0x4040) return (node >> 6) - 1;
        if (node < 0x7fc0) return ((node & 0x7fc0) - 0x4040) << 10 | Take(position, function);
        const auto high = static_cast<std::uint32_t>(Take(position, function));
        return ReadPair(position, high, function);
    }

    static const Unit* SkipValue(const Unit* position, std::int32_t node) {
        const auto lead = node & 0x7fff;
        return lead < 0x4000 ? position : position + (lead < 0x7fff ? 1 : 2);
    }

    static std::int32_t AfterNodeValue(const Unit*& position, std::int32_t node, const char*) {
        if (node >= 0x4040) position += node < 0x7fc0 ? 1 : 2;
        return node & 0x3f;
    }

    static const Unit* JumpByDelta(const Unit* position, const char* function) {
        const auto lead = Take(position, function);
        if (lead < 0xfc00) return position + lead;
        if (lead != 0xffff) {
            const auto delta = ReadPair(position, static_cast<std::uint32_t>(lead - 0xfc00), function);
            return position + 1 + delta;
        }
        const auto high = static_cast<std::uint32_t>(Take(position, function));
        const auto delta = ReadPair(position, high, function);
        return position + 1 + delta;
    }

    static const Unit* SkipDelta(const Unit* position, const char* function) {
        const auto lead = Take(position, function);
        return lead < 0xfc00 ? position : position + (lead == 0xffff ? 2 : 1);
    }

    static void Reserve(Output* output, std::int32_t units, const char* function) {
        const auto reserveAppendCapacity = MethodsOf(output, function).reserveAppendCapacity;
        if (reserveAppendCapacity == nullptr) GuestFault_nid_no_patch(function);
        reserveAppendCapacity(output, units);
    }

    static void Append(Output* output, std::int32_t unit, const char* function) {
        const auto appendCodeUnit = MethodsOf(output, function).appendCodeUnit;
        if (appendCodeUnit == nullptr) GuestFault_nid_no_patch(function);
        appendCodeUnit(output, static_cast<char16_t>(unit));
    }
};

template<typename Format>
class Trie {
public:
    using Unit = typename Format::Unit;
    using Object = Icu::StringTrieObject<Unit>;
    using Output = typename Format::Output;

    static std::int32_t ValueResult(std::int32_t node) { return Format::IsFinal(node) ? FinalValue : IntermediateValue; }

    static void Construct(Object* self, void* owned, const void* units, const char* function) {
        const auto* const first = static_cast<const Unit*>(units);
        Initialize(self, owned, first, first, -1, function);
    }

    static void CopyConstruct(Object* self, const Object* other, const char* function) {
        const auto* const units = Get(&other->units, function);
        const auto* const position = Get(&other->position, function);
        Initialize(self, nullptr, units, position, Get(&other->remaining, function), function);
    }

    static void Destroy(Object* self, const char* function) { IcuReleaseMemory_nid_no_patch(Get(&self->owned, function)); }

    static std::uint64_t State(const Object* self, const char* function) {
        const auto remaining = std::int64_t{Get(&self->remaining, function)} + 2;
        const auto position = reinterpret_cast<std::uintptr_t>(Get(&self->position, function));
        const auto units = reinterpret_cast<std::uintptr_t>(Get(&self->units, function));
        return (static_cast<std::uint64_t>(remaining) << State64RemainingShift) | static_cast<std::uint64_t>(static_cast<std::int64_t>(position - units) / static_cast<std::int64_t>(sizeof(Unit)));
    }

    static Object* Restore(Object* self, std::uint64_t state, const char* function) {
        Put(&self->remaining, static_cast<std::int32_t>(state >> State64RemainingShift) - 2, function);
        const auto units = reinterpret_cast<std::uintptr_t>(Get(&self->units, function));
        Put(&self->position, reinterpret_cast<const Unit*>(units + (state & State64PositionMask) * sizeof(Unit)), function);
        return self;
    }

    static void Stop(Object* self, const char* function) { Put(&self->position, static_cast<const Unit*>(nullptr), function); }

    static std::int32_t Current(const Object* self, const char* function) {
        const auto* const position = Get(&self->position, function);
        if (position == nullptr) return NoMatch;
        return Get(&self->remaining, function) < 0 ? ResultAt(position, function) : NoValue;
    }

    static std::int32_t First(Object* self, std::int32_t unit, const char* function) {
        Put(&self->remaining, -1, function);
        return NextNode(self, Get(&self->units, function), unit, function);
    }

    static std::int32_t Next(Object* self, std::int32_t unit, const char* function) {
        const auto* position = Get(&self->position, function);
        if (position == nullptr) return NoMatch;
        const auto remaining = Get(&self->remaining, function);
        if (remaining < 0) return NextNode(self, position, unit, function);
        if (unit != Take(position, function)) return Mismatch(self, function);
        return Matched(self, position, remaining - 1, function);
    }

    static std::int32_t NextNode(Object* self, const Unit* position, std::int32_t unit, const char* function) {
        auto node = Take(position, function);
        for (;;) {
            if (node < Format::MinLinearMatch) return Branch(self, position, node, unit, function);
            if (node < Format::MinValueLead) {
                if (unit != Take(position, function)) return Mismatch(self, function);
                return Matched(self, position, node - Format::MinLinearMatch - 1, function);
            }
            if (Format::IsFinal(node)) return Mismatch(self, function);
            node = Format::AfterNodeValue(position, node, function);
        }
    }

    static std::int32_t Branch(Object* self, const Unit* position, std::int32_t length, std::int32_t unit, const char* function) {
        if (length == 0) length = Take(position, function);
        ++length;
        while (length > MaxBranchLinearSubNodeLength) {
            if (unit < Take(position, function)) {
                length >>= 1;
                position = Format::JumpByDelta(position, function);
            } else {
                length -= length >> 1;
                position = Format::SkipDelta(position, function);
            }
        }
        do {
            if (unit == Take(position, function)) {
                const auto node = Get(position, function);
                std::int32_t result = FinalValue;
                if (!Format::IsFinal(node)) {
                    ++position;
                    const auto delta = Format::ReadBranchValue(position, node, function);
                    position = Format::SkipValue(position, node) + delta;
                    result = ResultAt(position, function);
                }
                Put(&self->position, position, function);
                return result;
            }
            --length;
            const auto node = Take(position, function);
            position = Format::SkipValue(position, node);
        } while (length > 1);
        if (unit != Take(position, function)) return Mismatch(self, function);
        Put(&self->position, position, function);
        return ResultAt(position, function);
    }

    template<typename Character>
    static std::int32_t NextText(Object* self, const Character* text, std::int32_t length, const char* function) {
        const bool terminated = length < 0;
        std::int32_t unit = 0;
        const auto take = [&] {
            if (terminated) {
                unit = Get(text++, function);
                return unit != 0;
            }
            if (length == 0) return false;
            --length;
            unit = Get(text++, function);
            return true;
        };
        if (terminated ? Get(text, function) == 0 : length == 0) return Current(self, function);
        const auto* position = Get(&self->position, function);
        if (position == nullptr) return NoMatch;
        auto remaining = Get(&self->remaining, function);
        for (;;) {
            for (;;) {
                if (!take()) return Matched(self, position, remaining, function);
                if (remaining < 0) break;
                if (unit != Get(position, function)) return Mismatch(self, function);
                ++position;
                --remaining;
            }
            Put(&self->remaining, remaining, function);
            auto node = Take(position, function);
            for (;;) {
                if (node < Format::MinLinearMatch) {
                    const auto result = Branch(self, position, node, unit, function);
                    if (result == NoMatch) return NoMatch;
                    if (!take()) return result;
                    if (result == FinalValue) return Mismatch(self, function);
                    position = Get(&self->position, function);
                    node = Take(position, function);
                } else if (node < Format::MinValueLead) {
                    if (unit != Get(position, function)) return Mismatch(self, function);
                    ++position;
                    remaining = node - Format::MinLinearMatch - 1;
                    break;
                } else if (Format::IsFinal(node)) {
                    return Mismatch(self, function);
                } else {
                    node = Format::AfterNodeValue(position, node, function);
                }
            }
        }
    }

    static bool MergeValue(std::int32_t value, bool have, std::int32_t* unique, const char* function) {
        if (have) return value == Get(unique, function);
        Put(unique, value, function);
        return true;
    }

    static const Unit* UniqueInBranch(const Unit* position, std::int32_t length, bool have, std::int32_t* unique, const char* function) {
        while (length > MaxBranchLinearSubNodeLength) {
            ++position;
            if (UniqueInBranch(Format::JumpByDelta(position, function), length >> 1, have, unique, function) == nullptr) return nullptr;
            length -= length >> 1;
            position = Format::SkipDelta(position, function);
        }
        do {
            ++position;
            const auto node = Take(position, function);
            const auto value = Format::ReadBranchValue(position, node, function);
            position = Format::SkipValue(position, node);
            if (Format::IsFinal(node) ? !MergeValue(value, have, unique, function) : !Unique(position + value, have, unique, function)) return nullptr;
            have = true;
        } while (--length > 1);
        return position + 1;
    }

    static bool Unique(const Unit* position, bool have, std::int32_t* unique, const char* function) {
        auto node = Take(position, function);
        for (;;) {
            if (node < Format::MinLinearMatch) {
                if (node == 0) node = Take(position, function);
                position = UniqueInBranch(position, node + 1, have, unique, function);
                if (position == nullptr) return false;
                have = true;
                node = Take(position, function);
            } else if (node < Format::MinValueLead) {
                position += node - Format::MinLinearMatch + 1;
                node = Take(position, function);
            } else {
                if (!MergeValue(Format::ReadNodeValue(position, node, function), have, unique, function)) return false;
                have = true;
                if (Format::IsFinal(node)) return true;
                node = Format::AfterNodeValue(position, node, function);
            }
        }
    }

    static std::int32_t NextUnits(const Object* self, Output* output, const char* function) {
        const auto* position = Get(&self->position, function);
        if (position == nullptr) return 0;
        if (Get(&self->remaining, function) < 0) {
            auto node = Take(position, function);
            if (node >= Format::MinValueLead) {
                if (Format::IsFinal(node)) return 0;
                node = Format::AfterNodeValue(position, node, function);
            }
            if (node < Format::MinLinearMatch) {
                if (node == 0) node = Take(position, function);
                Format::Reserve(output, ++node, function);
                BranchUnits(position, node, output, function);
                return node;
            }
        }
        Format::Append(output, Get(position, function), function);
        return 1;
    }

    static void BranchUnits(const Unit* position, std::int32_t length, Output* output, const char* function) {
        while (length > MaxBranchLinearSubNodeLength) {
            ++position;
            BranchUnits(Format::JumpByDelta(position, function), length >> 1, output, function);
            length -= length >> 1;
            position = Format::SkipDelta(position, function);
        }
        do {
            Format::Append(output, Take(position, function), function);
            const auto node = Take(position, function);
            position = Format::SkipValue(position, node);
        } while (--length > 1);
        Format::Append(output, Get(position, function), function);
    }

private:
    static void Initialize(Object* self, void* owned, const Unit* units, const Unit* position, std::int32_t remaining, const char* function) {
        Put(&self->owned, owned, function);
        Put(&self->units, units, function);
        Put(&self->position, position, function);
        Put(&self->remaining, remaining, function);
    }

    static std::int32_t ResultAt(const Unit* position, const char* function) {
        const std::int32_t node = Get(position, function);
        return node >= Format::MinValueLead ? ValueResult(node) : NoValue;
    }

    static std::int32_t Matched(Object* self, const Unit* position, std::int32_t remaining, const char* function) {
        Put(&self->remaining, remaining, function);
        Put(&self->position, position, function);
        return remaining < 0 ? ResultAt(position, function) : NoValue;
    }

    static std::int32_t Mismatch(Object* self, const char* function) {
        Stop(self, function);
        return NoMatch;
    }
};

using Bytes = Trie<BytesFormat>;
using UChars = Trie<UCharsFormat>;

std::int32_t ByteOf(std::int32_t unit) {
    return unit < 0 ? unit + 0x100 : unit;
}

std::int32_t Lead(std::int32_t codePoint) {
    return static_cast<char16_t>((codePoint >> 10) + 0xd7c0);
}

std::int32_t Trail(std::int32_t codePoint) {
    return static_cast<char16_t>((codePoint & 0x3ff) | 0xdc00);
}

bool HasNext(std::int32_t result) {
    return (result & 1) != 0;
}

}

extern "C" {

void APS5_VABI _ZN6icu_689BytesTrieC1EPKv_nid_postfix(Icu::BytesTrieObject* self, const void* units) {
    Bytes::Construct(self, nullptr, units, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieC2EPvPKv_nid_postfix(Icu::BytesTrieObject* self, void* owned, const void* units) {
    Bytes::Construct(self, owned, units, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(Icu::BytesTrieObject* self, const Icu::BytesTrieObject* other) {
    Bytes::CopyConstruct(self, other, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieD1Ev_nid_postfix(Icu::BytesTrieObject* self) {
    Bytes::Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieD2Ev_nid_postfix(Icu::BytesTrieObject* self) {
    Bytes::Destroy(self, __func__);
}

std::uint64_t APS5_VABI _ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(const Icu::BytesTrieObject* self) {
    return Bytes::State(self, __func__);
}

Icu::BytesTrieObject* APS5_VABI _ZN6icu_689BytesTrie14resetToState64Em_nid_postfix(Icu::BytesTrieObject* self, std::uint64_t state) {
    return Bytes::Restore(self, state, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_689BytesTrie7currentEv_nid_postfix(const Icu::BytesTrieObject* self) {
    return Bytes::Current(self, __func__);
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie5firstEi_nid_postfix(Icu::BytesTrieObject* self, std::int32_t unit) {
    return Bytes::First(self, ByteOf(unit), __func__);
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie4nextEi_nid_postfix(Icu::BytesTrieObject* self, std::int32_t unit) {
    return Bytes::Next(self, ByteOf(unit), __func__);
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie4nextEPKci_nid_postfix(Icu::BytesTrieObject* self, const char* text, std::int32_t length) {
    return Bytes::NextText(self, text, length, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_689BytesTrie12getNextBytesERNS_8ByteSinkE_nid_postfix(const Icu::BytesTrieObject* self, Icu::LocaleByteSink* sink) {
    return Bytes::NextUnits(self, sink, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrie4stopEv_nid_postfix(Icu::BytesTrieObject* self) {
    Bytes::Stop(self, __func__);
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie9readValueEPKhi_nid_postfix(const std::uint8_t* position, std::int32_t lead) {
    return BytesFormat::ReadLead(position, lead, __func__);
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipValueEPKhi_nid_postfix(const std::uint8_t* position, std::int32_t lead) {
    return BytesFormat::SkipValue(position, lead);
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie11jumpByDeltaEPKh_nid_postfix(const std::uint8_t* position) {
    return BytesFormat::JumpByDelta(position, __func__);
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(const std::uint8_t* position) {
    return BytesFormat::SkipDelta(position, __func__);
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie10branchNextEPKhii_nid_postfix(Icu::BytesTrieObject* self, const std::uint8_t* position, std::int32_t length, std::int32_t unit) {
    return Bytes::Branch(self, position, length, unit, __func__);
}

std::int32_t APS5_VABI _ZN6icu_689BytesTrie8nextImplEPKhi_nid_postfix(Icu::BytesTrieObject* self, const std::uint8_t* position, std::int32_t unit) {
    return Bytes::NextNode(self, position, unit, __func__);
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie25findUniqueValueFromBranchEPKhiaRi_nid_postfix(const std::uint8_t* position, std::int32_t length, std::int8_t haveUniqueValue, std::int32_t* uniqueValue) {
    return Bytes::UniqueInBranch(position, length, haveUniqueValue != 0, uniqueValue, __func__);
}

std::int8_t APS5_VABI _ZN6icu_689BytesTrie15findUniqueValueEPKhaRi_nid_postfix(const std::uint8_t* position, std::int8_t haveUniqueValue, std::int32_t* uniqueValue) {
    return Bytes::Unique(position, haveUniqueValue != 0, uniqueValue, __func__) ? 1 : 0;
}

void APS5_VABI _ZN6icu_689BytesTrie18getNextBranchBytesEPKhiRNS_8ByteSinkE_nid_postfix(const std::uint8_t* position, std::int32_t length, Icu::LocaleByteSink* sink) {
    Bytes::BranchUnits(position, length, sink, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrie6appendERNS_8ByteSinkEi_nid_postfix(Icu::LocaleByteSink* sink, std::int32_t unit) {
    BytesFormat::Append(sink, unit, __func__);
}

Icu::BytesTrieIteratorObject* APS5_VABI _ZN6icu_689BytesTrie8IteratoraSERKS1__nid_postfix(Icu::BytesTrieIteratorObject* self, const Icu::BytesTrieIteratorObject* other) {
    const auto fields = Get(other, __func__);
    Put(self, fields, __func__);
    return self;
}

void APS5_VABI _ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix(Icu::UCharsTrieObject* self, const Icu::UCharsTrieObject* other) {
    UChars::CopyConstruct(self, other, __func__);
}

void APS5_VABI _ZN6icu_6810UCharsTrieC2ERKS0__nid_postfix(Icu::UCharsTrieObject* self, const Icu::UCharsTrieObject* other) {
    UChars::CopyConstruct(self, other, __func__);
}

void APS5_VABI _ZN6icu_6810UCharsTrieD1Ev_nid_postfix(Icu::UCharsTrieObject* self) {
    UChars::Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_6810UCharsTrieD2Ev_nid_postfix(Icu::UCharsTrieObject* self) {
    UChars::Destroy(self, __func__);
}

Icu::UCharsTrieObject* APS5_VABI _ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(Icu::UCharsTrieObject* self, std::uint64_t state) {
    return UChars::Restore(self, state, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6810UCharsTrie7currentEv_nid_postfix(const Icu::UCharsTrieObject* self) {
    return UChars::Current(self, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie5firstEi_nid_postfix(Icu::UCharsTrieObject* self, std::int32_t unit) {
    return UChars::First(self, unit, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie17firstForCodePointEi_nid_postfix(Icu::UCharsTrieObject* self, std::int32_t codePoint) {
    if (codePoint <= 0xffff) return UChars::First(self, codePoint, __func__);
    return HasNext(UChars::First(self, Lead(codePoint), __func__)) ? UChars::Next(self, Trail(codePoint), __func__) : NoMatch;
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie4nextEi_nid_postfix(Icu::UCharsTrieObject* self, std::int32_t unit) {
    return UChars::Next(self, unit, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie16nextForCodePointEi_nid_postfix(Icu::UCharsTrieObject* self, std::int32_t codePoint) {
    if (codePoint <= 0xffff) return UChars::Next(self, codePoint, __func__);
    return HasNext(UChars::Next(self, Lead(codePoint), __func__)) ? UChars::Next(self, Trail(codePoint), __func__) : NoMatch;
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie4nextENS_14ConstChar16PtrEi_nid_postfix(Icu::UCharsTrieObject* self, const char16_t* const* text, std::int32_t length) {
    return UChars::NextText(self, Get(text, __func__), length, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6810UCharsTrie13getNextUCharsERNS_10AppendableE_nid_postfix(const Icu::UCharsTrieObject* self, Icu::GuestAppendable* output) {
    return UChars::NextUnits(self, output, __func__);
}

void APS5_VABI _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(Icu::UCharsTrieObject* self) {
    UChars::Stop(self, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(const char16_t* position, std::int32_t lead) {
    return UCharsFormat::ReadLead(position, lead, __func__);
}

const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(const char16_t* position) {
    return UCharsFormat::JumpByDelta(position, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(std::int32_t node) {
    return UChars::ValueResult(node);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie10branchNextEPKDsii_nid_postfix(Icu::UCharsTrieObject* self, const char16_t* position, std::int32_t length, std::int32_t unit) {
    return UChars::Branch(self, position, length, unit, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie8nextImplEPKDsi_nid_postfix(Icu::UCharsTrieObject* self, const char16_t* position, std::int32_t unit) {
    return UChars::NextNode(self, position, unit, __func__);
}

const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie25findUniqueValueFromBranchEPKDsiaRi_nid_postfix(const char16_t* position, std::int32_t length, std::int8_t haveUniqueValue, std::int32_t* uniqueValue) {
    return UChars::UniqueInBranch(position, length, haveUniqueValue != 0, uniqueValue, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6810UCharsTrie15findUniqueValueEPKDsaRi_nid_postfix(const char16_t* position, std::int8_t haveUniqueValue, std::int32_t* uniqueValue) {
    return UChars::Unique(position, haveUniqueValue != 0, uniqueValue, __func__) ? 1 : 0;
}

void APS5_VABI _ZN6icu_6810UCharsTrie19getNextBranchUCharsEPKDsiRNS_10AppendableE_nid_postfix(const char16_t* position, std::int32_t length, Icu::GuestAppendable* output) {
    UChars::BranchUnits(position, length, output, __func__);
}

const void* APS5_VABI _ZNK6icu_6810UCharsTrie8Iterator9getStringEv_nid_postfix(const Icu::UCharsTrieIteratorObject* self) {
    return self->string;
}

}
