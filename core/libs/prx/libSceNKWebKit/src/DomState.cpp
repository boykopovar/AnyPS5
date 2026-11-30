// Derived from Source/WebCore/dom/Node.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/Node.h@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/page/DOMWindow.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/ContextDestructionObserver.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/NamedNodeMap.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/css/CSSComputedStyleDeclaration.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/css/CSSRule.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/MouseRelatedEvent.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/MessagePort.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/loader/cache/CachedResourceHandle.h@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/history/BackForwardItemIdentifier.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/SimpleRange.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/BoundaryPoint.h@e12a212a531aeddc11259e8515671cf5188e038d
/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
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
 */

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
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
 * Copyright (C) 2006-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies)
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
 * Copyright (C) 2008 Apple Inc. All Rights Reserved.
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
 *
 */

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Peter Kelly (pmk@post.com)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009, 2013 Apple Inc. All rights reserved.
 *           (C) 2007 Eric Seidel (eric@webkit.org)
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
 */

/*
 * Copyright (C) 2004 Zack Rusin <zack@kde.org>
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2007 Alexey Proskuryakov <ap@webkit.org>
 * Copyright (C) 2007 Nicholas Shanks <webkit@nickshanks.com>
 * Copyright (C) 2011 Sencha, Inc. All rights reserved.
 * Copyright (C) 2013 Adobe Systems Incorporated. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA
 * 02110-1301  USA
 */

/*
 * (C) 1999-2003 Lars Knoll (knoll@kde.org)
 * (C) 2002-2003 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2002, 2005, 2006, 2007, 2012 Apple Inc. All rights reserved.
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
 */

/*
 * Copyright (C) 2001 Peter Kelly (pmk@post.com)
 * Copyright (C) 2001 Tobias Anton (anton@stud.fbi.fh-darmstadt.de)
 * Copyright (C) 2006 Samuel Weinig (sam.weinig@gmail.com)
 * Copyright (C) 2003, 2005, 2006, 2008, 2013 Apple Inc. All rights reserved.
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
 */

/*
 * Copyright (C) 2008 Apple Inc. All Rights Reserved.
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
 *
 */

