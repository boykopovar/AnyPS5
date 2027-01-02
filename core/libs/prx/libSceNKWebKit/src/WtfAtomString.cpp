/*
 * Copyright (C) 2004-2022 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Patrick Gansterer <paroga@paroga.com>
 * Copyright (C) 2012 Google Inc. All rights reserved.
 * Copyright (C) 2015 Yusuke Suzuki<utatane.tea@gmail.com>. All rights reserved.
 *
 * Derived from Source/WTF/wtf/text/AtomStringImpl.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

/*
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2013 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Patrick Gansterer <paroga@paroga.com>
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Derived from Source/WTF/wtf/text/AtomStringTable.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

/*
 * Copyright (C) 2004-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Patrick Gansterer <paroga@paroga.com>
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Derived from Source/WTF/wtf/text/AtomString.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include "prx/libSceNKWebKit/include/WtfAtomStringExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace NKWebKit {
void* Allocate(std::size_t size, std::size_t alignment = 16);
}

namespace NKWebKit::WtfAbi {

namespace {

char16_t UnitAt(const StringView& view, unsigned index) {
    if (view.is8Bit) return static_cast<const unsigned char*>(view.data)[index];
    return static_cast<const char16_t*>(view.data)[index];
}

StringView ViewOfImpl(const StringImpl* impl) {
    return {impl->data, impl->length, (impl->hashAndFlags & StringImplIs8Bit) != 0};
}

bool EqualUnits(const StringView& left, const StringView& right) {
    if (left.length != right.length) return false;
    if (left.is8Bit == right.is8Bit)
        return !left.length || !std::memcmp(left.data, right.data, left.length * (left.is8Bit ? sizeof(char) : sizeof(char16_t)));
    for (unsigned index = 0; index < left.length; ++index) {
        if (UnitAt(left, index) != UnitAt(right, index)) return false;
    }
    return true;
}

struct AtomHash {
    using is_transparent = void;

    std::size_t operator()(const StringView& view) const {
        std::size_t hash = 0xcbf29ce484222325u;
        for (unsigned index = 0; index < view.length; ++index) hash = (hash ^ UnitAt(view, index)) * 0x100000001b3u;
        return hash;
    }

    std::size_t operator()(const StringImpl* impl) const {
        return (*this)(ViewOfImpl(impl));
    }
};

struct AtomEqual {
    using is_transparent = void;

    bool operator()(const StringImpl* left, const StringImpl* right) const {
        return left == right || EqualUnits(ViewOfImpl(left), ViewOfImpl(right));
    }

    bool operator()(const StringView& left, const StringImpl* right) const {
        return EqualUnits(left, ViewOfImpl(right));
    }

    bool operator()(const StringImpl* left, const StringView& right) const {
        return EqualUnits(ViewOfImpl(left), right);
    }
};

struct HasTableEndedTag;
using HasTableEnded = HostThreadSlot<bool, HasTableEndedTag>;

class AtomTable {
public:
    AtomTable() = default;
    AtomTable(const AtomTable&) = delete;
    AtomTable& operator=(const AtomTable&) = delete;

    ~AtomTable() {
        for (auto released = takeReleasedAtoms(); !released.empty(); released = takeReleasedAtoms()) {
            for (StringImpl* impl : released) FreeStringImpl(impl);
        }
        unmarkAtoms();
        HasTableEnded::Set(true);
    }

    StringImpl* Find(const StringView& view) const {
        const auto found = atoms.find(view);
        return found == atoms.end() ? nullptr : *found;
    }

    void Sweep() {
        if (atoms.size() < sizeAtNextSweep) return;
        const std::vector<StringImpl*> released = takeReleasedAtoms();
        sizeAtNextSweep = std::max(MinimumSweepSize, atoms.size() * 2);
        for (StringImpl* impl : released) FreeStringImpl(impl);
    }

    void Insert(StringImpl* impl) {
        atoms.insert(impl);
        impl->hashAndFlags |= StringImplIsAtom;
    }

    bool Remove(StringImpl* impl) {
        const auto found = atoms.find(impl);
        if (found == atoms.end() || *found != impl) return false;
        atoms.erase(found);
        return true;
    }

private:
    static constexpr std::size_t MinimumSweepSize = 1024;

    std::vector<StringImpl*> takeReleasedAtoms() {
        std::vector<StringImpl*> released;
        std::erase_if(atoms, [&](StringImpl* impl) {
            if (std::atomic_ref(impl->refCount).load(std::memory_order_acquire)) return false;
            released.push_back(impl);
            return true;
        });
        return released;
    }

    void unmarkAtoms() {
        for (StringImpl* impl : atoms) impl->hashAndFlags &= ~StringImplIsAtom;
        atoms.clear();
    }

    std::size_t sizeAtNextSweep{MinimumSweepSize};
    std::unordered_set<StringImpl*, AtomHash, AtomEqual> atoms;
};

struct AtomTableTag;
struct LateAtomTableTag;
using LateAtomTable = HostThreadSlot<AtomTable*, LateAtomTableTag>;

AtomTable& CurrentAtomTable() {
    if (!HasTableEnded::Get()) return HostThreadLocal<AtomTable, AtomTableTag>();
    if (!LateAtomTable::Get()) LateAtomTable::Set(new AtomTable);
    return *LateAtomTable::Get();
}

String Retained(StringImpl* impl) {
    std::atomic_ref(impl->refCount).fetch_add(2, std::memory_order_acq_rel);
    return String(impl);
}

String InsertNewAtom(String string) {
    if (!(string.impl->hashAndFlags >> 8)) static_cast<void>(_ZNK3WTF10StringImpl12hashSlowCaseEv(string.impl));
    CurrentAtomTable().Insert(string.impl);
    return string;
}

template <typename TCreate>
String FindOrInsert(const StringView& view, TCreate create) {
    if (!view.length) return String(EmptyStringImpl());
    AtomTable& table = CurrentAtomTable();
    table.Sweep();
    if (StringImpl* existing = table.Find(view)) return Retained(existing);
    return InsertNewAtom(create());
}

unsigned LengthOf(std::size_t length) {
    if (length > std::numeric_limits<unsigned>::max()) throw std::length_error("WTF string exceeds maximum length");
    return static_cast<unsigned>(length);
}

String CopyOf(const StringView& view) {
    if (!view.is8Bit) return MakeString({static_cast<const char16_t*>(view.data), view.length});
    void* characters = nullptr;
    String copy(CreateUninitialized(view.length, true, characters));
    std::memcpy(characters, view.data, view.length);
    return copy;
}

String CreateWithoutCopying(const StringView& view) {
    void* storage = Allocate(sizeof(StringImpl));
    return String(new (storage) StringImpl{2, view.length, view.data, view.is8Bit ? StringImplIs8Bit : 0u});
}

StringView PartOf(StringView view, unsigned start, unsigned length) {
    view.data = static_cast<const char*>(view.data) + start * (view.is8Bit ? sizeof(char) : sizeof(char16_t));
    view.length = std::min(length, view.length - start);
    return view;
}

String AtomOfStatic(const StringImpl& string, const StringView& characters) {
    return FindOrInsert(characters, [&] { return CreateWithoutCopying(ViewOfImpl(&string)); });
}

String AtomOfString(const String& string, const StringView& characters) {
    if (string.impl->hashAndFlags & StringImplIsAtom) return string;
    if (string.impl->refCount & 1) return AtomOfStatic(*string.impl, characters);
    return FindOrInsert(characters, [&] { return string.impl->hashAndFlags & StringImplIsSymbol ? CopyOf(characters) : string; });
}

String AtomOfPart(const String& base, unsigned start, const StringView& characters) {
    const bool isSymbol = base.impl->hashAndFlags & StringImplIsSymbol;
    if (!isSymbol && characters.length == base.impl->length) return AtomOfString(base, characters);
    return FindOrInsert(characters, [&] { return isSymbol ? CopyOf(characters) : SubstringSharingImpl(base, start, characters.length); });
}

}  // namespace

String MakeString(std::u16string_view characters) {
    if (characters.empty()) return String(EmptyStringImpl());
    const bool is8Bit = std::all_of(characters.begin(), characters.end(), [](char16_t unit) { return unit <= 0xff; });
    void* data = nullptr;
    String result(CreateUninitialized(LengthOf(characters.size()), is8Bit, data));
    if (is8Bit) std::copy(characters.begin(), characters.end(), static_cast<unsigned char*>(data));
    else std::copy(characters.begin(), characters.end(), static_cast<char16_t*>(data));
    return result;
}

String AtomFrom(std::u16string_view characters) {
    const char16_t* data = characters.data() ? characters.data() : u"";
    return FindOrInsert({data, LengthOf(characters.size()), false}, [&] { return MakeString(characters); });
}

String AtomFrom(std::string_view latin1) {
    const StringView view{latin1.data() ? latin1.data() : "", LengthOf(latin1.size()), true};
    return FindOrInsert(view, [&] { return CopyOf(view); });
}

String AtomFrom(const String& string) {
    return string.impl ? AtomOfString(string, ViewOfImpl(string.impl)) : String();
}

String LookUpAtom(const StringView& view) {
    StringImpl* existing = CurrentAtomTable().Find(view);
    return existing ? Retained(existing) : String();
}

String AtomLowercase(const String& atom) {
    if (!atom.impl) return String();
    const String converted = _ZN3WTF10StringImpl23convertToASCIILowercaseEv(atom.impl);
    return converted.impl == atom.impl ? atom : AtomFrom(converted);
}

String AtomUppercase(const String& atom) {
    if (!atom.impl) return String();
    const String converted = _ZN3WTF10StringImpl23convertToASCIIUppercaseEv(atom.impl);
    return converted.impl == atom.impl ? atom : AtomFrom(converted);
}

void DestroyAtom(StringImpl* impl) {
    if (CurrentAtomTable().Remove(impl)) FreeStringImpl(impl);
    else std::atomic_ref(impl->refCount).fetch_sub(2, std::memory_order_acq_rel);
}

bool EqualStrings(const StringImpl* left, const StringImpl* right) {
    if (left == right) return true;
    return left && right && EqualUnits(ViewOfImpl(left), ViewOfImpl(right));
}

bool EqualsLiteral(const StringImpl* string, std::string_view literal) {
    return string && EqualUnits(ViewOfImpl(string), {literal.data(), static_cast<unsigned>(literal.size()), true});
}

bool EqualsIgnoringAsciiCase(const StringImpl* string, std::string_view lowercase) {
    if (!string || string->length != lowercase.size()) return false;
    const StringView view = ViewOfImpl(string);
    for (unsigned index = 0; index < view.length; ++index) {
        if (ToASCIILower(UnitAt(view, index)) != static_cast<unsigned char>(lowercase[index])) return false;
    }
    return true;
}

bool EqualsLettersIgnoringAsciiCase(const StringImpl* string, std::string_view lowercaseLetters) {
    return string && EqualLettersIgnoringASCIICase(ViewOfImpl(string), lowercaseLetters);
}

}  // namespace NKWebKit::WtfAbi

namespace {

using NKWebKit::WtfAbi::AtomString;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::StringView;

template <typename TObject>
TObject& Checked(TObject* pointer, const char* function) {
    if (!pointer) throw std::invalid_argument(std::string(function) + ": null string");
    alignas(TObject) unsigned char copy[sizeof(TObject)];
    const int savedErrno = errno;
    const bool isReadable = GuestCopyIn_nid_no_patch(copy, pointer, sizeof(TObject));
    errno = savedErrno;
    if (!isReadable) throw std::invalid_argument(std::string(function) + ": unreadable string");
    return *pointer;
}

class CheckedCharacters {
public:
    CheckedCharacters(const StringView& guest, const char* function) : characters{inlineCopy, guest.length, guest.is8Bit} {
        const std::size_t size = guest.length * (guest.is8Bit ? sizeof(char) : sizeof(char16_t));
        void* copy = inlineCopy;
        const int savedErrno = errno;
        bool isReadable = size <= sizeof(inlineCopy) || GuestReadable_nid_no_patch(guest.data, size);
        if (isReadable && size > sizeof(inlineCopy)) {
            heapCopy = std::make_unique_for_overwrite<std::byte[]>(size);
            characters.data = copy = heapCopy.get();
        }
        isReadable = isReadable && GuestCopyIn_nid_no_patch(copy, guest.data, size);
        errno = savedErrno;
        if (!isReadable) throw std::invalid_argument(std::string(function) + ": unreadable characters");
    }
    CheckedCharacters(const CheckedCharacters&) = delete;
    CheckedCharacters& operator=(const CheckedCharacters&) = delete;

    const StringView& View() const { return characters; }

private:
    char16_t inlineCopy[128];
    std::unique_ptr<std::byte[]> heapCopy;
    StringView characters;
};

String Borrowed(StringImpl& impl) {
    impl.refCount += 2;
    return String(&impl);
}

String AddStatic(const StringImpl& string, const char* function) {
    const CheckedCharacters copy(NKWebKit::WtfAbi::ViewOf(&string), function);
    return NKWebKit::WtfAbi::AtomOfStatic(string, copy.View());
}

const String& CheckedAtom(const AtomString* atom, const char* function) {
    const String& string = Checked(atom, function).string;
    if (string.impl) static_cast<void>(CheckedCharacters(NKWebKit::WtfAbi::ViewOf(&Checked(string.impl, function)), function));
    return string;
}

AtomString NumberAtom(const String& digits) {
    return AtomString{NKWebKit::WtfAbi::AtomFrom(digits)};
}

}  // namespace

extern "C" {

String APS5_VABI _ZN3WTF14AtomStringImpl3addEPKDsj(const char16_t* characters, unsigned length) {
    if (!characters) return String();
    const CheckedCharacters copy({characters, length, false}, __func__);
    return NKWebKit::WtfAbi::AtomFrom(std::u16string_view(static_cast<const char16_t*>(copy.View().data), length));
}

String APS5_VABI _ZN3WTF14AtomStringImpl3addEPKhj(const unsigned char* characters, unsigned length) {
    if (!characters) return String();
    const CheckedCharacters copy({characters, length, true}, __func__);
    return NKWebKit::WtfAbi::AtomFrom(std::string_view(static_cast<const char*>(copy.View().data), length));
}

String APS5_VABI _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(StringImpl* baseString, unsigned start, unsigned length) {
    if (!baseString) return String();
    StringImpl& base = Checked(baseString, __func__);
    if (!length || start >= base.length) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    const CheckedCharacters copy(NKWebKit::WtfAbi::PartOf(NKWebKit::WtfAbi::ViewOf(&base), start, length), __func__);
    return NKWebKit::WtfAbi::AtomOfPart(Borrowed(base), start, copy.View());
}

String APS5_VABI _ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(const StringImpl* string) {
    return AddStatic(Checked(string, __func__), __func__);
}

String APS5_VABI _ZN3WTF14AtomStringImpl10addLiteralEPKcj(const char* characters, unsigned length) {
    if (!characters && length) throw std::invalid_argument("WTF::AtomStringImpl::addLiteral: null characters");
    const StringImpl literal{1, length, characters, NKWebKit::WtfAbi::StringImplIs8Bit};
    return AddStatic(literal, __func__);
}

String APS5_VABI _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(StringImpl* string) {
    StringImpl& impl = Checked(string, __func__);
    if (!impl.length) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    const CheckedCharacters copy(NKWebKit::WtfAbi::ViewOf(&impl), __func__);
    return NKWebKit::WtfAbi::AtomOfString(Borrowed(impl), copy.View());
}

String APS5_VABI _ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(StringImpl* string) {
    const StringImpl& impl = Checked(string, __func__);
    if (!impl.length) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    return NKWebKit::WtfAbi::LookUpAtom(CheckedCharacters(NKWebKit::WtfAbi::ViewOf(&impl), __func__).View());
}

String APS5_VABI _ZN3WTF14AtomStringImpl6lookUpEPKDsj(const char16_t* characters, unsigned length) {
    return NKWebKit::WtfAbi::LookUpAtom(CheckedCharacters({characters, length, false}, __func__).View());
}

String APS5_VABI _ZN3WTF14AtomStringImpl6lookUpEPKhj(const unsigned char* characters, unsigned length) {
    return NKWebKit::WtfAbi::LookUpAtom(CheckedCharacters({characters, length, true}, __func__).View());
}

AtomString APS5_VABI _ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(const char* start, const char* end) {
    if (!start) throw std::invalid_argument("WTF::AtomString::fromUTF8Internal: null characters");
    if (!end) return AtomString{NKWebKit::WtfAbi::AtomFrom(_ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(start)))};
    const std::uintptr_t length = reinterpret_cast<std::uintptr_t>(end) - reinterpret_cast<std::uintptr_t>(start);
    if (length > std::numeric_limits<int>::max()) throw std::length_error("WTF::AtomString::fromUTF8Internal: too many characters");
    const CheckedCharacters copy({start, static_cast<unsigned>(length), true}, __func__);
    return AtomString{NKWebKit::WtfAbi::AtomFrom(_ZN3WTF6String8fromUTF8EPKhm(static_cast<const unsigned char*>(copy.View().data), length))};
}

AtomString APS5_VABI _ZN3WTF10AtomString6numberEi(int number) {
    return NumberAtom(_ZN3WTF6String6numberEi(number));
}

AtomString APS5_VABI _ZN3WTF10AtomString6numberEj(unsigned number) {
    return NumberAtom(_ZN3WTF6String6numberEj(number));
}

AtomString APS5_VABI _ZN3WTF10AtomString6numberEm(std::uint64_t number) {
    return NumberAtom(_ZN3WTF6String6numberEm(number));
}

AtomString APS5_VABI _ZN3WTF10AtomString6numberEy(unsigned long long number) {
    return NumberAtom(_ZN3WTF6String6numberEy(number));
}

AtomString APS5_VABI _ZNK3WTF10AtomString23convertToASCIILowercaseEv(const AtomString* self) {
    return AtomString{NKWebKit::WtfAbi::AtomLowercase(CheckedAtom(self, __func__))};
}

AtomString APS5_VABI _ZNK3WTF10AtomString23convertToASCIIUppercaseEv(const AtomString* self) {
    return AtomString{NKWebKit::WtfAbi::AtomUppercase(CheckedAtom(self, __func__))};
}

}
