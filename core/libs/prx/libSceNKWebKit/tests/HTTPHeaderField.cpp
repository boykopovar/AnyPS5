#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ReturnedOptional.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string_view>
#include <stdexcept>

using NKWebKit::WebCoreAbi::HTTPHeaderField;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

static NKWebKit::WebKitVersion currentVersion;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "HTTPHeaderField check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static StringImpl Make(const char* text) {
    return StringImpl{4, static_cast<unsigned>(std::strlen(text)), text, 4};
}

template <typename Function>
static bool Throws(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static void TestMoveConstruct() {
    auto name = Make("Content-Type");
    auto value = Make("text/html");
    String nameString(&name);
    String valueString(&value);

    alignas(HTTPHeaderField) unsigned char storage[sizeof(HTTPHeaderField)];
    auto* field = reinterpret_cast<HTTPHeaderField*>(storage);
    _ZN7WebCore15HTTPHeaderFieldC1EON3WTF6StringES3_(field, &nameString, &valueString);
    Require(field->name.impl == &name && field->value.impl == &value);
    Require(nameString.impl == nullptr && valueString.impl == nullptr);
    Require(name.refCount == 4 && value.refCount == 4);
    Require(&_ZNK7WebCore15HTTPHeaderField4nameEv(field) == &field->name);
    Require(&_ZNK7WebCore15HTTPHeaderField5valueEv(field) == &field->value);

    String nameAgain(&name);
    String valueAgain(&value);
    alignas(HTTPHeaderField) unsigned char otherStorage[sizeof(HTTPHeaderField)];
    auto* second = reinterpret_cast<HTTPHeaderField*>(otherStorage);
    _ZN7WebCore15HTTPHeaderFieldC2EON3WTF6StringES3_(second, &nameAgain, &valueAgain);
    Require(second->name.impl == &name && second->value.impl == &value);
    Require(nameAgain.impl == nullptr && valueAgain.impl == nullptr);
    Require(name.refCount == 4 && value.refCount == 4);
    second->name.impl = nullptr;
    second->value.impl = nullptr;
    field->name.impl = nullptr;
    field->value.impl = nullptr;
}

static void TestNullStrings() {
    String nullName;
    auto value = Make("1");
    String valueString(&value);
    alignas(HTTPHeaderField) unsigned char storage[sizeof(HTTPHeaderField)];
    auto* field = reinterpret_cast<HTTPHeaderField*>(storage);
    _ZN7WebCore15HTTPHeaderFieldC1EON3WTF6StringES3_(field, &nullName, &valueString);
    Require(field->name.impl == nullptr && field->value.impl == &value);
    value.refCount = 6;
    _ZN7WebCore15HTTPHeaderFieldD1Ev(field);
    Require(field->name.impl == nullptr && field->value.impl == nullptr);
    Require(value.refCount == 4);
}

static void TestCopyAndDestroy() {
    auto name = Make("Accept");
    auto value = Make("*/*");
    alignas(HTTPHeaderField) unsigned char storage[sizeof(HTTPHeaderField)];
    auto* original = reinterpret_cast<HTTPHeaderField*>(storage);
    original->name.impl = &name;
    original->value.impl = &value;

    alignas(HTTPHeaderField) unsigned char copyStorage[sizeof(HTTPHeaderField)];
    auto* copy = reinterpret_cast<HTTPHeaderField*>(copyStorage);
    _ZN7WebCore15HTTPHeaderFieldC1ERKS0_(copy, original);
    Require(copy->name.impl == &name && copy->value.impl == &value);
    Require(name.refCount == 6 && value.refCount == 6);

    alignas(HTTPHeaderField) unsigned char secondStorage[sizeof(HTTPHeaderField)];
    auto* second = reinterpret_cast<HTTPHeaderField*>(secondStorage);
    _ZN7WebCore15HTTPHeaderFieldC2ERKS0_(second, original);
    Require(name.refCount == 8 && value.refCount == 8);

    _ZN7WebCore15HTTPHeaderFieldD1Ev(second);
    Require(name.refCount == 6 && value.refCount == 6);
    Require(second->name.impl == nullptr && second->value.impl == nullptr);
    _ZN7WebCore15HTTPHeaderFieldD2Ev(copy);
    Require(name.refCount == 4 && value.refCount == 4);
    original->name.impl = nullptr;
    original->value.impl = nullptr;
}

static void TestAssign() {
    auto name = Make("Host");
    auto value = Make("example.com");
    auto otherName = Make("Accept");
    auto otherValue = Make("text/plain");
    name.refCount = value.refCount = 6;
    alignas(HTTPHeaderField) unsigned char storage[sizeof(HTTPHeaderField)];
    auto* left = reinterpret_cast<HTTPHeaderField*>(storage);
    left->name.impl = &name;
    left->value.impl = &value;
    alignas(HTTPHeaderField) unsigned char otherStorage[sizeof(HTTPHeaderField)];
    auto* right = reinterpret_cast<HTTPHeaderField*>(otherStorage);
    right->name.impl = &otherName;
    right->value.impl = &otherValue;

    auto& result = _ZN7WebCore15HTTPHeaderFieldaSERKS0_(left, right);
    Require(&result == left);
    Require(left->name.impl == &otherName && left->value.impl == &otherValue);
    Require(otherName.refCount == 6 && otherValue.refCount == 6);
    Require(name.refCount == 4 && value.refCount == 4);

    _ZN7WebCore15HTTPHeaderFieldaSERKS0_(left, left);
    Require(left->name.impl == &otherName && left->value.impl == &otherValue);
    Require(otherName.refCount == 6 && otherValue.refCount == 6);

    right->name.impl = nullptr;
    right->value.impl = nullptr;
    _ZN7WebCore15HTTPHeaderFieldaSERKS0_(left, right);
    Require(left->name.impl == nullptr && left->value.impl == nullptr);
    Require(otherName.refCount == 4 && otherValue.refCount == 4);
}

static void TestNull() {
    alignas(HTTPHeaderField) unsigned char storage[sizeof(HTTPHeaderField)];
    auto* field = reinterpret_cast<HTTPHeaderField*>(storage);
    String nameString;
    Require(Throws([&] { _ZNK7WebCore15HTTPHeaderField4nameEv(nullptr); }));
    Require(Throws([&] { _ZNK7WebCore15HTTPHeaderField5valueEv(nullptr); }));
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderFieldD1Ev(nullptr); }));
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderFieldD2Ev(nullptr); }));
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderFieldC1ERKS0_(field, nullptr); }));
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderFieldC2ERKS0_(nullptr, field); }));
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderFieldaSERKS0_(field, nullptr); }));
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderFieldaSERKS0_(nullptr, field); }));
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderFieldC1EON3WTF6StringES3_(field, nullptr, &nameString); }));
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderFieldC2EON3WTF6StringES3_(field, &nameString, nullptr); }));
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderFieldC1EON3WTF6StringES3_(nullptr, &nameString, &nameString); }));
}