/*
 * Copyright (C) 2008 Apple Inc. All Rights Reserved.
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
 * Copyright (C) 2020 Apple Inc. All rights reserved.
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

#include "WebKitMember.hpp"
#include "prx/libSceNKWebKit/include/DomStateExports.hpp"

using namespace NKWebKit::WebKitMember;

namespace {

namespace NodeMember { constexpr std::size_t refCountAndParentBit = 24, treeScope = 40; }
constexpr std::uint32_t NodeRefCountIncrement = 2;
namespace TreeScopeMember { constexpr std::size_t documentScope = 8; }
namespace DocumentMember {
constexpr std::size_t scriptExecutionContext = 176;
}
namespace WindowMember { constexpr std::size_t scriptExecutionContext = 120; }
namespace ObserverMember { constexpr std::size_t scriptExecutionContext = 8; }
namespace NamedNodeMapMember { constexpr std::size_t element = 8; }
namespace StyleDeclarationMember { constexpr std::size_t refCount = 28; }
namespace MouseEventMember { constexpr std::size_t clientLocationX = 96, clientLocationY = 100; }
constexpr int LayoutUnitDenominator = 64;
namespace MessagePortMember { constexpr std::size_t mightBeEligibleForGC = 115; }
namespace ResourceHandleBaseMember { constexpr std::size_t resource = 0; }
namespace ItemIdentifierMember { constexpr std::size_t processIdentifier = 0, itemIdentifier = 8; }
constexpr std::uint64_t DeletedIdentifier = ~std::uint64_t{0};
namespace BoundaryPointMember { constexpr std::size_t container = 0, offset = 8, size = 16; }

void RefNode(void* node) {
    Store(node, NodeMember::refCountAndParentBit, Load<std::uint32_t>(node, NodeMember::refCountAndParentBit) + NodeRefCountIncrement);
}

void CopyBoundaryPoint(void* self, std::size_t at, const void* other) {
    void* const container = Load<void*>(other, BoundaryPointMember::container);
    RefNode(container);
    Store(self, at + BoundaryPointMember::container, container);
    Store(self, at + BoundaryPointMember::offset, Load<std::uint32_t>(other, BoundaryPointMember::offset));
}

void MoveBoundaryPoint(void* self, std::size_t at, void* other) {
    Store(self, at + BoundaryPointMember::container, TakePointer(other, BoundaryPointMember::container));
    Store(self, at + BoundaryPointMember::offset, Load<std::uint32_t>(other, BoundaryPointMember::offset));
}

void CopyRange(void* self, const void* start, const void* end) {
    CopyBoundaryPoint(self, 0, start);
    CopyBoundaryPoint(self, BoundaryPointMember::size, end);
}

void MoveRange(void* self, void* start, void* end) {
    MoveBoundaryPoint(self, 0, start);
    MoveBoundaryPoint(self, BoundaryPointMember::size, end);
}

}

extern "C" {

void* APS5_VABI _ZNK7WebCore4Node13ownerDocumentEv(const void* self) {
    void* const document = Load<void*>(Load<void*>(self, NodeMember::treeScope), TreeScopeMember::documentScope);
    return document == self ? nullptr : document;
}

void* APS5_VABI _ZNK7WebCore9DOMWindow8documentEv(const void* self) {
    void* const context = Load<void*>(self, WindowMember::scriptExecutionContext);
    return context ? static_cast<unsigned char*>(context) - DocumentMember::scriptExecutionContext : nullptr;
}

void APS5_VABI _ZN7WebCore26ContextDestructionObserver16contextDestroyedEv(void* self) {
    Store<void*>(self, ObserverMember::scriptExecutionContext, nullptr);
}

void APS5_VABI _ZN7WebCore12NamedNodeMap3refEv(void* self) {
    RefNode(Load<void*>(self, NamedNodeMapMember::element));
}

void APS5_VABI _ZN7WebCore27CSSComputedStyleDeclaration3refEv(void* self) {
    Store(self, StyleDeclarationMember::refCount, Load<std::uint32_t>(self, StyleDeclarationMember::refCount) + 1);
}

void* APS5_VABI _ZN7WebCore7CSSRule10setCssTextERKN3WTF6StringE(void* result, void*, const void*) {
    constexpr std::size_t size = 24, hasValue = 16;
    std::memset(Address(result, 0), 0, size);
    Store(result, hasValue, true);
    return result;
}

int APS5_VABI _ZNK7WebCore17MouseRelatedEvent1xEv(const void* self) {
    return Load<std::int32_t>(self, MouseEventMember::clientLocationX) / LayoutUnitDenominator;
}

int APS5_VABI _ZNK7WebCore17MouseRelatedEvent1yEv(const void* self) {
    return Load<std::int32_t>(self, MouseEventMember::clientLocationY) / LayoutUnitDenominator;
}

bool APS5_VABI _ZNK7WebCore11MessagePort18isLocallyReachableEv(const void* self) {
    return !Load<bool>(self, MessagePortMember::mightBeEligibleForGC);
}

void* APS5_VABI _ZNK7WebCore24CachedResourceHandleBase3getEv(const void* self) {
    return Load<void*>(self, ResourceHandleBaseMember::resource);
}

bool APS5_VABI _ZNK7WebCore24CachedResourceHandleBasentEv(const void* self) {
    return !Load<void*>(self, ResourceHandleBaseMember::resource);
}

std::int64_t APS5_VABI _ZNK7WebCore24CachedResourceHandleBasecvMS0_PNS_14CachedResourceEEv(const void* self) {
    return Load<void*>(self, ResourceHandleBaseMember::resource) ? static_cast<std::int64_t>(ResourceHandleBaseMember::resource) : -1;
}

bool APS5_VABI _ZNK7WebCore25BackForwardItemIdentifier7isValidEv(const void* self) {
    const auto process = Load<std::uint64_t>(self, ItemIdentifierMember::processIdentifier);
    const auto item = Load<std::uint64_t>(self, ItemIdentifierMember::itemIdentifier);
    return (process || item) && process != DeletedIdentifier;
}

void APS5_VABI _ZN7WebCore11SimpleRangeC1ERKNS_13BoundaryPointES3_(void* self, const void* start, const void* end) {
    CopyRange(self, start, end);
}

void APS5_VABI _ZN7WebCore11SimpleRangeC1EONS_13BoundaryPointES2_(void* self, void* start, void* end) {
    MoveRange(self, start, end);
}

void APS5_VABI _ZN7WebCore11SimpleRangeC2ERKNS_13BoundaryPointES3_(void* self, const void* start, const void* end) {
    CopyRange(self, start, end);
}

void APS5_VABI _ZN7WebCore11SimpleRangeC2EONS_13BoundaryPointES2_(void* self, void* start, void* end) {
    MoveRange(self, start, end);
}

}
