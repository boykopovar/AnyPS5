// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/Shared/API/c/neko/WKEventPlayStation.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2020 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/InputEvents.hpp"
#include "prx/libSceNKWebKit/include/InputEventExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libc/include/General.hpp"

#include <stdexcept>

namespace {

enum InputType : std::uint8_t {
    InputTypeNormal,
    InputTypeSetComposition,
    InputTypeConfirmComposition,
    InputTypeCancelComposition,
};

const char* KeyIdentifierOf(std::uint32_t inputType, const char* keyIdentifier) {
    switch (static_cast<std::uint8_t>(inputType)) {
        case InputTypeSetComposition:
            return "Convert";
        case InputTypeConfirmComposition:
            return "Accept";
        case InputTypeCancelComposition:
            return "Cancel";
        default:
            return keyIdentifier;
    }
}

template<typename TEvent, typename TFill>
void* UpdateEvent(void* result, TFill fill) {
    TEvent event;
    if (!GuestCopyIn_nid_no_patch(&event, result, sizeof(event))) throw std::invalid_argument("WKKeyboardEventMake: unreadable result");
    fill(event);
    if (!GuestCopyOut_nid_no_patch(result, &event, sizeof(event))) throw std::invalid_argument("WKKeyboardEventMake: unwritable result");
    return result;
}

}  // namespace

extern "C" {

void* APS5_VABI WKKeyboardEventMake(void* result, std::int32_t type, std::uint32_t inputType, const char* text, std::uint32_t length, const char* keyIdentifier, std::int32_t virtualKeyCode, std::uint64_t keyOrCaretOffset, std::uint64_t codeOrAttributes, std::uint64_t caretOffsetOrModifiers, std::uint64_t, std::uint64_t modifiers) {
    const auto fillCommonFields = [&](auto& event) {
        event.type = type;
        event.text = length ? text : nullptr;
        event.length = static_cast<std::int32_t>(length);
        event.keyIdentifier = KeyIdentifierOf(inputType, keyIdentifier);
        event.virtualKeyCode = virtualKeyCode;
    };
    if (NKWebKit::ProgramBuiltBefore(0x07000000)) {
        return UpdateEvent<NKWebKit::KeyboardEventBeforeSdk700>(result, [&](auto& event) {
            fillCommonFields(event);
            event.caretOffset = static_cast<std::int32_t>(keyOrCaretOffset);
            event.modifiers = static_cast<std::uint32_t>(caretOffsetOrModifiers);
        });
    }
    return UpdateEvent<NKWebKit::KeyboardEvent>(result, [&](auto& event) {
        fillCommonFields(event);
        event.key = reinterpret_cast<const char*>(keyOrCaretOffset);
        event.code = reinterpret_cast<const char*>(codeOrAttributes);
        event.caretOffset = static_cast<std::int32_t>(caretOffsetOrModifiers);
        event.modifiers = static_cast<std::uint32_t>(modifiers);
    });
}

NKWebKit::MouseEvent APS5_VABI WKMouseEventMake(std::int32_t type, std::int32_t button, NKWebKit::PointValue position, std::uint32_t modifiers) {
    NKWebKit::MouseEvent event;
    event.type = type;
    event.button = button;
    event.position = position;
    event.modifiers = modifiers;
    return event;
}

NKWebKit::WheelEvent APS5_VABI WKWheelEventMake(std::int32_t type, NKWebKit::PointValue position, NKWebKit::SizeValue delta, NKWebKit::SizeValue wheelTicks, std::uint32_t modifiers) {
    NKWebKit::WheelEvent event;
    event.type = type;
    event.position = position;
    event.delta = delta;
    event.wheelTicks = wheelTicks;
    event.modifiers = modifiers;
    return event;
}

}
