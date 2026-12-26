// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/JSONValues.cpp
/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2014 University of Washington. All rights reserved.
 * Copyright (C) 2017-2019 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfStringKey.hpp"
#include "prx/libSceNKWebKit/src/WtfVectorGrowth.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

namespace NKWebKit::JsonAbi {

namespace {

using WtfAbi::String;
using WtfAbi::StringImpl;
using WtfAbi::StringView;

constexpr int StackLimit = 1000;
constexpr unsigned InitialJSONCapacity = 512;

struct ObjectEntry {
    String key;
    RefPtr<Value> value;
};

static_assert(sizeof(ObjectEntry) == sizeof(StringValuePair));
static_assert(offsetof(ObjectEntry, key) == offsetof(StringValuePair, key));
static_assert(offsetof(ObjectEntry, value) == offsetof(StringValuePair, value));

struct QuadraticProbe {
    unsigned step{0};

    explicit QuadraticProbe(unsigned) {}
    unsigned Next() { return ++step; }
};

using ObjectTable = WtfAbi::HashTable<WtfAbi::StringKeyTraits<ObjectEntry, &ObjectEntry::key>, QuadraticProbe>;

ObjectTable TableOf(const ObjectBase& object) {
    return ObjectTable{reinterpret_cast<ObjectEntry*>(object.map.table)};
}

String StringFromUnits(const std::u16string& units) {
    if (units.empty()) return String(WtfAbi::EmptyStringImpl());
    if (units.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) throw std::length_error("WTF::String length");
    const bool is8Bit = std::all_of(units.begin(), units.end(), [](char16_t unit) { return unit <= 0xFF; });
    void* characters = nullptr;
    String result(WtfAbi::CreateUninitialized(static_cast<unsigned>(units.size()), is8Bit, characters));
    if (is8Bit) std::copy(units.begin(), units.end(), static_cast<unsigned char*>(characters));
    else std::copy(units.begin(), units.end(), static_cast<char16_t*>(characters));
    return result;
}

bool IsSpaceOrNewline(char16_t unit) {
    if (unit <= 0xFF) return unit == u' ' || (unit >= 0x9 && unit <= 0xD);
    return unit == 0x1680 || (unit >= 0x2000 && unit <= 0x200A) || unit == 0x2028 || unit == 0x205F || unit == 0x3000;
}

int HexValue(char16_t unit) {
    if (unit >= u'0' && unit <= u'9') return unit - u'0';
    if (unit >= u'a' && unit <= u'f') return unit - u'a' + 10;
    if (unit >= u'A' && unit <= u'F') return unit - u'A' + 10;
    return -1;
}

double ToDouble(const unsigned char* data, std::size_t length, bool* ok) {
    return _ZN3WTF18charactersToDoubleEPKhmPb(data, length, ok);
}

double ToDouble(const char16_t* data, std::size_t length, bool* ok) {
    return _ZN3WTF18charactersToDoubleEPKDsmPb(data, length, ok);
}

enum class TokenType {
    ObjectBegin,
    ObjectEnd,
    ArrayBegin,
    ArrayEnd,
    String,
    Number,
    BoolTrue,
    BoolFalse,
    Null,
    ListSeparator,
    ObjectPairSeparator,
    Invalid
};

template<typename TUnit>
class Parser {
public:
    Parser(const TUnit* characters, unsigned length) : position(characters), end(characters + length) {}

    RefPtr<Value> Parse() {
        RefPtr<Value> result = parseValue(0);
        if (!result) return result;
        while (position < end) {
            if (!IsSpaceOrNewline(*position++)) return RefPtr<Value>();
        }
        return result;
    }

private:
    const TUnit* position;
    const TUnit* end;
    const TUnit* tokenStart{nullptr};
    TokenType token{TokenType::Invalid};

