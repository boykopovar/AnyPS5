#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstdint>

namespace NKWebKit {
struct MouseEvent;
struct PointValue;
struct SizeValue;
struct WheelEvent;
}

extern "C" {

void* APS5_VABI WKKeyboardEventMake(void* result, std::int32_t type, std::uint32_t inputType, const char* text, std::uint32_t length, const char* keyIdentifier, std::int32_t virtualKeyCode, std::uint64_t keyOrCaretOffset, std::uint64_t codeOrAttributes, std::uint64_t caretOffsetOrModifiers, std::uint64_t attributes, std::uint64_t modifiers);
NKWebKit::MouseEvent APS5_VABI WKMouseEventMake(std::int32_t type, std::int32_t button, NKWebKit::PointValue position, std::uint32_t modifiers);
NKWebKit::WheelEvent APS5_VABI WKWheelEventMake(std::int32_t type, NKWebKit::PointValue position, NKWebKit::SizeValue delta, NKWebKit::SizeValue wheelTicks, std::uint32_t modifiers);

}