static bool Equals(const String& string, std::string_view expected) {
    if (!string.impl || string.impl->length != expected.size()) return false;
    if (string.impl->hashAndFlags & 4) return std::memcmp(string.impl->data, expected.data(), expected.size()) == 0;
    auto* characters = static_cast<const char16_t*>(string.impl->data);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (characters[i] != static_cast<unsigned char>(expected[i])) return false;
    }
    return true;
}

static void TestAssignSharedFields() {
    {
        auto sharedName = Make("X-Shared");
        auto oldValue = Make("old-text");
        auto newValue = Make("new-text");
        alignas(HTTPHeaderField) unsigned char storage[sizeof(HTTPHeaderField)];
        auto* left = reinterpret_cast<HTTPHeaderField*>(storage);
        left->name.impl = &sharedName;
        left->value.impl = &oldValue;
        alignas(HTTPHeaderField) unsigned char otherStorage[sizeof(HTTPHeaderField)];
        auto* right = reinterpret_cast<HTTPHeaderField*>(otherStorage);
        right->name.impl = &sharedName;
        right->value.impl = &newValue;
        sharedName.refCount = 8;
        oldValue.refCount = 6;
        newValue.refCount = 6;

        auto& result = _ZN7WebCore15HTTPHeaderFieldaSERKS0_(left, right);
        Require(&result == left);
        Require(left->name.impl == &sharedName && left->value.impl == &newValue);
        Require(right->name.impl == &sharedName && right->value.impl == &newValue);
        Require(sharedName.refCount == 8);
        Require(oldValue.refCount == 4);
        Require(newValue.refCount == 8);
        Require(Equals(_ZNK7WebCore15HTTPHeaderField4nameEv(left), "X-Shared"));
        Require(Equals(_ZNK7WebCore15HTTPHeaderField5valueEv(left), "new-text"));

        _ZN7WebCore15HTTPHeaderFieldD1Ev(right);
        Require(right->name.impl == nullptr && right->value.impl == nullptr);
        Require(sharedName.refCount == 6 && newValue.refCount == 6);
        Require(oldValue.refCount == 4);
        Require(Equals(_ZNK7WebCore15HTTPHeaderField4nameEv(left), "X-Shared"));
        Require(Equals(_ZNK7WebCore15HTTPHeaderField5valueEv(left), "new-text"));

        _ZN7WebCore15HTTPHeaderFieldD2Ev(left);
        Require(left->name.impl == nullptr && left->value.impl == nullptr);
        Require(sharedName.refCount == 4 && oldValue.refCount == 4 && newValue.refCount == 4);
    }
    {
        auto oldName = Make("Old-Name");
        auto newName = Make("New-Name");
        auto sharedValue = Make("shared-text");
        alignas(HTTPHeaderField) unsigned char storage[sizeof(HTTPHeaderField)];
        auto* left = reinterpret_cast<HTTPHeaderField*>(storage);
        left->name.impl = &oldName;
        left->value.impl = &sharedValue;
        alignas(HTTPHeaderField) unsigned char otherStorage[sizeof(HTTPHeaderField)];
        auto* right = reinterpret_cast<HTTPHeaderField*>(otherStorage);
        right->name.impl = &newName;
        right->value.impl = &sharedValue;
        oldName.refCount = 6;
        newName.refCount = 6;
        sharedValue.refCount = 8;

        _ZN7WebCore15HTTPHeaderFieldaSERKS0_(left, right);
        Require(left->name.impl == &newName && left->value.impl == &sharedValue);
        Require(right->name.impl == &newName && right->value.impl == &sharedValue);
        Require(oldName.refCount == 4);
        Require(newName.refCount == 8);
        Require(sharedValue.refCount == 8);
        Require(Equals(_ZNK7WebCore15HTTPHeaderField4nameEv(left), "New-Name"));
        Require(Equals(_ZNK7WebCore15HTTPHeaderField5valueEv(left), "shared-text"));

        _ZN7WebCore15HTTPHeaderFieldD1Ev(right);
        Require(right->name.impl == nullptr && right->value.impl == nullptr);
        Require(newName.refCount == 6 && sharedValue.refCount == 6);
        Require(oldName.refCount == 4);
        Require(Equals(_ZNK7WebCore15HTTPHeaderField4nameEv(left), "New-Name"));
        Require(Equals(_ZNK7WebCore15HTTPHeaderField5valueEv(left), "shared-text"));

        _ZN7WebCore15HTTPHeaderFieldD2Ev(left);
        Require(left->name.impl == nullptr && left->value.impl == nullptr);
        Require(oldName.refCount == 4 && newName.refCount == 4 && sharedValue.refCount == 4);
    }
}