    TokenType next() {
        while (position < end && IsSpaceOrNewline(*position)) ++position;
        token = TokenType::Invalid;
        if (position == end) return token;
        tokenStart = position;
        switch (*position) {
        case 'n':
            return token = readConstant("null") ? TokenType::Null : TokenType::Invalid;
        case 't':
            return token = readConstant("true") ? TokenType::BoolTrue : TokenType::Invalid;
        case 'f':
            return token = readConstant("false") ? TokenType::BoolFalse : TokenType::Invalid;
        case '[':
            return single(TokenType::ArrayBegin);
        case ']':
            return single(TokenType::ArrayEnd);
        case ',':
            return single(TokenType::ListSeparator);
        case '{':
            return single(TokenType::ObjectBegin);
        case '}':
            return single(TokenType::ObjectEnd);
        case ':':
            return single(TokenType::ObjectPairSeparator);
        case '"':
            return token = readString() ? TokenType::String : TokenType::Invalid;
        default:
            if (*position != '-' && (*position < '0' || *position > '9')) return token;
            return token = readNumber() ? TokenType::Number : TokenType::Invalid;
        }
    }

    TokenType single(TokenType type) {
        ++position;
        return token = type;
    }

    bool readConstant(const char* expected) {
        while (position < end && *expected != '\0' && *position++ == *expected++) {}
        return *expected == '\0';
    }

    bool readDigits(bool canHaveLeadingZeros) {
        const TUnit* first = position;
        while (position < end && *position >= '0' && *position <= '9') ++position;
        return position != first && (canHaveLeadingZeros || position - first == 1 || *first != '0');
    }

    bool readNumber() {
        if (*position == '-') ++position;
        if (!readDigits(false)) return false;
        if (position < end && *position == '.') {
            ++position;
            if (!readDigits(true)) return false;
        }
        if (position < end && (*position == 'e' || *position == 'E')) {
            ++position;
            if (position < end && (*position == '-' || *position == '+')) ++position;
            if (!readDigits(true)) return false;
        }
        return true;
    }

    bool skipHexDigits(int digits) {
        if (end - position < digits) return false;
        for (; digits; --digits) {
            if (HexValue(*position++) < 0) return false;
        }
        return true;
    }

    bool readString() {
        ++position;
        while (position < end) {
            const char16_t unit = *position++;
            if (unit == u'"') return true;
            if (unit != u'\\' || position == end) continue;
            switch (*position++) {
            case 'x':
                if (!skipHexDigits(2)) return false;
                break;
            case 'u':
                if (!skipHexDigits(4)) return false;
                break;
            case '\\':
            case '/':
            case 'b':
            case 'f':
            case 'n':
            case 'r':
            case 't':
            case 'v':
            case '"':
                break;
            default:
                return false;
            }
        }
        return false;
    }

    static char16_t readHex(const TUnit*& source, int digits) {
        unsigned value = 0;
        for (; digits; --digits) value = value << 4 | static_cast<unsigned>(HexValue(*source++));
        return static_cast<char16_t>(value);
    }

    String decodeToken() const {
        const TUnit* source = tokenStart + 1;
        const TUnit* last = position - 1;
        std::u16string units;
        units.reserve(static_cast<std::size_t>(last - source));
        while (source < last) {
            char16_t unit = *source++;
            if (unit != u'\\') {
                units.push_back(unit);
                continue;
            }
            unit = *source++;
            switch (unit) {
            case u'b':
                unit = u'\b';
                break;
            case u'f':
                unit = u'\f';
                break;
            case u'n':
                unit = u'\n';
                break;
            case u'r':
                unit = u'\r';
                break;
            case u't':
                unit = u'\t';
                break;
            case u'v':
                unit = u'\v';
                break;
            case u'x':
                unit = readHex(source, 2);
                break;
            case u'u':
                unit = readHex(source, 4);
                break;
            }
            units.push_back(unit);
        }
        return StringFromUnits(units);
    }

    RefPtr<Value> parseValue(int depth) {
        if (depth > StackLimit) return RefPtr<Value>();
        next();
        return parseCurrent(depth);
    }

    RefPtr<Value> parseCurrent(int depth) {
        if (depth > StackLimit) return RefPtr<Value>();
        switch (token) {
        case TokenType::Null:
            return RefPtr<Value>::Adopt(_ZN3WTF8JSONImpl5Value4nullEv().Leak());
        case TokenType::BoolTrue:
        case TokenType::BoolFalse:
            return RefPtr<Value>::Adopt(_ZN3WTF8JSONImpl5Value6createEb(token == TokenType::BoolTrue).Leak());
        case TokenType::Number: {
            bool ok = false;
            const double value = ToDouble(tokenStart, static_cast<std::size_t>(position - tokenStart), &ok);
            if (!ok) return RefPtr<Value>();
            return RefPtr<Value>::Adopt(_ZN3WTF8JSONImpl5Value6createEd(value).Leak());
        }
        case TokenType::String:
            return RefPtr<Value>::Adopt(_ZN3WTF8JSONImpl5Value6createERKNS_6StringE(decodeToken()).Leak());
        case TokenType::ArrayBegin:
            return parseArray(depth);
        case TokenType::ObjectBegin:
            return parseObject(depth);
        default:
            return RefPtr<Value>();
        }
    }

