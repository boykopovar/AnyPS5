/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WTF/wtf/CountingLock.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 * Derived from Source/WTF/wtf/CountingLock.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#include "prx/libSceNKWebKit/include/CountingLockExports.hpp"
#include "prx/libSceNKWebKit/src/WtfLockAlgorithm.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

using NKWebKit::WtfAbi::CountingLock;
using NKWebKit::WtfAbi::LockAlgorithm;

using LockType = std::uint32_t;

constexpr LockType IsHeldBit = 1;
constexpr LockType HasParkedBit = 2;
constexpr LockType CountUnit = 4;

struct CountingLockHooks {
    static LockType LockHook(LockType value) {
        return static_cast<LockType>(value + CountUnit);
    }

    static LockType UnlockHook(LockType value) {
        return value;
    }

    static LockType ParkHook(LockType value) {
        return value;
    }

    static LockType HandoffHook(LockType value) {
        return value;
    }
};

using ExclusiveAlgorithm = LockAlgorithm<LockType, IsHeldBit, HasParkedBit, CountingLockHooks>;

CountingLock& Checked(CountingLock* self, const char* caller) {
    if (!self) throw std::invalid_argument(std::string("WTF::") + caller + ": null pointer");
    return *self;
}

}  // namespace

extern "C" {

void APS5_VABI _ZN3WTF12CountingLock8lockSlowEv(CountingLock* self) {
    ExclusiveAlgorithm::LockSlow(Checked(self, "CountingLock::lockSlow").word);
}

void APS5_VABI _ZN3WTF12CountingLock10unlockSlowEv(CountingLock* self) {
    ExclusiveAlgorithm::UnlockSlow(Checked(self, "CountingLock::unlockSlow").word, false);
}

}