static std::optional<HTTPHeaderField> Create(String* name, String* value) {
    return ReturnedOptional::Read<HTTPHeaderField>(currentVersion, _ZN7WebCore15HTTPHeaderField6createEON3WTF6StringES3_, name, value);
}

static std::optional<HTTPHeaderField> Create(StringImpl& name, StringImpl& value) {
    String nameString(&name);
    String valueString(&value);
    auto result = Create(&nameString, &valueString);
    nameString.impl = nullptr;
    valueString.impl = nullptr;
    return result;
}

static bool Rejects(const char* name, const char* value) {
    auto nameImpl = Make(name);
    auto valueImpl = Make(value);
    auto result = Create(nameImpl, valueImpl);
    bool rejected = !result && nameImpl.refCount == 4 && valueImpl.refCount == 4;
    if (result) {
        result->name.impl = nullptr;
        result->value.impl = nullptr;
    }
    return rejected;
}

static bool Accepts(const char* value) {
    auto nameImpl = Make("X");
    auto valueImpl = Make(value);
    auto result = Create(nameImpl, valueImpl);
    bool accepted = result && result->name.impl == &nameImpl && result->value.impl == &valueImpl;
    if (result) {
        result->name.impl = nullptr;
        result->value.impl = nullptr;
    }
    return accepted;
}

static void TestCreateMovesUntrimmedStrings() {
    auto name = Make("Content-Type");
    auto value = Make("text/html; charset=utf-8");
    String nameString(&name);
    String valueString(&value);
    auto result = Create(&nameString, &valueString);
    Require(result.has_value());
    Require(result->name.impl == &name && result->value.impl == &value);
    Require(nameString.impl == nullptr && valueString.impl == nullptr);
    Require(name.refCount == 4 && value.refCount == 4);
    result->name.impl = nullptr;
    result->value.impl = nullptr;
}

