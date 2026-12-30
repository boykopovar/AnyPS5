#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cstdint>

namespace NKWebKit::Dom {

enum class InputType : std::uint8_t { Button, Checkbox, Email, File, Hidden, Image, Number, Password, Radio, Range, Reset, Search, Submit, Telephone, Text, Url };

InputType InputTypeOf(const Element& input);
void InputTypeChanged(const Element& input, const StringImpl* oldType);
void RequireKnownInputValue(const Element& input, const StringImpl* newType);
bool IsHiddenInput(const Element& element);
bool IsDisabledOrReadOnly(const Element& control);

}
