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
#include "prx/libSceNKWebKit/include/WtfAtomStringExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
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

class AtomTable {
public:
    AtomTable() = default;
    AtomTable(const AtomTable&) = delete;
    AtomTable& operator=(const AtomTable&) = delete;

    ~AtomTable() {
        const std::vector<StringImpl*> released = takeReleasedAtoms();
        unmarkAtoms();
        for (StringImpl* impl : released) FreeStringImpl(impl);
        unmarkAtoms();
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

AtomTable& CurrentAtomTable() {
    return HostThreadLocal<AtomTable, AtomTableTag>();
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

String CopyLatin1(const StringView& view) {
    void* characters = nullptr;
    String copy(CreateUninitialized(view.length, true, characters));
    std::memcpy(characters, view.data, view.length);
    return copy;
}

String CreateWithoutCopying(const StringView& view) {
    void* storage = Allocate(sizeof(StringImpl));
    return String(new (storage) StringImpl{2, view.length, view.data, view.is8Bit ? StringImplIs8Bit : 0u});
}

}  // namespace

String MakeString(std::u16string_view characters) {
    if (characters.empty()) return String(EmptyStringImpl());
    const bool is8Bit = std::all_of(characters.begin(), characters.end(), [](char16_t unit) { return unit <= 0xff; });
    void* data = nullptr;
    String result(CreateUninitialized(static_cast<unsigned>(characters.size()), is8Bit, data));
    if (is8Bit) std::copy(characters.begin(), characters.end(), static_cast<unsigned char*>(data));
    else std::copy(characters.begin(), characters.end(), static_cast<char16_t*>(data));
    return result;
}

String AtomFrom(std::u16string_view characters) {
    const char16_t* data = characters.data() ? characters.data() : u"";
    return FindOrInsert({data, static_cast<unsigned>(characters.size()), false}, [&] { return MakeString(characters); });
}

String AtomFrom(std::string_view latin1) {
    const StringView view{latin1.data() ? latin1.data() : "", static_cast<unsigned>(latin1.size()), true};
    return FindOrInsert(view, [&] { return CopyLatin1(view); });
}

String AtomFromStatic(const StringImpl& string) {
    const StringView view = ViewOfImpl(&string);
    return FindOrInsert(view, [&] { return CreateWithoutCopying(view); });
}

String AtomFrom(const String& string) {
    if (!string.impl || string.impl->hashAndFlags & StringImplIsAtom) return string;
    if (string.impl->refCount & 1) return AtomFromStatic(*string.impl);
    if (string.impl->hashAndFlags & StringImplIsSymbol) return AtomFromSubstring(string, 0, string.impl->length);
    return FindOrInsert(ViewOfImpl(string.impl), [&] { return string; });
}

String AtomFromSubstring(const String& base, unsigned start, unsigned length) {
    if (!base.impl) return String();
    if (!length || start >= base.impl->length) return String(EmptyStringImpl());
    StringView view = ViewOfImpl(base.impl);
    const bool isSymbol = base.impl->hashAndFlags & StringImplIsSymbol;
    if (length >= view.length - start) {
        if (!start && !isSymbol) return AtomFrom(base);
        length = view.length - start;
    }
    view.data = static_cast<const char*>(view.data) + start * (view.is8Bit ? sizeof(char) : sizeof(char16_t));
    view.length = length;
    return FindOrInsert(view, [&] {
        if (!isSymbol) return SubstringSharingImpl(base, start, length);
        if (view.is8Bit) return CopyLatin1(view);
        return MakeString({static_cast<const char16_t*>(view.data), view.length});
    });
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

bool EqualsLettersIgnoringAsciiCase(const StringImpl* string, std::string_view lowercaseLetters) {
    if (!string || string->length != lowercaseLetters.size()) return false;
    const StringView view = ViewOfImpl(string);
    for (unsigned index = 0; index < view.length; ++index) {
        const char16_t unit = UnitAt(view, index);
        const char16_t lower = unit >= 'A' && unit <= 'Z' ? unit + ('a' - 'A') : unit;
        if (lower != static_cast<unsigned char>(lowercaseLetters[index])) return false;
    }
    return true;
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

String Borrowed(StringImpl& impl) {
    impl.refCount += 2;
    return String(&impl);
}

AtomString NumberAtom(const String& digits) {
    return AtomString{NKWebKit::WtfAbi::AtomFrom(digits)};
}

}  // namespace

extern "C" {

String APS5_VABI _ZN3WTF14AtomStringImpl3addEPKDsj(const char16_t* characters, unsigned length) {
    if (!characters) return String();
    return NKWebKit::WtfAbi::AtomFrom(std::u16string_view(characters, length));
}

String APS5_VABI _ZN3WTF14AtomStringImpl3addEPKhj(const unsigned char* characters, unsigned length) {
    if (!characters) return String();
    return NKWebKit::WtfAbi::AtomFrom(std::string_view(reinterpret_cast<const char*>(characters), length));
}

String APS5_VABI _ZN3WTF14AtomStringImpl3addEPNS_10StringImplEjj(StringImpl* baseString, unsigned start, unsigned length) {
    if (!baseString) return String();
    return NKWebKit::WtfAbi::AtomFromSubstring(Borrowed(Checked(baseString, __func__)), start, length);
}

String APS5_VABI _ZN3WTF14AtomStringImpl3addEPKNS_10StringImpl16StaticStringImplE(const StringImpl* string) {
    return NKWebKit::WtfAbi::AtomFromStatic(Checked(string, __func__));
}

String APS5_VABI _ZN3WTF14AtomStringImpl10addLiteralEPKcj(const char* characters, unsigned length) {
    if (!characters && length) throw std::invalid_argument("WTF::AtomStringImpl::addLiteral: null characters");
    const StringImpl literal{1, length, characters, NKWebKit::WtfAbi::StringImplIs8Bit};
    return NKWebKit::WtfAbi::AtomFromStatic(literal);
}

String APS5_VABI _ZN3WTF14AtomStringImpl11addSlowCaseERNS_10StringImplE(StringImpl* string) {
    StringImpl& impl = Checked(string, __func__);
    if (!impl.length) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    return NKWebKit::WtfAbi::AtomFrom(Borrowed(impl));
}

String APS5_VABI _ZN3WTF14AtomStringImpl14lookUpSlowCaseERNS_10StringImplE(StringImpl* string) {
    const StringImpl& impl = Checked(string, __func__);
    if (!impl.length) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    return NKWebKit::WtfAbi::LookUpAtom(NKWebKit::WtfAbi::ViewOf(&impl));
}

String APS5_VABI _ZN3WTF14AtomStringImpl6lookUpEPKDsj(const char16_t* characters, unsigned length) {
    return NKWebKit::WtfAbi::LookUpAtom({characters, length, false});
}

String APS5_VABI _ZN3WTF14AtomStringImpl6lookUpEPKhj(const unsigned char* characters, unsigned length) {
    return NKWebKit::WtfAbi::LookUpAtom({characters, length, true});
}

AtomString APS5_VABI _ZN3WTF10AtomString16fromUTF8InternalEPKcS2_(const char* start, const char* end) {
    if (!start) throw std::invalid_argument("WTF::AtomString::fromUTF8Internal: null characters");
    const auto* bytes = reinterpret_cast<const unsigned char*>(start);
    return AtomString{NKWebKit::WtfAbi::AtomFrom(end ? _ZN3WTF6String8fromUTF8EPKhm(bytes, static_cast<std::size_t>(end - start)) : _ZN3WTF6String8fromUTF8EPKh(bytes))};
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
    return AtomString{NKWebKit::WtfAbi::AtomLowercase(Checked(self, __func__).string)};
}

AtomString APS5_VABI _ZNK3WTF10AtomString23convertToASCIIUppercaseEv(const AtomString* self) {
    return AtomString{NKWebKit::WtfAbi::AtomUppercase(Checked(self, __func__).string)};
}

}
