#include "JsonTitleValue.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libSceNKWebKit/tests/InspectorTestSupport.hpp"

namespace {

using namespace InspectorTest;
using JsonTitle::TitleValue;
using NKWebKit::JsonAbi::PushValue;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::SetValue;
using NKWebKit::JsonAbi::Value;

constexpr JsonTitle::Program Programs[] = {
    {ProgramSdk::Sdk300, true}, {0x05000000, true}, {ProgramSdk::Sdk800, false}, {ProgramSdk::Sdk900, false},
};

Ref<Value> Share(Value& value) {
    ++value.refCount;
    return Ref<Value>::Adopt(&value);
}

void RequireMessage(const Value& message, std::string_view text) {
    RequireText(Read(NKWebKit::JsonAbi::ToJSONString(message).impl), text);
}

void TestProgram(const JsonTitle::Program& program) {
    TitleValue title(program);
    {
        const auto message = _ZN3WTF8JSONImpl6Object6createEv();
        SetValue(*message, Make("id"), _ZN3WTF8JSONImpl5Value6createEi(1));
        SetValue(*message, Make("own"), Share(title.value));
        auto list = _ZN3WTF8JSONImpl5Array6createEv();
        PushValue(*list, Share(title.value));
        PushValue(*list, _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(Make("text")));
        SetValue(*message, Make("list"), Ref<Value>::Adopt(list.Leak()));
        Require(title.value.refCount == 3);
        RequireMessage(*message, "{\"id\":1,\"own\":title,\"list\":[title,\"text\"]}");
    }
    Require(title.value.refCount == 1);
    RequireMessage(title.value, "title");
}

}  // namespace

int main() {
    ProgramSdk::Install();
    for (const JsonTitle::Program& program : Programs) {
        ProgramSdk::Use(program.version);
        context = "program of " + std::to_string(program.version >> 24) + ".00";
        TestProgram(program);
    }
    return 0;
}
