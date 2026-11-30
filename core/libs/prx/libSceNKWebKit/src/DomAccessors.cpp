// Derived from Source/WebCore/css/CSSImportRule.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/Element.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/fileapi/FileList.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/html/FormAssociatedElement.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/MessagePort.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/Node.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/SecurityContext.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/StaticNodeList.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/xml/XPathResult.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/bindings/js/JSDOMGuardedObject.h@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/JavaScriptCore/heap/WeakInlines.h@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/dom/Microtasks.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/storage/StorageMap.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WebCore/editing/EditorCommand.cpp@e12a212a531aeddc11259e8515671cf5188e038d
/*
 * (C) 1999-2003 Lars Knoll (knoll@kde.org)
 * (C) 2002-2003 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2002, 2005, 2006, 2008, 2009, 2010, 2012, 2013 Apple Inc. All rights reserved.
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
 *           (C) 2001 Peter Kelly (pmk@post.com)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 *           (C) 2007 David Smith (catfish.man@gmail.com)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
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
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2016 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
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
 * Copyright (C) 2011 Google Inc. All Rights Reserved.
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
 * THIS SOFTWARE IS PROVIDED BY GOOGLE, INC. ``AS IS'' AND ANY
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
 * Copyright (C) 2007, 2010 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2005 Frerich Raabe <raabe@kde.org>
 * Copyright (C) 2006, 2009 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2017-2021 Apple Inc. All rights reserved.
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
 * Copyright (C) 2009, 2012, 2013, 2016 Apple Inc. All rights reserved.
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
 * Copyright (C) 2014 Yoav Weiss (yoav@yoav.ws)
 * Copyright (C) 2015 Akamai Technologies Inc. All rights reserved.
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
 * Copyright (C) 2008-2021 Apple Inc. All Rights Reserved.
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

#include "prx/libSceNKWebKit/src/WebKitFieldAccess.hpp"
#include "prx/libSceNKWebKit/include/DomAccessorsExports.hpp"

#include <atomic>
#include <cstdint>

using namespace NKWebKit::FieldAccess;

namespace {

namespace CSSImportRuleMember { constexpr std::size_t importRule = 24; }
namespace StyleRuleImportMember { constexpr std::size_t strHref = 32; }
namespace ElementMember { constexpr std::size_t rareDataWithBitfields = 72; }
namespace ElementRareDataMember { constexpr std::size_t shadowRoot = 64, beforePseudoElement = 120, afterPseudoElement = 128; }
namespace FileListMember { constexpr std::size_t files = 16; }
namespace FormAssociatedElementMember { constexpr std::size_t form = 16; }
namespace MessagePortMember { constexpr std::size_t refCount = 152; }
namespace NodeMember { constexpr std::size_t rendererWithStyleFlags = 64; }
namespace RenderObjectMember { constexpr std::size_t bitfieldsIsBoxByte = 49; constexpr std::uint8_t isBoxMask = 0x08; }
namespace SecurityContextMember { constexpr std::size_t securityOriginPolicy = 8; }
namespace SecurityOriginPolicyMember { constexpr std::size_t securityOrigin = 8; }
namespace StaticNodeListMember { constexpr std::size_t nodes = 24; }
namespace XPathResultMember { constexpr std::size_t resultType = 64, document = 72, domTreeVersion = 80; }
constexpr std::uint16_t UnorderedNodeIteratorType = 4, OrderedNodeIteratorType = 5;
namespace DocumentMember { constexpr std::size_t domTreeVersion = 808; }
namespace DOMGuardedObjectMember { constexpr std::size_t guarded = 24, globalObject = 32; }
namespace WeakImplMember { constexpr std::size_t jsValue = 0, weakHandleOwner = 8; constexpr std::uintptr_t stateMask = 0x3, live = 0; }
namespace MicrotaskQueueMember { constexpr std::size_t performingMicrotaskCheckpoint = 0, microtaskQueue = 8, vm = 24, checkpointTasks = 32; }
namespace StorageMapMember { constexpr std::size_t impl = 0, implMap = 8; }
namespace EditorCommandMember { constexpr std::size_t command = 0; }
namespace EditorInternalCommandMember { constexpr std::size_t isTextInsertion = 40; }
constexpr std::uint64_t CompactPointerMask = (std::uint64_t{1} << 48) - 1;

void* ElementRareDataMemberOrNull(const void* element, std::size_t offset) {
    const void* rareData = reinterpret_cast<const void*>(Load<std::uint64_t>(element, ElementMember::rareDataWithBitfields) & CompactPointerMask);
    return rareData ? LoadPointer(rareData, offset) : nullptr;
}

bool WeakImplIsLive(const void* impl) {
    return (Load<std::uintptr_t>(impl, WeakImplMember::weakHandleOwner) & WeakImplMember::stateMask) == WeakImplMember::live;
}

std::uint64_t WeakGet(const void* object, std::size_t offset) {
    const void* impl = LoadPointer(object, offset);
    if (!impl || !WeakImplIsLive(impl)) return 0;
    return Load<std::uint64_t>(impl, WeakImplMember::jsValue);
}

void StoreEmptyVector(void* object, std::size_t offset) {
    Store<void*>(object, offset + VectorBuffer, nullptr);
    Store<std::uint32_t>(object, offset + VectorCapacity, 0);
    Store<std::uint32_t>(object, offset + VectorSize, 0);
}

void* CopyString(void** result, const void* impl) {
    if (impl) Store(const_cast<void*>(impl), 0, Load<std::uint32_t>(impl, 0) + 2);
    *result = const_cast<void*>(impl);
    return result;
}

}

extern "C" {

void* APS5_VABI _ZNK7WebCore13CSSImportRule4hrefEv(void** result, const void* self) {
    const void* importRule = LoadPointer(self, CSSImportRuleMember::importRule);
    return CopyString(result, LoadPointer(importRule, StyleRuleImportMember::strHref));
}

void* APS5_VABI _ZNK7WebCore7Element18afterPseudoElementEv(const void* self) {
    return ElementRareDataMemberOrNull(self, ElementRareDataMember::afterPseudoElement);
}

void* APS5_VABI _ZNK7WebCore7Element19beforePseudoElementEv(const void* self) {
    return ElementRareDataMemberOrNull(self, ElementRareDataMember::beforePseudoElement);
}

void* APS5_VABI _ZNK7WebCore7Element10shadowRootEv(const void* self) {
    return ElementRareDataMemberOrNull(self, ElementRareDataMember::shadowRoot);
}

void* APS5_VABI _ZNK7WebCore8FileList4itemEj(const void* self, unsigned index) {
    if (index >= Load<std::uint32_t>(self, FileListMember::files + VectorSize)) return nullptr;
    const auto* files = static_cast<const unsigned char*>(LoadPointer(self, FileListMember::files + VectorBuffer));
    return LoadPointer(files + std::size_t{index} * sizeof(void*), 0);
}

void* APS5_VABI _ZNK7WebCore21FormAssociatedElement4formEv(const void* self) {
    return WeakPointer(self, FormAssociatedElementMember::form);
}

void APS5_VABI _ZNK7WebCore11MessagePort3refEv(const void* self) {
    std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(Address(self, MessagePortMember::refCount))).fetch_add(1);
}

void* APS5_VABI _ZNK7WebCore4Node9renderBoxEv(const void* self) {
    void* renderer = reinterpret_cast<void*>(Load<std::uint64_t>(self, NodeMember::rendererWithStyleFlags) & CompactPointerMask);
    return renderer && Bit(renderer, RenderObjectMember::bitfieldsIsBoxByte, RenderObjectMember::isBoxMask) ? renderer : nullptr;
}

void* APS5_VABI _ZNK7WebCore15SecurityContext14securityOriginEv(const void* self) {
    const void* policy = LoadPointer(self, SecurityContextMember::securityOriginPolicy);
    return policy ? LoadPointer(policy, SecurityOriginPolicyMember::securityOrigin) : nullptr;
}

void* APS5_VABI _ZNK7WebCore14StaticNodeList4itemEj(const void* self, unsigned index) {
    if (index >= Load<std::uint32_t>(self, StaticNodeListMember::nodes + VectorSize)) return nullptr;
    const auto* nodes = static_cast<const unsigned char*>(LoadPointer(self, StaticNodeListMember::nodes + VectorBuffer));
    return LoadPointer(nodes + std::size_t{index} * sizeof(void*), 0);
}

bool APS5_VABI _ZNK7WebCore11XPathResult20invalidIteratorStateEv(const void* self) {
    const auto resultType = Load<std::uint16_t>(self, XPathResultMember::resultType);
    if (resultType != UnorderedNodeIteratorType && resultType != OrderedNodeIteratorType) return false;
    const void* document = LoadPointer(self, XPathResultMember::document);
    return Load<std::uint64_t>(document, DocumentMember::domTreeVersion) != Load<std::uint64_t>(self, XPathResultMember::domTreeVersion);
}

std::uint64_t APS5_VABI _ZNK7WebCore16DOMGuardedObject13guardedObjectEv(const void* self) {
    return WeakGet(self, DOMGuardedObjectMember::guarded);
}

void* APS5_VABI _ZNK7WebCore16DOMGuardedObject12globalObjectEv(const void* self) {
    return reinterpret_cast<void*>(WeakGet(self, DOMGuardedObjectMember::globalObject));
}

bool APS5_VABI _ZNK7WebCore16DOMGuardedObject7isEmptyEv(const void* self) {
    const void* impl = LoadPointer(self, DOMGuardedObjectMember::guarded);
    return !impl || !Load<std::uint64_t>(impl, WeakImplMember::jsValue) || !WeakImplIsLive(impl);
}

void APS5_VABI _ZN7WebCore14MicrotaskQueueC1ERN3JSC2VME(void* self, void* vm) {
    Store<std::uint8_t>(self, MicrotaskQueueMember::performingMicrotaskCheckpoint, 0);
    StoreEmptyVector(self, MicrotaskQueueMember::microtaskQueue);
    Ref(vm);
    Store(self, MicrotaskQueueMember::vm, vm);
    StoreEmptyVector(self, MicrotaskQueueMember::checkpointTasks);
}

void APS5_VABI _ZN7WebCore14MicrotaskQueueC2ERN3JSC2VME(void* self, void* vm) {
    _ZN7WebCore14MicrotaskQueueC1ERN3JSC2VME(self, vm);
}

unsigned APS5_VABI _ZNK7WebCore10StorageMap6lengthEv(const void* self) {
    return HashTableKeyCount(LoadPointer(LoadPointer(self, StorageMapMember::impl), StorageMapMember::implMap));
}

bool APS5_VABI _ZNK7WebCore6Editor7Command15isTextInsertionEv(const void* self) {
    const void* command = LoadPointer(self, EditorCommandMember::command);
    return command && LoadBool(command, EditorInternalCommandMember::isTextInsertion);
}

}
