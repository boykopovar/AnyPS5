#pragma once

#include "prx/libSceNKWebKit/src/WtfJsonTypes.hpp"

#include <initializer_list>
#include <string_view>

namespace NKWebKit::JsonAbi {

struct TextPart {
    std::string_view literal;
    const WtfAbi::StringImpl* string;
    TextPart(const char* characters) : literal(characters), string(nullptr) {}
    TextPart(std::string_view characters) : literal(characters), string(nullptr) {}
    TextPart(const WtfAbi::String& value) : literal(), string(value.impl) {}
};

WtfAbi::String MakeString(std::initializer_list<TextPart> parts);
RefPtr<Value> GetValue(const ObjectBase& object, const WtfAbi::String& name);
void SetValue(ObjectBase& object, const WtfAbi::String& name, Ref<Value>&& value);
void PushValue(ArrayBase& array, Ref<Value>&& value);
RefPtr<Value> ParseJSON(const WtfAbi::StringView& json);
WtfAbi::String ToJSONString(const Value& value);

}  // namespace NKWebKit::JsonAbi
