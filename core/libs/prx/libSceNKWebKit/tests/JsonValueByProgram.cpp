#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/JsonTitleValue.hpp"

#include <source_location>
#include <vector>

namespace {

using JsonTitle::AsObjectSlot;
using JsonTitle::DeleteSlot;
using JsonTitle::GuestBuilder;
using JsonTitle::Program;
using JsonTitle::Programs;
using JsonTitle::Slot;
using JsonTitle::TitleValue;
using NKWebKit::JsonAbi::Array;
using NKWebKit::JsonAbi::ArrayBase;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::JsonAbi::Value;
using NKWebKit::JsonAbi::ValueType;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::StringImpl;

void Check(bool condition, const Program& program, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "JSON value test failed at line %u for a program of %08x\n", location.line(), program.version);
    std::abort();
}

String Make(const char* text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text), static_cast<unsigned>(std::strlen(text)));
}

std::string ToJSONString(const Value* value) {
    const String text = _ZNK3WTF8JSONImpl5Value12toJSONStringEv(value);
    return std::string(static_cast<const char*>(text.impl->data), text.impl->length);
}

void Push(ArrayBase& array, Value& value) {
    _ZN3WTF8JSONImpl9ArrayBase11pushBooleanEb(&array, false);
    array.elements.buffer[array.elements.size - 1] = Ref<Value>::Share(&value);
}

template<typename T>
bool Convert(const Program& program, Value* value, std::size_t slot, RefPtr<T>& output) {
    if (program.is610) return Slot<bool (APS5_VABI *)(Value*, RefPtr<T>&)>(value, slot)(value, output);
    output = Slot<RefPtr<T> (APS5_VABI *)(Value*)>(value, slot)(value);
    return static_cast<bool>(output);
}

template<typename T>
void CheckConversion(const Program& program, Value* value, std::size_t slot, bool expected) {
    const unsigned references = value->refCount;
    RefPtr<T> converted;
    Check(Convert(program, value, slot, converted) == expected, program);
    Check(static_cast<const Value*>(converted.Get()) == (expected ? value : nullptr), program);
    Check(value->refCount == references + expected, program);
    if (!program.is610) return;
    const auto array = _ZN3WTF8JSONImpl5Array6createEv();
    const auto object = _ZN3WTF8JSONImpl6Object6createEv();
    Value* const held = slot == AsObjectSlot ? static_cast<Value*>(object.Get()) : array.Get();
    converted = RefPtr<T>::Share(static_cast<T*>(held));
    Check(value->refCount == references && held->refCount == 2, program);
    Check(Convert(program, value, slot, converted) == expected, program);
    Check(static_cast<Value*>(converted.Get()) == (expected ? value : held), program);
    Check(value->refCount == references + expected && held->refCount == (expected ? 1U : 2U), program);
}

