/*
 *  Copyright 2020 The WebRTC Project Authors. All rights reserved.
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
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() { errno = savedErrno; }
};

bool* AliveField(WebRtcPendingTaskSafetyFlag* flag) {
    return reinterpret_cast<bool*>(reinterpret_cast<std::uintptr_t>(flag) + offsetof(WebRtcPendingTaskSafetyFlag, alive));
}

const bool* AliveField(const WebRtcPendingTaskSafetyFlag* flag) {
    return reinterpret_cast<const bool*>(reinterpret_cast<std::uintptr_t>(flag) + offsetof(WebRtcPendingTaskSafetyFlag, alive));
}

}

extern "C" {

WebRtcPendingTaskSafetyFlag** APS5_VABI _ZN6webrtc21PendingTaskSafetyFlag6CreateEv_nid_postfix(WebRtcPendingTaskSafetyFlag** result) {
    if (!result)
        throw std::invalid_argument("PendingTaskSafetyFlag::Create requires a result");
    {
        ErrnoGuard guard;
        const GuestArena::HostWrite hostWrite(result, sizeof(*result));
        if (!hostWrite.Open() || !GuestWritable_nid_no_patch(result, sizeof(*result)))
            throw std::invalid_argument("PendingTaskSafetyFlag::Create requires a result");
    }
    auto* flag = static_cast<WebRtcPendingTaskSafetyFlag*>(_Znwm_nid_postfix(sizeof(WebRtcPendingTaskSafetyFlag)));
    const WebRtcPendingTaskSafetyFlag hostFlag{1, true};
    {
        ErrnoGuard guard;
        if (!GuestPtr<WebRtcPendingTaskSafetyFlag>(flag).CopyOut(hostFlag) ||
            !GuestPtr<WebRtcPendingTaskSafetyFlag*>(result).CopyOut(flag)) {
            _ZdlPv_nid_postfix(flag);
            throw std::invalid_argument("PendingTaskSafetyFlag::Create requires a result");
        }
    }
    return result;
}

void APS5_VABI _ZN6webrtc21PendingTaskSafetyFlag11SetNotAliveEv_nid_postfix(WebRtcPendingTaskSafetyFlag* flag) {
    if (!flag)
        throw std::invalid_argument("PendingTaskSafetyFlag::SetNotAlive requires a flag");
    const bool notAlive = false;
    ErrnoGuard guard;
    if (!GuestPtr<bool>(AliveField(flag)).CopyOut(notAlive))
        throw std::invalid_argument("PendingTaskSafetyFlag::SetNotAlive requires a flag");
}

bool APS5_VABI _ZNK6webrtc21PendingTaskSafetyFlag5aliveEv_nid_postfix(const WebRtcPendingTaskSafetyFlag* flag) {
    if (!flag)
        throw std::invalid_argument("PendingTaskSafetyFlag::alive requires a flag");
    bool value = false;
    ErrnoGuard guard;
    if (!GuestPtr<const bool>(AliveField(flag)).CopyIn(value))
        throw std::invalid_argument("PendingTaskSafetyFlag::alive requires a flag");
    return value;
}

}
