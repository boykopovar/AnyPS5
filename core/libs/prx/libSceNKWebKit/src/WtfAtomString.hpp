#pragma once

#include "prx/libSceNKWebKit/src/WtfSymbolAbi.hpp"

#include <string_view>

namespace NKWebKit::WtfAbi {

String MakeString(std::u16string_view characters);
String AtomFrom(std::u16string_view characters);
String AtomFrom(std::string_view latin1);
String AtomFrom(const String& string);
String AtomFromSubstring(const String& base, unsigned start, unsigned length);
String AtomFromStatic(const StringImpl& string);
String LookUpAtom(const StringView& view);
String AtomLowercase(const String& atom);
String AtomUppercase(const String& atom);
void DestroyAtom(StringImpl* impl);

bool EqualStrings(const StringImpl* left, const StringImpl* right);
bool EqualsLiteral(const StringImpl* string, std::string_view literal);
bool EqualsLettersIgnoringAsciiCase(const StringImpl* string, std::string_view lowercaseLetters);

}  // namespace NKWebKit::WtfAbi
