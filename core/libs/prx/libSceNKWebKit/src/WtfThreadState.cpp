// Derived from Source/WTF/wtf/AutomaticThread.cpp@e12a212a531aeddc11259e8515671cf5188e038d
// Derived from Source/WTF/wtf/text/StringView.cpp@e12a212a531aeddc11259e8515671cf5188e038d
/*
 * Copyright (C) 2016-2020 Apple Inc. All rights reserved.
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

Copyright (C) 2014-2019 Apple Inc. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1.  Redistributions of source code must retain the above copyright
    notice, this list of conditions and the following disclaimer.
2.  Redistributions in binary form must reproduce the above copyright
    notice, this list of conditions and the following disclaimer in the
    documentation and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

*/

#include "WebKitMember.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadStateExports.hpp"

using namespace NKWebKit::WebKitMember;

namespace {

namespace ThreadMember { constexpr std::size_t isWaiting = 42, hasUnderlyingThread = 43; }
namespace ConditionMember { constexpr std::size_t refCount = 0, condition = 4, threads = 8; }
namespace IteratorMember { constexpr std::size_t impl = 0; }

void ConstructCondition(void* self) {
    Store<std::uint32_t>(self, ConditionMember::refCount, 1);
    Store<std::uint8_t>(self, ConditionMember::condition, 0);
    Store(self, ConditionMember::threads, Vector{});
}

void MoveIterator(void* self, void* other) {
    Store(self, IteratorMember::impl, TakePointer(other, IteratorMember::impl));
}

}

extern "C" {

bool APS5_VABI _ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE(const void* self, const void*) {
    return Load<bool>(self, ThreadMember::hasUnderlyingThread) && Load<bool>(self, ThreadMember::isWaiting);
}

void APS5_VABI _ZN3WTF24AutomaticThreadConditionC1Ev(void* self) {
    ConstructCondition(self);
}

void APS5_VABI _ZN3WTF24AutomaticThreadConditionC2Ev(void* self) {
    ConstructCondition(self);
}

void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorC1EOS2_(void* self, void* other) {
    MoveIterator(self, other);
}

void APS5_VABI _ZN3WTF10StringView16GraphemeClusters8IteratorC2EOS2_(void* self, void* other) {
    MoveIterator(self, other);
}

}
