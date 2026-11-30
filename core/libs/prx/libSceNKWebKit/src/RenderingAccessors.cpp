// Derived from Source/WebCore/platform/ScrollView.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/platform/Widget.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/rendering/RenderText.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/rendering/RenderObject.h@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/rendering/HitTestResult.cpp@e12a212a531aeddc11259e8515671cf5188e038d
/*
 * Copyright (C) 2006-2017 Apple Inc. All rights reserved.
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
 * Copyright (C) 2004-2018 Apple Inc. All rights reserved.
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
 * (C) 1999 Lars Knoll (knoll@kde.org)
 * (C) 2000 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Andrew Wellington (proton@wiretapped.net)
 * Copyright (C) 2006 Graham Dennis (graham.dennis@gmail.com)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

/*
 * Copyright (C) 2000 Lars Knoll (knoll@kde.org)
 *           (C) 2000 Antti Koivisto (koivisto@kde.org)
 *           (C) 2000 Dirk Mueller (mueller@kde.org)
 *           (C) 2004 Allan Sandfeld Jensen (kde@carewolf.com)
 * Copyright (C) 2003-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Google Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

/*
 * Copyright (C) 2006, 2008, 2011-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Nokia Corporation and/or its subsidiary(-ies)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
*/

#include "prx/libSceNKWebKit/src/WebKitFieldAccess.hpp"
#include "prx/libSceNKWebKit/include/RenderingAccessorsExports.hpp"

using namespace NKWebKit::FieldAccess;

namespace {

namespace WidgetMember { constexpr std::size_t parent = 32, widget = 40, frame = 48; }
namespace ScrollViewMember { constexpr std::size_t horizontalScrollbarMode = 144, verticalScrollbarMode = 145; }
constexpr std::uint8_t ScrollbarAuto = 0;
namespace RenderObjectMember { constexpr std::size_t node = 16, flagsByte = 49; constexpr std::uint8_t isAnonymousMask = 0x02; }
namespace HitTestResultMember { constexpr std::size_t innerNode = 72, innerNonSharedNode = 80; }
namespace NodeMember { constexpr std::size_t nodeFlags = 0x1c, parentNode = 0x20; }
constexpr std::uint32_t NodeFlagIsElement = 1u << 3, NodeFlagIsConnected = 1u << 10;

bool HasNodeFlag(const void* node, std::uint32_t flag) {
    return (Load<std::uint32_t>(node, NodeMember::nodeFlags) & flag) != 0;
}

void* ParentElement(const void* node) {
    void* parent = LoadPointer(node, NodeMember::parentNode);
    return parent && HasNodeFlag(parent, NodeFlagIsElement) ? parent : nullptr;
}

}

extern "C" {

void APS5_VABI _ZNK7WebCore10ScrollView14scrollbarModesERNS_13ScrollbarModeES2_(const void* self, std::uint8_t* horizontalMode, std::uint8_t* verticalMode) {
    if (LoadPointer(self, WidgetMember::widget)) {
        Store<std::uint8_t>(horizontalMode, 0, ScrollbarAuto);
        Store<std::uint8_t>(verticalMode, 0, ScrollbarAuto);
        return;
    }
    Store<std::uint8_t>(horizontalMode, 0, Load<std::uint8_t>(self, ScrollViewMember::horizontalScrollbarMode));
    Store<std::uint8_t>(verticalMode, 0, Load<std::uint8_t>(self, ScrollViewMember::verticalScrollbarMode));
}

IntRect APS5_VABI _ZNK7WebCore6Widget9frameRectEv(const void* self) {
    return Load<IntRect>(self, WidgetMember::frame);
}

void* APS5_VABI _ZNK7WebCore6Widget6parentEv(const void* self) {
    return WeakPointer(self, WidgetMember::parent);
}

void* APS5_VABI _ZNK7WebCore10RenderText8textNodeEv(const void* self) {
    if (Bit(self, RenderObjectMember::flagsByte, RenderObjectMember::isAnonymousMask)) return nullptr;
    return LoadPointer(self, RenderObjectMember::node);
}

void* APS5_VABI _ZNK7WebCore13HitTestResult21innerNonSharedElementEv(const void* self) {
    void* node = LoadPointer(self, HitTestResultMember::innerNonSharedNode);
    if (!node) return nullptr;
    if (HasNodeFlag(node, NodeFlagIsElement)) return node;
    return ParentElement(node);
}

void* APS5_VABI _ZNK7WebCore13HitTestResult10targetNodeEv(const void* self) {
    void* node = LoadPointer(self, HitTestResultMember::innerNode);
    if (!node) return nullptr;
    if (HasNodeFlag(node, NodeFlagIsConnected)) return node;
    void* element = ParentElement(node);
    if (element && HasNodeFlag(element, NodeFlagIsConnected)) return element;
    return node;
}

}
