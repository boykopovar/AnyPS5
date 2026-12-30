#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cstdint>

namespace NKWebKit::Dom {

enum class InputType : std::uint8_t { Button, Checkbox, Email, File, Hidden, Image, Number, Password, Radio, Range, Reset, Search, Submit, Telephone, Text, Url };

InputType InputTypeOf(const Element& input);
bool IsHiddenInput(const Element& element);
bool IsSubmitButton(const Element& element);
bool IsDisabledByFieldset(const Element& control);
bool IsDisabledOrReadOnly(const Element& control);
bool WillValidate(const Element& control);

}
