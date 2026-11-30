// Derived from Source/WebCore/editing/EditorCommand.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/editing/VisibleSelection.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/Position.h@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/platform/PasteboardCustomData.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/platform/graphics/cairo/PathCairo.cpp@e12a212a531aeddc11259e8515671cf5188e038d
/*
 * Copyright (C) 2006-2008, 2014, 2016 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2009 Igalia S.L.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

/*
 * Copyright (C) 2004, 2005, 2006, 2015 Apple Inc.  All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

/*
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

/*
 * Copyright (C) 2019 Apple Inc. All rights reserved.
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

/*
    Copyright (C) 2007 Krzysztof Kowalczyk <kkowalczyk@gmail.com>
    Copyright (C) 2004, 2005, 2006 Nikolas Zimmermann <wildfox@kde.org>
                  2004, 2005, 2006 Rob Buis <buis@kde.org>
                  2005, 2007 Apple Inc. All Rights reserved.
                  2007 Alp Toker <alp@atoker.com>
                  2008 Dirk Schulze <krit@webkit.org>
                  2011, 2020 Igalia S.L.

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Library General Public License for more details.

    You should have received a copy of the GNU Library General Public License
    aint with this library; see the file COPYING.LIB.  If not, write to
    the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
    Boston, MA 02110-1301, USA.
*/

#include "WebKitMember.hpp"
#include "prx/libSceNKWebKit/include/EditingValueStateExports.hpp"

using namespace NKWebKit::WebKitMember;

namespace {

namespace CommandMember { constexpr std::size_t command = 0, document = 16, frame = 24; }
namespace PositionMember {
constexpr std::size_t anchorNode = 0, offset = 8, flags = 12, size = 16;
constexpr std::uint8_t anchorTypeAndLegacy = 0x0f;
}
namespace SelectionMember {
constexpr std::size_t positions = 0, positionCount = 6, affinity = 96, type = 97, flags = 98;
constexpr std::uint8_t anchorIsFirst = 0x01, isDirectional = 0x02;
}
constexpr std::uint8_t DefaultAffinity = 1;
constexpr std::uint8_t SelectionNone = 0;
namespace CustomDataMember { constexpr std::size_t origin = 0, data = 8; }
namespace PathMember { constexpr std::size_t path = 0; }

void ConstructCommand(void* self) {
    Store<void*>(self, CommandMember::command, nullptr);
    Store<void*>(self, CommandMember::document, nullptr);
    Store<void*>(self, CommandMember::frame, nullptr);
}

void ConstructSelection(void* self) {
    for (std::size_t k = 0; k < SelectionMember::positionCount; ++k) {
        const std::size_t position = SelectionMember::positions + k * PositionMember::size;
        Store<void*>(self, position + PositionMember::anchorNode, nullptr);
        Store<std::uint32_t>(self, position + PositionMember::offset, 0);
        SetBit(self, position + PositionMember::flags, PositionMember::anchorTypeAndLegacy, false);
    }
    Store(self, SelectionMember::affinity, DefaultAffinity);
    Store(self, SelectionMember::type, SelectionNone);
    SetBit(self, SelectionMember::flags, SelectionMember::anchorIsFirst, true);
    SetBit(self, SelectionMember::flags, SelectionMember::isDirectional, false);
}

void ConstructCustomData(void* self) {
    Store<void*>(self, CustomDataMember::origin, nullptr);
    Store(self, CustomDataMember::data, Vector{});
}

void MoveCustomData(void* self, void* origin, void* data, std::size_t dataOffset) {
    Store(self, CustomDataMember::origin, TakePointer(origin, 0));
    Store(self, CustomDataMember::data, Vector{});
    SwapVectors(self, CustomDataMember::data, data, dataOffset);
}

}

extern "C" {

void APS5_VABI _ZN7WebCore6Editor7CommandC1Ev(void* self) {
    ConstructCommand(self);
}

void APS5_VABI _ZN7WebCore16VisibleSelectionC1Ev(void* self) {
    ConstructSelection(self);
}

void APS5_VABI _ZN7WebCore20PasteboardCustomDataC1Ev(void* self) {
    ConstructCustomData(self);
}

void APS5_VABI _ZN7WebCore20PasteboardCustomDataC1EOS0_(void* self, void* other) {
    MoveCustomData(self, other, other, CustomDataMember::data);
}

void APS5_VABI _ZN7WebCore20PasteboardCustomDataC1EON3WTF6StringEONS1_6VectorINS0_5EntryELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(void* self, void* origin, void* data) {
    MoveCustomData(self, origin, data, 0);
}

void APS5_VABI _ZN7WebCore6Editor7CommandC2Ev(void* self) {
    ConstructCommand(self);
}

void APS5_VABI _ZN7WebCore16VisibleSelectionC2Ev(void* self) {
    ConstructSelection(self);
}

void APS5_VABI _ZN7WebCore20PasteboardCustomDataC2Ev(void* self) {
    ConstructCustomData(self);
}

void APS5_VABI _ZN7WebCore20PasteboardCustomDataC2EOS0_(void* self, void* other) {
    MoveCustomData(self, other, other, CustomDataMember::data);
}

void APS5_VABI _ZN7WebCore20PasteboardCustomDataC2EON3WTF6StringEONS1_6VectorINS0_5EntryELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(void* self, void* origin, void* data) {
    MoveCustomData(self, origin, data, 0);
}

bool APS5_VABI _ZNK7WebCore4Path6isNullEv(const void* self) {
    return !Load<void*>(self, PathMember::path);
}

}
