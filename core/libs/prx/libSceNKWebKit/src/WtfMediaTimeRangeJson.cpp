// Derived from https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/WTF/wtf/MediaTime.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/MediaTime.cpp
// Derived from Source/WTF/wtf/JSONValues.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from Source/WTF/wtf/JSONValues.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2012-2019 Apple Inc. All rights reserved.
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
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2014 University of Washington. All rights reserved.
 * Copyright (C) 2017-2019 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2009 Google Inc. All rights reserved.
 * Copyright (C) 2014 University of Washington. All rights reserved.
 * Copyright (C) 2017-2019 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/MediaExports.hpp"
#include "prx/libSceNKWebKit/include/WtfMediaTimeRangeExports.hpp"
#include "prx/libSceNKWebKit/include/WtfObjectDumpExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace {

using NKWebKit::JsonAbi::MakeString;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::SetValue;
using NKWebKit::JsonAbi::ToJSONString;
using NKWebKit::MediaAbi::MediaTimeRange;
using NKWebKit::WtfAbi::String;
using WTF::MediaTime;

bool HasFlag(const MediaTime& time, unsigned flag) {
    return time.m_timeFlags & flag;
}

void CopyGuestBytes(void* destination, const void* source, std::size_t size, const char* message) {
    const int savedErrno = errno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    const bool readable = GuestReadable_nid_no_patch(source, size) && GuestCopyIn_nid_no_patch(destination, source, size);
    errno = savedErrno;
    if (!readable) throw std::invalid_argument(message);
}

MediaTime ReadTime(const std::uint8_t* bytes) {
    std::int64_t value = 0;
    std::uint32_t scale = 0;
    std::uint8_t flags = 0;
    std::memcpy(&value, bytes, sizeof(value));
    std::memcpy(&scale, bytes + offsetof(MediaTime, m_timeScale), sizeof(scale));
    std::memcpy(&flags, bytes + offsetof(MediaTime, m_timeFlags), sizeof(flags));
    return MediaTime(value, scale, flags);
}

Ref<Object> TimeObject(const MediaTime& time) {
    auto object = _ZN3WTF8JSONImpl6Object6createEv();
    if (HasFlag(time, MediaTime::DoubleValue)) {
        SetValue(*object, MakeString({"value"}), _ZN3WTF8JSONImpl5Value6createEd(_ZNK3WTF9MediaTime8toDoubleEv(&time)));
        return object;
    }

    const bool invalid = !HasFlag(time, MediaTime::Valid);
    if (invalid && !NKWebKit::ProgramBuiltBefore(0x03000000))
        SetValue(*object, MakeString({"invalid"}), _ZN3WTF8JSONImpl5Value6createEb(true));
    else if (invalid || HasFlag(time, MediaTime::Indefinite))
        SetValue(*object, MakeString({"value"}), _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(MakeString({"NaN"})));
    else if (HasFlag(time, MediaTime::PositiveInfinite))
        SetValue(*object, MakeString({"value"}), _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(MakeString({"POSITIVE_INFINITY"})));
    else if (HasFlag(time, MediaTime::NegativeInfinite))
        SetValue(*object, MakeString({"value"}), _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(MakeString({"NEGATIVE_INFINITY"})));
    else
        SetValue(*object, MakeString({"value"}), _ZN3WTF8JSONImpl5Value6createEd(_ZNK3WTF9MediaTime8toDoubleEv(&time)));

    SetValue(*object, MakeString({"numerator"}), _ZN3WTF8JSONImpl5Value6createEd(static_cast<double>(time.m_timeValue)));
    SetValue(*object, MakeString({"denominator"}), _ZN3WTF8JSONImpl5Value6createEi(static_cast<int>(time.m_timeScale)));
    SetValue(*object, MakeString({"flags"}), _ZN3WTF8JSONImpl5Value6createEi(time.m_timeFlags));
    return object;
}

}

extern "C" {

Ref<Object> APS5_VABI _ZNK3WTF9MediaTime12toJSONObjectEv(const MediaTime* self) {
    if (!self) throw std::invalid_argument("null WTF::MediaTime");
    std::uint8_t bytes[sizeof(MediaTime)]{};
    CopyGuestBytes(bytes, self, sizeof(bytes), "WTF::MediaTime::toJSONObject: unreadable MediaTime");
    return TimeObject(ReadTime(bytes));
}

String APS5_VABI _ZNK3WTF14MediaTimeRange12toJSONStringEv(const MediaTimeRange* self) {
    if (!self) throw std::invalid_argument("null WTF::MediaTimeRange");
    std::uint8_t bytes[sizeof(MediaTimeRange)]{};
    CopyGuestBytes(bytes, self, sizeof(bytes), "WTF::MediaTimeRange::toJSONString: unreadable MediaTimeRange");
    auto range = _ZN3WTF8JSONImpl6Object6createEv();
    SetValue(*range, MakeString({"start"}), TimeObject(ReadTime(bytes)));
    SetValue(*range, MakeString({"end"}), TimeObject(ReadTime(bytes + sizeof(MediaTime))));
    return ToJSONString(*range);
}

String APS5_VABI _ZNK3WTF9MediaTime12toJSONStringEv(const MediaTime* self) {
    return ToJSONString(*_ZNK3WTF9MediaTime12toJSONObjectEv(self));
}

}
