#include "InspectorTestSupport.hpp"
#include "ProgramSdk.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

namespace {

using namespace InspectorTest;
using NKWebKit::JsonAbi::ObjectBase;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::StringValuePair;
using NKWebKit::JsonAbi::Value;

struct Program {
    std::uint32_t version;
    bool hashesTwice;
};

constexpr Program Programs[] = {{ProgramSdk::Sdk300, true}, {0x05000000, true}, {ProgramSdk::Sdk800, true}, {ProgramSdk::Sdk900, false}};
constexpr unsigned SmallestTable = 8;
StringImpl* const DeletedKey = reinterpret_cast<StringImpl*>(~std::uintptr_t(0));

unsigned& Metadata(const ObjectBase& object, int index) {
    return reinterpret_cast<unsigned*>(object.map.table)[index];
}

unsigned Hash(const String& key) {
    const unsigned hash = key.impl->hashAndFlags >> 8;
    return hash ? hash : _ZNK3WTF10StringImpl12hashSlowCaseEv(key.impl);
}

unsigned SecondHash(unsigned key) {
    key = ~key + (key >> 23);
    key ^= key << 12;
    key ^= key >> 7;
    key ^= key << 2;
    key ^= key >> 20;
    return 1 | key;
}

StringValuePair& TitleBucket(const Program& program, const ObjectBase& object, const String& key) {
    const unsigned mask = Metadata(object, -2);
    unsigned index = Hash(key) & mask;
    for (unsigned collisions = 1;; ++collisions) {
        StringValuePair& bucket = object.map.table[index];
        if (!bucket.key.impl || (bucket.key.impl != DeletedKey && _ZN3WTF5equalEPKNS_10StringImplES2_(bucket.key.impl, key.impl))) return bucket;
        index = (index + (program.hashesTwice ? SecondHash(Hash(key)) : collisions)) & mask;
    }
}

Ref<Value> Text(std::string_view text) {
    return _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(Make(text));
}

std::string Name(unsigned index) {
    return "key" + std::to_string(index);
}

std::vector<std::string> CollidingNames(std::size_t count) {
    std::vector<std::string> names;
    unsigned bucket = SmallestTable;
    for (unsigned index = 0; names.size() < count; ++index) {
        const unsigned hash = Hash(Make(Name(index)));
        if ((SecondHash(hash) & (SmallestTable - 1)) == 1) continue;
        if (bucket == SmallestTable) bucket = hash & (SmallestTable - 1);
        if ((hash & (SmallestTable - 1)) == bucket) names.push_back(Name(index));
    }
    return names;
}

void RequireKey(const Program& program, const ObjectBase& object, const std::string& name, std::string_view text) {
    const String key = Make(name);
    String found;
    Require(_ZNK3WTF8JSONImpl10ObjectBase9getStringERKNS_6StringERS2_(&object, key, found));
    RequireText(Read(found.impl), text);
    const StringValuePair& bucket = TitleBucket(program, object, key);
    Require(bucket.key.impl != nullptr);
    Require(bucket.value.Get() == NKWebKit::JsonAbi::GetValue(object, key).Get());
}

void RequireNoKey(const Program& program, const ObjectBase& object, const std::string& name) {
    const String key = Make(name);
    String found;
    Require(!_ZNK3WTF8JSONImpl10ObjectBase9getStringERKNS_6StringERS2_(&object, key, found));
    Require(!TitleBucket(program, object, key).key.impl);
    Require(!NKWebKit::JsonAbi::GetValue(object, key));
}

void TestCollidingKeys(const Program& program) {
    const auto object = _ZN3WTF8JSONImpl6Object6createEv();
    const std::vector<std::string> names = CollidingNames(5);
    std::string json;
    for (const std::string& name : names) {
        NKWebKit::JsonAbi::SetValue(*object, Make(name), Text("of " + name));
        json += (json.empty() ? "{\"" : ",\"") + name + "\":\"of " + name + "\"";
    }
    Require(Metadata(*object, -1) == SmallestTable);
    for (const std::string& name : names) RequireKey(program, *object, name, "of " + name);
    RequireText(Read(NKWebKit::JsonAbi::ToJSONString(*object).impl), json + "}");

    NKWebKit::JsonAbi::SetValue(*object, Make(names[3]), Text("other"));
    Require(object->order.size == 5 && Metadata(*object, -3) == 5);
    RequireKey(program, *object, names[3], "other");

    _ZN3WTF8JSONImpl10ObjectBase6removeERKNS_6StringE(object.Get(), Make(names[1]));
    Require(object->order.size == 4 && Metadata(*object, -3) == 4);
    RequireNoKey(program, *object, names[1]);
    RequireKey(program, *object, names[4], "of " + names[4]);
    NKWebKit::JsonAbi::SetValue(*object, Make(names[1]), Text("again"));
    RequireKey(program, *object, names[1], "again");
}

void TestGrowth(const Program& program) {
    const auto object = _ZN3WTF8JSONImpl6Object6createEv();
    constexpr unsigned count = 200;
    for (unsigned index = 0; index < count; ++index) NKWebKit::JsonAbi::SetValue(*object, Make(Name(index)), Text(Name(index)));
    Require(Metadata(*object, -1) > count && object->order.size == count);
    for (unsigned index = 0; index < count; ++index) RequireKey(program, *object, Name(index), Name(index));
    for (unsigned index = 0; index < count - 2; ++index) _ZN3WTF8JSONImpl10ObjectBase6removeERKNS_6StringE(object.Get(), Make(Name(index)));
    Require(Metadata(*object, -1) < count && object->order.size == 2);
    for (unsigned index = count - 2; index < count; ++index) RequireKey(program, *object, Name(index), Name(index));
}

void TestKeysOfTheTitle(const Program& program) {
    const auto object = _ZN3WTF8JSONImpl6Object6createEv();
    const std::vector<std::string> names = CollidingNames(5);
    NKWebKit::JsonAbi::SetValue(*object, Make(names[0]), Text(names[0]));
    for (std::size_t index = 1; index < names.size(); ++index) {
        const String key = Make(names[index]);
        StringValuePair& bucket = TitleBucket(program, *object, key);
        Require(!bucket.key.impl);
        Share(bucket.key, key);
        bucket.value = Text(names[index]);
        ++Metadata(*object, -3);
    }
    for (const std::string& name : names) RequireKey(program, *object, name, name);
    NKWebKit::JsonAbi::SetValue(*object, Make(names[4]), Text("new"));
    Require(object->order.size == 1 && Metadata(*object, -3) == 5);
    RequireKey(program, *object, names[4], "new");
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const Program& program : Programs) {
        ProgramSdk::Use(program.version);
        context = "program of " + std::to_string(program.version >> 24) + ".00";
        TestCollidingKeys(program);
        TestGrowth(program);
        TestKeysOfTheTitle(program);
    }
    return 0;
}
