/* Derived from rtc_base/platform_thread.cc@8d78f5de6c27b2c793039989ea381f1428fb0100 */
/*
 *  Copyright (c) 2015 The WebRTC project authors. All Rights Reserved.
 *
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree. An additional intellectual property rights grant can be found
 *  in the file PATENTS.  All contributing project authors may
 *  be found in the AUTHORS file in the root of the source tree.
 */

/*
 * Copyright (c) 2011, The WebRTC project authors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *   * Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *
 *   * Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in
 *     the documentation and/or other materials provided with the
 *     distribution.
 *
 *   * Neither the name of Google nor the names of its contributors may
 *     be used to endorse or promote products derived from this software
 *     without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <stdexcept>

namespace {

WebRtcPlatformThread LoadThread(const WebRtcPlatformThread* thread, const char* function) {
    if (!thread)
        throw std::invalid_argument(function);
    WebRtcPlatformThread copy{};
    if (!GuestCopyIn_nid_no_patch(&copy, thread, sizeof(copy)))
        GuestFault_nid_no_patch(function);
    return copy;
}

void StoreThread(WebRtcPlatformThread* thread, const WebRtcPlatformThread& value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(thread, &value, sizeof(value)))
        GuestFault_nid_no_patch(function);
}

void Finalize(WebRtcPlatformThread* thread, WebRtcPlatformThread& local, const char* function) {
    if (!local.hasHandle)
        return;
    if (local.joinable && _Thrd_join_nid_postfix(local.handle, nullptr) != 0)
        throw std::runtime_error("PlatformThread::Finalize: pthread_join failed");
    local.hasHandle = false;
    StoreThread(thread, local, function);
}

}

extern "C" {

void APS5_VABI _ZN3rtc14PlatformThread8FinalizeEv_nid_postfix(WebRtcPlatformThread* thread) {
    constexpr const char* function = "PlatformThread::Finalize requires a thread";
    WebRtcPlatformThread local = LoadThread(thread, function);
    Finalize(thread, local, function);
}

void APS5_VABI _ZN3rtc14PlatformThreadD1Ev_nid_postfix(WebRtcPlatformThread* thread) {
    constexpr const char* function = "PlatformThread::~PlatformThread requires a thread";
    WebRtcPlatformThread local = LoadThread(thread, function);
    Finalize(thread, local, function);
}

WebRtcPlatformThread* APS5_VABI _ZN3rtc14PlatformThreadaSEOS0__nid_postfix(WebRtcPlatformThread* thread, WebRtcPlatformThread* other) {
    constexpr const char* targetError = "PlatformThread::operator= requires a thread";
    constexpr const char* sourceError = "PlatformThread::operator= requires a source";
    WebRtcPlatformThread target = LoadThread(thread, targetError);
    WebRtcPlatformThread source = LoadThread(other, sourceError);
    Finalize(thread, target, targetError);
    target.handle = source.handle;
    target.hasHandle = source.hasHandle;
    target.joinable = source.joinable;
    source.hasHandle = false;
    StoreThread(thread, target, targetError);
    StoreThread(other, source, sourceError);
    return thread;
}

}
