// Derived from Source/WebCore/platform/graphics/FloatRoundedRect.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from Source/WebCore/platform/graphics/FloatRoundedRect.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2013 Adobe Systems Incorporated. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above
 *    copyright notice, this list of conditions and the following
 *    disclaimer.
 * 2. Redistributions in binary form must reproduce the above
 *    copyright notice, this list of conditions and the following
 *    disclaimer in the documentation and/or other materials
 *    provided with the distribution.
 * 
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
 * COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT,
 * INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
 * STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED
 * OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WebCoreGeometryDumpExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/FloatDump.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

namespace {

using NKWebKit::WtfAbi::TextStream;

void DumpProperty(TextStream& stream, const char* name, const WebCore::FloatSize613& value) {
    _ZN3WTF10TextStream10startGroupEv(&stream);
    _ZN3WTF10TextStreamlsEPKc(&stream, name);
    _ZN3WTF10TextStreamlsEPKc(&stream, " ");
    WebCore::DumpFloatSize(stream, value);
    _ZN3WTF10TextStream8endGroupEv(&stream);
}

class IndentScope {
public:
    explicit IndentScope(TextStream& stream) : m_stream(stream) { ++NKWebKit::WtfAbi::Indent(m_stream); }
    IndentScope(const IndentScope&) = delete;
    IndentScope& operator=(const IndentScope&) = delete;
    ~IndentScope() { --NKWebKit::WtfAbi::Indent(m_stream); }

private:
    TextStream& m_stream;
};

void DumpPair(TextStream& stream, float first, float second) {
    _ZN3WTF10TextStreamlsEf(&stream, first);
    _ZN3WTF10TextStreamlsEPKc(&stream, " ");
    _ZN3WTF10TextStreamlsEf(&stream, second);
}

void DumpCornerBefore616(TextStream& stream, const char* name, const WebCore::FloatSize613& value) {
    _ZN3WTF10TextStreamlsEPKc(&stream, "\n");
    _ZN3WTF10TextStream11writeIndentEv(&stream);
    _ZN3WTF10TextStreamlsEPKc(&stream, name);
    DumpPair(stream, value.m_width, value.m_height);
}

TextStream& DumpBefore616(TextStream& stream, const WebCore::FloatRoundedRect613& value) {
    DumpPair(stream, value.m_rect.x(), value.m_rect.y());
    _ZN3WTF10TextStreamlsEPKc(&stream, " ");
    DumpPair(stream, value.m_rect.width(), value.m_rect.height());
    const IndentScope indentScope(stream);
    DumpCornerBefore616(stream, "topLeft=", value.m_radii.m_topLeft);
    DumpCornerBefore616(stream, "topRight=", value.m_radii.m_topRight);
    DumpCornerBefore616(stream, "bottomLeft=", value.m_radii.m_bottomLeft);
    DumpCornerBefore616(stream, "bottomRight=", value.m_radii.m_bottomRight);
    return stream;
}

}

extern "C" {

TextStream& APS5_VABI _ZN7WebCorelsERN3WTF10TextStreamERKNS_16FloatRoundedRectE(TextStream& stream, const WebCore::FloatRoundedRect& guestValue) {
    const auto value = WebCore::ReadProgramFloats(guestValue);
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616) return DumpBefore616(stream, value);
    WebCore::DumpFloatRect(stream, value.m_rect);
    DumpProperty(stream, "top-left", value.m_radii.m_topLeft);
    DumpProperty(stream, "top-right", value.m_radii.m_topRight);
    DumpProperty(stream, "bottom-left", value.m_radii.m_bottomLeft);
    DumpProperty(stream, "bottom-right", value.m_radii.m_bottomRight);
    return stream;
}

}
