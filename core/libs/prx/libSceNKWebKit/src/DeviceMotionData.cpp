// Derived from https://github.com/WebKit/WebKit/blob/73a35b43be7ae44c084885bd3fa4b403e59723c8/Source/WebCore/dom/DeviceOrientationData.cpp
/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *  * Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

// Derived from https://github.com/WebKit/WebKit/blob/73a35b43be7ae44c084885bd3fa4b403e59723c8/Source/WebCore/dom/DeviceMotionData.cpp
/*
 * Copyright (C) 2010 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *  * Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/DeviceMotionDataExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::WebCoreAbi::LegacyDeviceMotionData;
using NKWebKit::WebCoreAbi::LegacyDeviceMotionVector;
using NKWebKit::WebCoreAbi::LegacyDeviceOrientationData;
using NKWebKit::WebCoreAbi::LegacyDeviceRef;
using NKWebKit::WebCoreAbi::LegacyOptionalBool;
using NKWebKit::WebCoreAbi::LegacyOptionalDouble;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

template<typename T>
T Copy(const T* optional, const char* caller) {
    if (!optional) throw std::invalid_argument("null WTF::Optional");
    const T loaded = ReadGuest(optional, caller);
    T copy{};
    if (loaded.engaged) {
        copy.engaged = true;
        copy.value = loaded.value;
    }
    return copy;
}

template<typename T>
T* Allocate(const char* caller) {
    auto* object = static_cast<T*>(_ZN3WTF10fastMallocEm(sizeof(T)));
    if (!object) GuestFault_nid_no_patch(caller);
    const unsigned one = 1;
    WriteGuest(&object->refCount, one, caller);
    return object;
}

void ReleaseReference(LegacyDeviceMotionVector* reference) {
    if (reference == nullptr) return;
    try {
        const ErrnoGuard saved;
        if (!GuestWritable_nid_no_patch(reference, sizeof(LegacyDeviceMotionVector))) return;
        reference->deref();
    } catch (...) {
    }
}

struct ConsumedReference {
    LegacyDeviceMotionVector* pointer;

    explicit ConsumedReference(LegacyDeviceMotionVector* value) : pointer(value) {}
    ConsumedReference(const ConsumedReference&) = delete;
    ConsumedReference& operator=(const ConsumedReference&) = delete;
    ~ConsumedReference() { ReleaseReference(pointer); }

    LegacyDeviceMotionVector* Release() {
        LegacyDeviceMotionVector* released = pointer;
        pointer = nullptr;
        return released;
    }
};

LegacyDeviceMotionVector* TakeSlot(LegacyDeviceMotionVector** slot) {
    LegacyDeviceMotionVector* value = nullptr;
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, slot, sizeof(value)))
        throw std::invalid_argument("WTF::RefPtr cannot be moved");
    if (!GuestWritable_nid_no_patch(slot, sizeof(value)))
        throw std::invalid_argument("WTF::RefPtr cannot be moved");
    const LegacyDeviceMotionVector* none = nullptr;
    if (!GuestCopyOut_nid_no_patch(slot, &none, sizeof(none))) {
        static_cast<void>(GuestCopyOut_nid_no_patch(slot, &value, sizeof(value)));
        throw std::invalid_argument("WTF::RefPtr cannot be moved");
    }
    return value;
}

}  // namespace

extern "C" {

LegacyDeviceRef<LegacyDeviceOrientationData> APS5_VABI _ZN7WebCore21DeviceOrientationData6createEN3WTF8OptionalIdEES3_S3_NS2_IbEE(
    const LegacyOptionalDouble* alpha, const LegacyOptionalDouble* beta, const LegacyOptionalDouble* gamma, const LegacyOptionalBool* absolute) {
    const LegacyOptionalDouble alphaValue = Copy(alpha, __func__);
    const LegacyOptionalDouble betaValue = Copy(beta, __func__);
    const LegacyOptionalDouble gammaValue = Copy(gamma, __func__);
    const LegacyOptionalBool absoluteValue = Copy(absolute, __func__);
    auto* data = Allocate<LegacyDeviceOrientationData>(__func__);
    WriteGuest(&data->alpha, alphaValue, __func__);
    WriteGuest(&data->beta, betaValue, __func__);
    WriteGuest(&data->gamma, gammaValue, __func__);
    WriteGuest(&data->absolute, absoluteValue, __func__);
    return LegacyDeviceRef<LegacyDeviceOrientationData>(data);
}

LegacyDeviceRef<LegacyDeviceMotionData> APS5_VABI _ZN7WebCore16DeviceMotionData6createEON3WTF6RefPtrINS0_12AccelerationENS1_13DumbPtrTraitsIS3_EEEES7_ONS2_INS0_12RotationRateENS4_IS8_EEEENS1_8OptionalIdEE(
    LegacyDeviceMotionVector** acceleration, LegacyDeviceMotionVector** accelerationIncludingGravity, LegacyDeviceMotionVector** rotationRate,
    const LegacyOptionalDouble* interval) {
    if (!acceleration || !accelerationIncludingGravity || !rotationRate) throw std::invalid_argument("null WTF::RefPtr");
    const LegacyOptionalDouble intervalValue = Copy(interval, __func__);
    ConsumedReference accelerationReference(TakeSlot(acceleration));
    ConsumedReference accelerationIncludingGravityReference(TakeSlot(accelerationIncludingGravity));
    ConsumedReference rotationRateReference(TakeSlot(rotationRate));
    auto* data = Allocate<LegacyDeviceMotionData>(__func__);
    WriteGuest(&data->acceleration, accelerationReference.Release(), __func__);
    WriteGuest(&data->accelerationIncludingGravity, accelerationIncludingGravityReference.Release(), __func__);
    WriteGuest(&data->rotationRate, rotationRateReference.Release(), __func__);
    WriteGuest(&data->interval, intervalValue, __func__);
    return LegacyDeviceRef<LegacyDeviceMotionData>(data);
}

}