void TestValuesOfTheLibrary(const Program& program) {
    constexpr std::size_t valueCost = sizeof(Value*);
    constexpr std::size_t stringCost = valueCost + sizeof(NKWebKit::WtfAbi::StringImpl);
    const auto array = _ZN3WTF8JSONImpl5Array6createEv();
    _ZN3WTF8JSONImpl9ArrayBase11pushIntegerEi(array.Get(), 1);
    _ZN3WTF8JSONImpl9ArrayBase10pushStringERKNS_6StringE(array.Get(), Make("a"));
    struct {
        Ref<Value> value;
        const char* text;
        std::size_t memoryCost;
    } const cases[] = {
        {_ZN3WTF8JSONImpl5Value4nullEv(), "null", valueCost},
        {_ZN3WTF8JSONImpl5Value6createEb(true), "true", valueCost},
        {_ZN3WTF8JSONImpl5Value6createEi(-7), "-7", valueCost},
        {_ZN3WTF8JSONImpl5Value6createEd(0.5), "0.5", valueCost},
        {_ZN3WTF8JSONImpl5Value6createERKNS_6StringE(Make("text")), "\"text\"", stringCost + 4},
        {array, "[1,\"a\"]", valueCost + valueCost + stringCost + 1},
        {_ZN3WTF8JSONImpl6Object6createEv(), "{}", valueCost},
    };
    for (const auto& [reference, text, memoryCost] : cases) {
        Value* const value = reference.Get();
        CheckConversion<Object>(program, value, AsObjectSlot, value->valueType == ValueType::Object);
        CheckConversion<Array>(program, value, program.AsArraySlot(), value->valueType == ValueType::Array);
        Check(value->vptr->asObject(value).Get() == (value->valueType == ValueType::Object ? value : nullptr), program);
        Check(value->vptr->asArray(value).Get() == (value->valueType == ValueType::Array ? value : nullptr), program);

        GuestBuilder builder(program);
        Slot<void (APS5_VABI *)(const Value*, StringBuilder&)>(value, program.WriteJSONSlot())(value, builder.Builder());
        Check(builder.Text() == text, program);
        Check(ToJSONString(value) == text, program);
        Check(_ZNK3WTF8JSONImpl5Value12toJSONStringEv(value).impl->refCount == 2U, program);
        Check(Slot<std::size_t (APS5_VABI *)(const Value*)>(value, program.MemoryCostSlot())(value) == memoryCost, program);
    }
}

void TestDeletion(const Program& program) {
    TitleValue title(program);
    TitleValue::deleted = 0;
    Ref<Value> array = _ZN3WTF8JSONImpl5Array6createEv();
    Push(static_cast<ArrayBase&>(*array), title.value);
    --title.value.refCount;
    Value* const value = array.Leak();
    Slot<void (APS5_VABI *)(Value*)>(value, DeleteSlot)(value);
    Check(TitleValue::deleted == 1, program);
}

void TestLongText(const Program& program) {
    if (!program.is610) return;
    const Ref<Value> value = _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(Make(std::string(450, 'x').c_str()));
    const String text = _ZNK3WTF8JSONImpl5Value12toJSONStringEv(value.Get());
    const StringImpl* buffer;
    std::memcpy(&buffer, text.impl + 1, sizeof(buffer));
    Check(text.impl->length == 452U && buffer->data == text.impl->data && buffer->refCount == 2U, program);
}

void TestValuesOfTheTitle(const Program& program) {
    TitleValue title(program);
    Check(ToJSONString(&title.value) == "title", program);
    const auto inner = _ZN3WTF8JSONImpl5Array6createEv();
    Push(*inner, title.value);
    _ZN3WTF8JSONImpl9ArrayBase11pushIntegerEi(inner.Get(), 7);
    const auto outer = _ZN3WTF8JSONImpl5Array6createEv();
    Push(*outer, *inner);
    Push(*outer, title.value);
    Check(ToJSONString(outer.Get()) == "[[title,7],title]", program);
    Check(_ZNK3WTF8JSONImpl9ArrayBase10memoryCostEv(outer.Get()) == 8 + (8 + 1000 + 8) + 1000, program);

    GuestBuilder builder(program);
    _ZN3WTF13StringBuilder15reserveCapacityEj(&builder.Builder(), 64);
    _ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE(outer.Get(), &builder.Builder());
    Check(TitleValue::lastBuilder == &builder.Builder(), program);
    Check(builder.Text() == "[[title,7],title]", program);
    Check(title.value.refCount == 3, program);
}

