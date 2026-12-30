/*
 * Copyright (C) 2015 Google Inc. All rights reserved.
 * Copyright (C) 2016 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/WebCore/css/StyleColor.cpp
 * https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/css/StyleColor.cpp
 */

#include "prx/libSceNKWebKit/include/StyleColorExports.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"

extern "C" bool APS5_VABI _ZN7WebCore10StyleColor13isSystemColorENS_10CSSValueIDE(std::uint32_t keyword) {
    constexpr std::uint32_t menu = 17;
    constexpr std::uint32_t webkitLink = 111;
    const bool before610 = NKWebKit::ProgramPredatesWebKit610();
    const std::uint32_t webkitFocusRingColor = before610 ? 142 : 149;
    const std::uint32_t text = before610 ? 299 : 305;
    return keyword == menu || keyword == text || (keyword >= webkitLink && keyword <= webkitFocusRingColor);
}