static void TestCreateTrimsWhitespace() {
    auto name = Make("  X-Foo\t");
    auto value = Make(" bar ");
    String nameString(&name);
    String valueString(&value);
    {
        auto result = Create(&nameString, &valueString);
        Require(result.has_value());
        Require(result->name.impl != &name && result->value.impl != &value);
        Require(Equals(result->name, "X-Foo") && Equals(result->value, "bar"));
        Require(result->name.impl->refCount == 2 && result->value.impl->refCount == 2);
        Require(nameString.impl == &name && valueString.impl == &value);
        Require(name.refCount == 4 && value.refCount == 4);
        _ZN7WebCore15HTTPHeaderFieldD1Ev(&*result);
    }
    nameString.impl = nullptr;
    valueString.impl = nullptr;

    auto paddedName = Make("\tAccept");
    auto plainValue = Make("*/*");
    String paddedString(&paddedName);
    String plainString(&plainValue);
    auto mixed = Create(&paddedString, &plainString);
    Require(mixed.has_value());
    Require(Equals(mixed->name, "Accept") && mixed->name.impl != &paddedName);
    Require(mixed->value.impl == &plainValue && plainString.impl == nullptr);
    Require(paddedString.impl == &paddedName);
    paddedString.impl = nullptr;
    mixed->value.impl = nullptr;
    _ZN7WebCore15HTTPHeaderFieldD1Ev(&*mixed);
}

static void TestCreate16BitStrings() {
    const char16_t nameCharacters[] = u" Accept ";
    const char16_t valueCharacters[] = u"\"caf\u00e9\"";
    StringImpl name{4, 8, nameCharacters, 0};
    StringImpl value{4, 6, valueCharacters, 0};
    auto result = Create(name, value);
    Require(result.has_value());
    Require(Equals(result->name, "Accept"));
    Require(result->value.impl == &value);
    result->value.impl = nullptr;
    _ZN7WebCore15HTTPHeaderFieldD1Ev(&*result);

    const char16_t wideValue[] = u"\"\u0100\"";
    StringImpl acceptName{4, 6, u"Accept", 0};
    StringImpl wide{4, 3, wideValue, 0};
    Require(!Create(acceptName, wide));
}

static void TestCreateRejectsInvalidFields() {
    Require(Rejects("", "v"));
    Require(Rejects(" \t ", "v"));
    Require(Rejects("a b", "v"));
    Require(Rejects("na:me", "v"));
    Require(Rejects("name", ""));
    Require(Rejects("name", " \t "));
    Require(Rejects("name", "\"unterminated"));
    Require(Rejects("name", "(open"));
    Require(Rejects("name", "\"a\\"));
    Require(Rejects("name", "\x7f"));
    Require(Rejects("name", "@value"));
    Require(Rejects("name", "\"bad\x7f\""));
    Require(Rejects("name", "(bad\x7f)"));
    Require(Rejects("name", "(a\\"));

    String nullName;
    String nullValue;
    auto value = Make("v");
    String valueString(&value);
    Require(!Create(&nullName, &valueString) && valueString.impl == &value);
    valueString.impl = nullptr;
    auto name = Make("name");
    String nameString(&name);
    Require(!Create(&nameString, &nullValue) && nameString.impl == &name);
    nameString.impl = nullptr;
}

static void TestCreateValueGrammar() {
    Require(Accepts("token"));
    Require(Accepts("a, b; q=0.5"));
    Require(Accepts("(c (nested))"));
    Require(Accepts("\"quoted \\\" string\""));
    Require(Accepts("\"obs \x80\xff\""));
    Require(Accepts("(obs \x80\xff)"));
    Require(Accepts("a\x7f"));
    Require(Accepts("a\"b\" c"));
    Require(Accepts("\"x\"(y)"));
}

static void TestCreateWithoutResult() {
    auto name = Make("Accept");
    auto value = Make("*/*");
    String nameString(&name);
    String valueString(&value);
    Require(Throws([&] { _ZN7WebCore15HTTPHeaderField6createEON3WTF6StringES3_(nullptr, &nameString, &valueString); }));
    Require(nameString.impl == &name && valueString.impl == &value);
    nameString.impl = nullptr;
    valueString.impl = nullptr;
}

int main() {
    TestMoveConstruct();
    TestNullStrings();
    TestCopyAndDestroy();
    TestAssign();
    TestAssignSharedFields();
    TestNull();
    TestCreateWithoutResult();
    ReturnedOptional::ForEachProgram([](NKWebKit::WebKitVersion version) {
        currentVersion = version;
        TestCreateMovesUntrimmedStrings();
        TestCreateTrimsWhitespace();
        TestCreate16BitStrings();
        TestCreateRejectsInvalidFields();
        TestCreateValueGrammar();
    });
    return 0;
}
