// Copyright 2017 The Abseil Authors.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//      https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

/* https://chromium.googlesource.com/chromium/src/third_party/+/d212a71416ad7c6ceca04d6d27dfdd84fd00c04c/abseil-cpp/absl/strings/match.cc */
/* https://chromium.googlesource.com/chromium/src/third_party/+/d212a71416ad7c6ceca04d6d27dfdd84fd00c04c/abseil-cpp/absl/strings/internal/memutil.cc */

#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

constexpr std::size_t ChunkBytes = 256;

unsigned char AsciiLower(unsigned char value) {
    return value >= 'A' && value <= 'Z' ? static_cast<unsigned char>(value - 'A' + 'a') : value;
}

void ReadChunk(unsigned char* destination, const char* data, std::size_t offset, std::size_t bytes) {
    const auto* source = reinterpret_cast<const void*>(reinterpret_cast<std::uintptr_t>(data) + offset);
    const int savedErrno = errno;
    const bool copied = data != nullptr && GuestBytes(source).CopyIn(destination, bytes);
    errno = savedErrno;
    if (!copied)
        throw std::invalid_argument("absl::EqualsIgnoreCase requires readable strings");
}

}

extern "C" {

bool APS5_VABI _ZN4absl16EqualsIgnoreCaseENSt8__sce_v217basic_string_viewIcNS0_11char_traitsIcEEEES4__nid_postfix(WebRtcStringView piece1, WebRtcStringView piece2) {
    if (piece1.size != piece2.size)
        return false;
    std::array<unsigned char, ChunkBytes> first{};
    std::array<unsigned char, ChunkBytes> second{};
    for (std::size_t offset = 0; offset < piece1.size; offset += ChunkBytes) {
        const std::size_t bytes = std::min(ChunkBytes, piece1.size - offset);
        ReadChunk(first.data(), piece1.data, offset, bytes);
        ReadChunk(second.data(), piece2.data, offset, bytes);
        for (std::size_t index = 0; index < bytes; ++index) {
            if (first[index] != second[index] && AsciiLower(first[index]) != AsciiLower(second[index]))
                return false;
        }
    }
    return true;
}

}