void TestArrayClassOfTheTitle(const Program& program) {
    TitleValue title(program);
    ArrayBase array;
    _ZN3WTF8JSONImpl9ArrayBaseC2Ev(&array);
    auto table = title.table;
    table[program.WriteJSONSlot()] = reinterpret_cast<void*>(&_ZNK3WTF8JSONImpl9ArrayBase9writeJSONERNS_13StringBuilderE);
    table[program.MemoryCostSlot()] = reinterpret_cast<void*>(&_ZNK3WTF8JSONImpl9ArrayBase10memoryCostEv);
    array.vptr = table.data();
    Push(array, title.value);
    Push(array, title.value);
    const auto outer = _ZN3WTF8JSONImpl5Array6createEv();
    Push(*outer, array);
    Check(ToJSONString(&array) == "[title,title]", program);
    Check(ToJSONString(outer.Get()) == "[[title,title]]", program);
    Check(_ZNK3WTF8JSONImpl9ArrayBase10memoryCostEv(outer.Get()) == 8 + 8 + 2000, program);
    _ZN3WTF8JSONImpl9ArrayBaseD1Ev(&array);
    Check(title.value.refCount == 1, program);
    outer->elements.size = 0;
}

std::vector<Value*> converted;

RefPtr<Object> APS5_VABI AsObject613(Value*) {
    const auto object = _ZN3WTF8JSONImpl6Object6createEv();
    converted.push_back(object.Get());
    return RefPtr<Object>::Share(object.Get());
}

RefPtr<Array> APS5_VABI AsArray613(Value*) {
    const auto array = _ZN3WTF8JSONImpl5Array6createEv();
    converted.push_back(array.Get());
    return RefPtr<Array>::Share(array.Get());
}

template<bool Succeeds>
bool APS5_VABI AsObject610(Value* self, RefPtr<Object>& output) {
    output = AsObject613(self);
    return Succeeds;
}

template<bool Succeeds>
bool APS5_VABI AsArray610(Value* self, RefPtr<Array>& output) {
    output = AsArray613(self);
    return Succeeds;
}

void TestConversionsOfTheTitle(const Program& program) {
    TitleValue title(program);
    Value* const value = &title.value;
    converted.clear();
    title.table[AsObjectSlot] = program.is610 ? reinterpret_cast<void*>(&AsObject610<true>) : reinterpret_cast<void*>(&AsObject613);
    title.table[program.AsArraySlot()] = program.is610 ? reinterpret_cast<void*>(&AsArray610<true>) : reinterpret_cast<void*>(&AsArray613);
    const auto object = value->vptr->asObject(value);
    const auto array = value->vptr->asArray(value);
    Check(converted == std::vector<Value*>{object.Get(), array.Get()}, program);
    Check(object->refCount == 1 && array->refCount == 1, program);
    if (!program.is610) return;
    title.table[AsObjectSlot] = reinterpret_cast<void*>(&AsObject610<false>);
    title.table[program.AsArraySlot()] = reinterpret_cast<void*>(&AsArray610<false>);
    Check(!value->vptr->asObject(value) && !value->vptr->asArray(value) && converted.size() == 4, program);
}

template<typename TAction>
bool ThrowsInvalidArgument(TAction action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void TestIncompleteTables(const Program& program) {
    TitleValue title(program);
    title.table[program.WriteJSONSlot()] = nullptr;
    const auto array = _ZN3WTF8JSONImpl5Array6createEv();
    Push(*array, title.value);
    Check(ThrowsInvalidArgument([&] { ToJSONString(&title.value); }), program);
    Check(ThrowsInvalidArgument([&] { ToJSONString(array.Get()); }), program);
    title.value.vptr = nullptr;
    Check(ThrowsInvalidArgument([&] { ToJSONString(&title.value); }), program);
    Check(ThrowsInvalidArgument([&] { ToJSONString(array.Get()); }), program);
    title.value.vptr = title.table.data();
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const Program& program : Programs) {
        ProgramSdk::Use(program.version);
        TestValuesOfTheLibrary(program);
        TestDeletion(program);
        TestLongText(program);
        TestValuesOfTheTitle(program);
        TestArrayClassOfTheTitle(program);
        TestConversionsOfTheTitle(program);
        TestIncompleteTables(program);
    }
    return 0;
}