    bool nextElement(TokenType close) {
        next();
        if (token == close) return true;
        if (token != TokenType::ListSeparator) return false;
        return next() != close;
    }

    RefPtr<Value> parseArray(int depth) {
        Ref<Array> array = _ZN3WTF8JSONImpl5Array6createEv();
        next();
        while (token != TokenType::ArrayEnd) {
            RefPtr<Value> element = parseCurrent(depth + 1);
            if (!element) return RefPtr<Value>();
            PushValue(*array, Ref<Value>::Adopt(element.Leak()));
            if (!nextElement(TokenType::ArrayEnd)) return RefPtr<Value>();
        }
        return RefPtr<Value>::Adopt(array.Leak());
    }

    RefPtr<Value> parseObject(int depth) {
        Ref<Object> object = _ZN3WTF8JSONImpl6Object6createEv();
        next();
        while (token != TokenType::ObjectEnd) {
            if (token != TokenType::String) return RefPtr<Value>();
            const String key = decodeToken();
            if (next() != TokenType::ObjectPairSeparator) return RefPtr<Value>();
            RefPtr<Value> value = parseValue(depth + 1);
            if (!value) return RefPtr<Value>();
            SetValue(*object, key, Ref<Value>::Adopt(value.Leak()));
            if (!nextElement(TokenType::ObjectEnd)) return RefPtr<Value>();
        }
        return RefPtr<Value>::Adopt(object.Leak());
    }
};

struct OwnedStringBuilder {
    OwnedStringBuilder() { WtfAbi::Clear(builder); }
    OwnedStringBuilder(const OwnedStringBuilder&) = delete;
    OwnedStringBuilder& operator=(const OwnedStringBuilder&) = delete;
    ~OwnedStringBuilder() { WtfAbi::Clear(builder); }

    StringBuilder builder{};
};

}  // namespace

String MakeString(std::initializer_list<TextPart> parts) {
    std::u16string units;
    for (const TextPart& part : parts) {
        for (char character : part.literal) units.push_back(static_cast<unsigned char>(character));
        const StringView view = WtfAbi::ViewOf(part.string);
        for (unsigned i = 0; i < view.length; ++i) units.push_back(WtfAbi::CodeUnitAt(view, i));
    }
    return StringFromUnits(units);
}

RefPtr<Value> GetValue(const ObjectBase& object, const String& name) {
    const ObjectEntry* entry = TableOf(object).Find(name);
    return entry ? entry->value : RefPtr<Value>();
}

void SetValue(ObjectBase& object, const String& name, Ref<Value>&& value) {
    ObjectTable table = TableOf(object);
    const ObjectTable::AddResult result = table.Add(name);
    object.map.table = reinterpret_cast<StringValuePair*>(table.table);
    result.entry->value = RefPtr<Value>::Adopt(value.Leak());
    if (result.isNewEntry) new (WtfAbi::AppendSlot(object.order.buffer, object.order.capacity, object.order.size)) String(name);
}

void PushValue(ArrayBase& array, Ref<Value>&& value) {
    new (WtfAbi::AppendSlot(array.elements.buffer, array.elements.capacity, array.elements.size)) Ref<Value>(std::move(value));
}

RefPtr<Value> ParseJSON(const StringView& json) {
    if (json.length && !json.data) throw std::invalid_argument("null WTF JSON characters");
    if (json.is8Bit) return Parser(static_cast<const unsigned char*>(json.data), json.length).Parse();
    return Parser(static_cast<const char16_t*>(json.data), json.length).Parse();
}

String ToJSONString(const Value& value) {
    OwnedStringBuilder result;
    result.builder.shouldCrashOnOverflow = true;
    WtfAbi::ReserveCapacity(result.builder, InitialJSONCapacity);
    value.vptr->writeJSON(&value, result.builder);
    return WtfAbi::ToString(result.builder);
}

}  // namespace NKWebKit::JsonAbi
