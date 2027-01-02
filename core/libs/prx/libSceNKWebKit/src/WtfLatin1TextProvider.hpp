#pragma once

#include <unicode/utext.h>

namespace NKWebKit::WtfAbi {

constexpr int Latin1TextBufferCapacity = 16;

UText* OpenLatin1Text(UText* text, const unsigned char* characters, unsigned length, UErrorCode* status);

}  // namespace NKWebKit::WtfAbi
