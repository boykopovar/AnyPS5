#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl3/include/PkeyState.hpp"
#include "prx/libSceLibreSsl3/include/RsaCrypto.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int KeyBytes = 128;

constexpr unsigned char KeyModulus[] {
    0xca, 0x57, 0x10, 0x4f, 0xda, 0xd5, 0x33, 0x74, 0x0a, 0xe1, 0x70, 0xda, 0x24, 0xdf, 0x24, 0x56,
    0x65, 0xdd, 0x8b, 0x31, 0xe6, 0x16, 0xc5, 0x8f, 0x43, 0x48, 0xf9, 0xd8, 0xfe, 0xca, 0x0e, 0xf3,
    0xcb, 0xf6, 0xc0, 0x45, 0x04, 0x0b, 0x02, 0xed, 0xaf, 0xbc, 0x0a, 0x55, 0xa8, 0xc2, 0xa7, 0x7b,
    0x9f, 0x8f, 0xd6, 0x7f, 0xf7, 0x92, 0xe7, 0x6d, 0x83, 0xd8, 0x4a, 0xd4, 0x79, 0xad, 0x8a, 0xf0,
    0x72, 0x23, 0x9a, 0xe0, 0x0e, 0x34, 0x8b, 0x7b, 0x58, 0x73, 0xbc, 0xb1, 0x93, 0x53, 0x21, 0xc7,
    0x1d, 0x27, 0xc0, 0x3d, 0x0d, 0x7d, 0x47, 0x3f, 0x24, 0x4e, 0xa8, 0xeb, 0xce, 0x79, 0xa1, 0x49,
    0xe6, 0x7d, 0x32, 0xe7, 0x00, 0x6c, 0x56, 0x14, 0xff, 0xe5, 0xb7, 0x52, 0xf3, 0x6c, 0x0f, 0x76,
    0x2d, 0x96, 0x67, 0x1d, 0x4d, 0x87, 0x27, 0x7d, 0xcb, 0x43, 0x1f, 0x42, 0xe9, 0x4f, 0x14, 0xaf,
};

constexpr unsigned char KeyPrivateExponent[] {
    0x68, 0x66, 0xa9, 0xd4, 0xfa, 0x2d, 0x9d, 0x81, 0xd7, 0x87, 0x60, 0xea, 0x3d, 0xb2, 0x21, 0x16,
    0xaf, 0x32, 0xb3, 0x7a, 0x88, 0xa4, 0xe1, 0x44, 0xbd, 0x4b, 0xef, 0x16, 0x66, 0xc8, 0xad, 0x14,
    0x5f, 0xfe, 0x2e, 0x50, 0xad, 0xf8, 0x5c, 0x87, 0x75, 0x70, 0x49, 0xc8, 0xce, 0xed, 0xb8, 0xeb,
    0x11, 0x76, 0x6f, 0x0f, 0xd2, 0x17, 0x2b, 0x70, 0x17, 0x62, 0x47, 0xa2, 0x00, 0x32, 0x6a, 0x08,
    0x20, 0xcb, 0x79, 0xf2, 0xba, 0x1a, 0x83, 0xfb, 0x35, 0x65, 0x86, 0xfd, 0x62, 0xb2, 0x27, 0x8d,
    0x91, 0x4d, 0x88, 0x6b, 0x16, 0x0c, 0xa2, 0xf5, 0x27, 0x85, 0xa8, 0x1b, 0x48, 0x42, 0xc3, 0x7c,
    0x56, 0x8b, 0x85, 0x47, 0x15, 0x72, 0xf6, 0x3f, 0x7b, 0xff, 0x7f, 0x25, 0xbf, 0x7e, 0x0f, 0x34,
    0x32, 0xec, 0x5d, 0xb6, 0x1f, 0x46, 0x5c, 0xe4, 0xf5, 0xd9, 0x61, 0x1e, 0xac, 0xad, 0x8e, 0x11,
};

constexpr unsigned char SmallModulus[] {
    0xba, 0x60, 0x37, 0xd9, 0x61, 0x16, 0xb3, 0x05, 0xa1, 0xce, 0x1f, 0xc2, 0xb1, 0x00, 0x88, 0xe7,
    0x02, 0x98, 0x9f, 0x29, 0x1d, 0x59, 0x70, 0x5c, 0xd6, 0x73, 0xb3, 0x39, 0x90, 0xbb, 0xa8, 0xe2,
    0xa7, 0x54, 0x40, 0x54, 0x75, 0x9f, 0xaf, 0xd0, 0xbe, 0x00, 0xc7, 0x75, 0x3c, 0xc8, 0xa5, 0xe4,
    0xf4, 0xfb, 0xc0, 0x4a, 0x49, 0x80, 0xc1, 0xb7, 0xfd, 0xec, 0x86, 0x85, 0xf7, 0x80, 0xe3, 0x1b,
};

constexpr unsigned char SmallPrivateExponent[] {
    0x4c, 0x48, 0x65, 0x93, 0x8b, 0xb1, 0x86, 0xc4, 0x9f, 0x5d, 0x86, 0x92, 0x61, 0x70, 0x1e, 0x98,
    0xae, 0xef, 0x58, 0xf5, 0xb3, 0x15, 0x90, 0x6f, 0xef, 0x36, 0x9b, 0xfc, 0xcb, 0xc8, 0x83, 0x6e,
    0xce, 0xa6, 0xff, 0x10, 0x4f, 0x51, 0xa9, 0x54, 0x5c, 0x33, 0xc7, 0xf2, 0x5b, 0x4d, 0x8f, 0x71,
    0x98, 0x80, 0xa0, 0x40, 0x9f, 0xed, 0xc7, 0xd0, 0x47, 0x34, 0x4a, 0x06, 0x37, 0xfb, 0x9b, 0xc1,
};

constexpr unsigned char Sha1DigestDirect[] {
    0xb8, 0xee, 0xae, 0x4e, 0x78, 0xd4, 0x63, 0x6f, 0xfb, 0xaa, 0xfd, 0x2d, 0x5b, 0x27, 0xef, 0x64,
    0x2e, 0x9a, 0x52, 0x8d,
};

constexpr unsigned char Sha1SignatureDirect[] {
    0x5b, 0x19, 0x30, 0x84, 0x21, 0xad, 0xda, 0x76, 0x9d, 0xbc, 0x0c, 0x7a, 0x75, 0x5f, 0x3c, 0xab,
    0xa5, 0x40, 0xd4, 0xaa, 0xd4, 0x43, 0x2d, 0x95, 0x3d, 0xfa, 0x3d, 0x17, 0xa8, 0x6d, 0x0d, 0x43,
    0x3f, 0x5c, 0xfa, 0x8a, 0xf9, 0x0b, 0xd1, 0x2b, 0xab, 0x9b, 0xb2, 0x38, 0x6c, 0x7b, 0x08, 0x72,
    0x9a, 0xb2, 0x89, 0xb7, 0x45, 0x03, 0xd0, 0x08, 0x0b, 0x62, 0x96, 0x00, 0x3a, 0x82, 0x1d, 0xc7,
    0x78, 0xa1, 0x3b, 0xcf, 0x13, 0xbb, 0x6c, 0xe4, 0xfb, 0xb2, 0xbf, 0x9e, 0x8a, 0xb9, 0xc7, 0x94,
    0x05, 0x1b, 0x97, 0xf2, 0x0c, 0x09, 0x32, 0x45, 0xc7, 0x7f, 0x51, 0xb4, 0xc4, 0xe3, 0x1f, 0xc6,
    0xc7, 0x25, 0xc4, 0xcd, 0x48, 0x42, 0x15, 0xec, 0xd3, 0xdb, 0x1b, 0x60, 0xcb, 0x31, 0xd4, 0x02,
    0x20, 0x01, 0x81, 0x18, 0xb7, 0xd5, 0xc5, 0x93, 0xec, 0xcc, 0xe5, 0x48, 0xe9, 0x78, 0x6c, 0xf9,
};

constexpr unsigned char Sha1DigestFlipped[] {
    0x48, 0x32, 0xb1, 0x87, 0x28, 0x3d, 0x97, 0x5e, 0xb5, 0x45, 0xc6, 0xa4, 0xd6, 0x98, 0x10, 0xa6,
    0x49, 0x6e, 0x41, 0xa5,
};

constexpr unsigned char Sha1SignatureFlipped[] {
    0x20, 0x83, 0x35, 0x2a, 0xdf, 0x38, 0x5d, 0xf7, 0xa6, 0x62, 0xab, 0x36, 0x81, 0x0e, 0xef, 0x02,
    0x2c, 0x01, 0xe7, 0xe0, 0x5e, 0xe8, 0x7a, 0xb7, 0x89, 0x8b, 0xe3, 0x06, 0xfb, 0x71, 0x88, 0x79,
    0xe3, 0x7b, 0x97, 0x89, 0x31, 0xa1, 0x35, 0x78, 0x85, 0xaa, 0x80, 0xff, 0x11, 0xbe, 0xd2, 0x90,
    0x04, 0x4a, 0x20, 0x47, 0xd1, 0xce, 0x39, 0x06, 0x2e, 0x6b, 0xb7, 0x0d, 0xf5, 0xf1, 0x04, 0x91,
    0xfc, 0xde, 0x17, 0x80, 0x1c, 0x3f, 0x17, 0xee, 0xca, 0x92, 0x6e, 0xc0, 0xbe, 0x74, 0x3d, 0xfb,
    0x1f, 0x3d, 0x54, 0x24, 0xd7, 0x06, 0xb6, 0x50, 0x5c, 0xec, 0xa8, 0x29, 0x3e, 0x5c, 0xc8, 0xca,
    0x9f, 0x3a, 0x16, 0x9c, 0xfe, 0x6f, 0x0b, 0x86, 0x96, 0x86, 0x2f, 0xde, 0x39, 0x0d, 0x62, 0x6e,
    0x2f, 0x4b, 0x7f, 0x24, 0x38, 0xc1, 0xfc, 0xad, 0xdb, 0x3f, 0xb9, 0x8c, 0xe5, 0xf7, 0xe0, 0xdb,
};

constexpr unsigned char Sha256DigestDirect[] {
    0xe1, 0x36, 0x54, 0x3d, 0x94, 0xb6, 0xa9, 0xc6, 0xf4, 0xa0, 0x12, 0xf9, 0xdb, 0xc1, 0x1d, 0xe9,
    0xcd, 0x6a, 0xe5, 0x2d, 0xb1, 0x5c, 0xc7, 0x66, 0x72, 0x76, 0xe3, 0xaa, 0x88, 0xdd, 0xb3, 0xe6,
};

constexpr unsigned char Sha256SignatureDirect[] {
    0x43, 0xed, 0x2b, 0x81, 0x63, 0x4a, 0x14, 0x31, 0x6c, 0xce, 0xb1, 0xa2, 0xea, 0x8f, 0x1b, 0x53,
    0xe2, 0xe6, 0xf4, 0x17, 0x8e, 0xc7, 0x8f, 0x8f, 0xf2, 0x2c, 0x80, 0xd1, 0x38, 0x2b, 0xc3, 0x98,
    0x73, 0x79, 0xb7, 0x9b, 0x6b, 0x94, 0x7f, 0x87, 0x30, 0x07, 0x25, 0xe5, 0x8d, 0xde, 0xc5, 0x79,
    0x81, 0x5e, 0x0a, 0x80, 0x76, 0x59, 0x0e, 0x1b, 0xb1, 0x04, 0x6d, 0x29, 0xc3, 0xed, 0xb6, 0x15,
    0xa4, 0x45, 0xd2, 0x49, 0xe4, 0xc3, 0xef, 0x8e, 0xe3, 0xa1, 0xfa, 0x13, 0xce, 0xb9, 0xa5, 0xfa,
    0xf7, 0x51, 0x98, 0x4f, 0x2e, 0x79, 0xbd, 0xe4, 0xbf, 0x48, 0xbb, 0x50, 0x88, 0x96, 0x47, 0x1d,
    0xab, 0xc9, 0xc0, 0x5c, 0x77, 0x9a, 0xda, 0xcb, 0x89, 0x5e, 0x6b, 0x7a, 0x18, 0xa9, 0x58, 0x80,
    0x54, 0x2c, 0x2d, 0xcc, 0x10, 0x4d, 0x16, 0x38, 0x53, 0x06, 0x43, 0x79, 0xc8, 0x8c, 0xa0, 0x94,
};

constexpr unsigned char Sha256DigestFlipped[] {
    0x04, 0x17, 0x17, 0x00, 0x7a, 0xb1, 0xfb, 0xee, 0x0d, 0xf4, 0xed, 0x8d, 0xf5, 0x59, 0x0c, 0x16,
    0x89, 0xc7, 0x5a, 0x7f, 0xdd, 0xf3, 0x56, 0xc2, 0xc8, 0x48, 0xe0, 0xd6, 0xd6, 0x7b, 0x1a, 0x3a,
};

constexpr unsigned char Sha256SignatureFlipped[] {
    0x3c, 0x3d, 0x27, 0xe0, 0x2b, 0xd8, 0x03, 0x4f, 0x59, 0xd3, 0x0e, 0x8b, 0x58, 0x8a, 0x2d, 0x7c,
    0x02, 0x2b, 0x93, 0x02, 0x0f, 0x95, 0x9e, 0xb3, 0x1d, 0x73, 0x81, 0x3c, 0x0f, 0x20, 0x71, 0x44,
    0x88, 0x23, 0x2a, 0x35, 0xbe, 0x4e, 0x8b, 0x5c, 0xc0, 0x30, 0xd5, 0x62, 0x47, 0x65, 0x95, 0xa8,
    0x90, 0x11, 0x2c, 0x88, 0xda, 0x3a, 0x61, 0xa1, 0x25, 0xad, 0xd6, 0xa9, 0x97, 0x57, 0xd0, 0x3d,
    0x44, 0x91, 0x91, 0x83, 0x47, 0xb5, 0x57, 0x22, 0x43, 0x26, 0x49, 0x10, 0x3d, 0x7f, 0x2c, 0x8d,
    0x8c, 0xe5, 0x13, 0xe6, 0xbd, 0x82, 0x02, 0x33, 0xf6, 0xe3, 0xf6, 0xb2, 0x4c, 0x82, 0xed, 0x97,
    0xf0, 0x68, 0x6c, 0x49, 0x1f, 0x8b, 0xc3, 0x91, 0x0e, 0xa1, 0x7e, 0x1e, 0x17, 0x6d, 0x70, 0x7e,
    0x9d, 0x06, 0x67, 0xfb, 0xdf, 0x94, 0x4a, 0x1d, 0xe7, 0x47, 0x34, 0x64, 0x50, 0xcf, 0x18, 0x88,
};

constexpr unsigned char NoPaddingSignature[] {
    0x49, 0xb7, 0xd7, 0x03, 0x29, 0x7f, 0xbe, 0x6e, 0x7d, 0xd5, 0xac, 0x7c, 0x86, 0x24, 0xb0, 0x20,
    0xcd, 0x68, 0x89, 0x39, 0xd4, 0x22, 0xa9, 0x36, 0x52, 0x05, 0x4a, 0x1c, 0xff, 0x5f, 0x54, 0x54,
    0x7b, 0xd4, 0xec, 0x50, 0xf2, 0x2f, 0x08, 0x0b, 0x40, 0xd5, 0xce, 0x50, 0xa8, 0x97, 0xaa, 0xc6,
    0x2f, 0x84, 0xa6, 0xa0, 0x4f, 0xd2, 0x8f, 0xa5, 0x8a, 0x62, 0xdd, 0xa8, 0x77, 0xaa, 0x8c, 0x42,
    0x1f, 0x8c, 0x5f, 0xae, 0x3c, 0x95, 0x64, 0x0e, 0x1b, 0x43, 0x46, 0x2f, 0xbd, 0x4f, 0xbb, 0x9f,
    0x39, 0x5c, 0x0a, 0x3b, 0x06, 0xe3, 0x23, 0xf9, 0x40, 0x5c, 0x06, 0xc5, 0xa3, 0xbe, 0x59, 0x67,
    0xcd, 0xb5, 0x17, 0xd7, 0xdc, 0x45, 0x27, 0x84, 0xc5, 0xf4, 0xb5, 0x69, 0xce, 0xee, 0x48, 0x2a,
    0x80, 0xf1, 0x6c, 0x58, 0xbb, 0xd9, 0xe7, 0x00, 0x84, 0x7a, 0x58, 0x5c, 0xf6, 0xf3, 0x1a, 0xa5,
};

constexpr unsigned char SingleFillSignature[] {
    0x0c, 0xd8, 0xd9, 0x44, 0x71, 0x56, 0xf0, 0x79, 0x92, 0xac, 0x3e, 0xfd, 0xda, 0x46, 0xb8, 0xbd,
    0xf3, 0x3e, 0x35, 0xd3, 0xf4, 0x53, 0x7b, 0x25, 0xf3, 0x80, 0x2b, 0x9b, 0xc9, 0xe6, 0x25, 0x23,
    0x83, 0x73, 0x73, 0x43, 0x61, 0xb4, 0x55, 0x06, 0xa3, 0xc0, 0xba, 0xb6, 0xc4, 0xf6, 0xc2, 0x73,
    0xba, 0x77, 0xc2, 0xd1, 0xcc, 0x94, 0x24, 0x4f, 0x18, 0x5c, 0xd8, 0xa5, 0xc2, 0xb4, 0x32, 0x59,
    0x46, 0x3d, 0x05, 0xa0, 0xf4, 0xcc, 0xdf, 0x2c, 0xee, 0x95, 0x26, 0x8b, 0x6c, 0x4e, 0x18, 0x6c,
    0xa4, 0x9b, 0x63, 0x18, 0x9c, 0x80, 0x32, 0x38, 0x43, 0xfe, 0x34, 0xae, 0x74, 0xbc, 0x73, 0xeb,
    0x40, 0xda, 0x79, 0x73, 0x4c, 0x5c, 0x57, 0xd3, 0xb6, 0x7c, 0xb0, 0xd2, 0x8c, 0x89, 0xe9, 0x98,
    0x4c, 0x89, 0x6d, 0xb7, 0x73, 0xac, 0xc6, 0x95, 0xe3, 0x2e, 0xc6, 0xfe, 0x3e, 0xec, 0x04, 0xa5,
};
constexpr unsigned char BadTrailerSignature[] {
    0x0e, 0xb3, 0x21, 0x64, 0xd1, 0xeb, 0xb3, 0xdc, 0x30, 0xe2, 0x38, 0xf1, 0x73, 0x5c, 0xd3, 0xe1,
    0xf0, 0x0b, 0x20, 0x70, 0x9f, 0xe1, 0xbb, 0x9d, 0xde, 0xd8, 0x95, 0x8d, 0x86, 0xdf, 0x60, 0x39,
    0xcb, 0xdf, 0x56, 0x51, 0xbf, 0x0f, 0x25, 0x2e, 0x0e, 0xc1, 0x2b, 0xeb, 0x5e, 0xa3, 0x0c, 0x8f,
    0xea, 0x0b, 0xbf, 0x37, 0x96, 0x9f, 0xd2, 0xb4, 0x4c, 0xf3, 0x9a, 0xa7, 0x6c, 0x6c, 0xf1, 0x3e,
    0x38, 0x8b, 0x88, 0x37, 0xaf, 0x47, 0x67, 0x9a, 0x67, 0x88, 0xa3, 0x14, 0xdc, 0xfa, 0x54, 0x16,
    0x72, 0x23, 0x23, 0x02, 0x18, 0x67, 0x32, 0xe4, 0x15, 0x6e, 0xad, 0xce, 0x34, 0x16, 0x47, 0x73,
    0x5b, 0xc1, 0xb3, 0xca, 0x37, 0x68, 0xf9, 0x32, 0x6e, 0x67, 0x4f, 0x66, 0x3a, 0xbd, 0x51, 0x54,
    0x83, 0x91, 0x69, 0x52, 0x90, 0x95, 0x96, 0x55, 0x90, 0xb8, 0x09, 0x80, 0x77, 0x5d, 0xa0, 0xed,
};

constexpr unsigned char BadPaddingSignature[] {
    0xa7, 0xd8, 0xc3, 0x60, 0x6c, 0x9c, 0xb7, 0x3b, 0x98, 0xdc, 0xd4, 0x59, 0xd2, 0x9f, 0x9f, 0x83,
    0xd6, 0x7b, 0xa5, 0x31, 0x77, 0x30, 0x58, 0xa8, 0x58, 0xe1, 0xe6, 0xbd, 0xad, 0x5c, 0xaa, 0x5e,
    0x1c, 0x2a, 0x8a, 0x41, 0x9b, 0xca, 0x40, 0x1e, 0x38, 0x25, 0x61, 0x27, 0xd6, 0x55, 0x50, 0x4e,
    0xce, 0xea, 0x59, 0xa3, 0xc9, 0x60, 0x33, 0x82, 0x56, 0x6a, 0x06, 0xd2, 0x36, 0x42, 0x07, 0x1e,
    0x14, 0x95, 0x66, 0xc7, 0xa3, 0x35, 0x92, 0x07, 0xb7, 0x48, 0x93, 0xf6, 0x74, 0x77, 0x3f, 0x10,
    0x15, 0x30, 0x10, 0x2b, 0xfa, 0x1a, 0x3c, 0x5c, 0x37, 0x05, 0xc4, 0xf5, 0xe0, 0x06, 0xbd, 0x2c,
    0x34, 0x89, 0x6f, 0x28, 0xf0, 0xa5, 0xad, 0x40, 0x99, 0xe9, 0x77, 0x84, 0xee, 0xd6, 0xe6, 0xf5,
    0x96, 0x03, 0x86, 0x9d, 0x63, 0x6c, 0x4f, 0xd0, 0x8b, 0x14, 0xd5, 0xbd, 0x92, 0x23, 0x3d, 0x4d,
};

constexpr unsigned char EmptyPaddingSignature[] {
    0xa2, 0x0a, 0x94, 0x63, 0x62, 0xa5, 0x31, 0x4d, 0x61, 0x64, 0x9d, 0x04, 0x02, 0x3f, 0x6b, 0x7c,
    0xde, 0x8b, 0xad, 0xd5, 0x5f, 0xec, 0x7d, 0x0f, 0x01, 0xcf, 0x8c, 0xbe, 0xa5, 0xea, 0x4f, 0x83,
    0xb1, 0x9a, 0x6f, 0xc1, 0xde, 0xde, 0x4c, 0x8f, 0xdc, 0xc6, 0x7b, 0xe5, 0xae, 0xee, 0x16, 0x17,
    0xce, 0x46, 0xf6, 0xa3, 0x91, 0x49, 0xad, 0x3d, 0x98, 0xf9, 0x3e, 0x59, 0xfc, 0xcc, 0x77, 0x98,
    0xc6, 0x82, 0x8d, 0xe9, 0x19, 0xa7, 0x42, 0xf0, 0xf5, 0x47, 0x24, 0x41, 0x11, 0xe8, 0x91, 0x42,
    0xf7, 0x4c, 0x14, 0xc7, 0x7b, 0x6c, 0x60, 0xb8, 0xf8, 0x60, 0x65, 0x61, 0xdb, 0x1a, 0x5c, 0x16,
    0xa8, 0x3b, 0x5e, 0x25, 0x4e, 0x30, 0x17, 0x46, 0x50, 0xda, 0xb7, 0xa9, 0xab, 0x20, 0x1f, 0xf3,
    0x83, 0x34, 0x30, 0x45, 0xb6, 0x4a, 0xd0, 0x19, 0xa2, 0x3d, 0xf7, 0x56, 0x70, 0x4d, 0x0d, 0x75,
};

constexpr unsigned char BadHeaderSignature[] {
    0x6c, 0x9b, 0xe6, 0xa1, 0x75, 0x2c, 0x25, 0xec, 0x82, 0x4f, 0x21, 0xfa, 0x20, 0x07, 0x29, 0x0b,
    0x23, 0x34, 0x4a, 0xb8, 0x91, 0x77, 0xe3, 0xeb, 0x2a, 0x73, 0x26, 0xbc, 0x5e, 0x5b, 0x4a, 0x57,
    0xa9, 0x16, 0xe3, 0xc5, 0x81, 0x1c, 0x66, 0x7e, 0xf5, 0x95, 0xbe, 0x72, 0x2d, 0xa5, 0x6c, 0x21,
    0xab, 0x2a, 0xd0, 0x1f, 0x6e, 0x56, 0x3e, 0xb6, 0x01, 0x69, 0x4b, 0xff, 0xaf, 0x80, 0x08, 0x08,
    0xe1, 0x79, 0xeb, 0x16, 0xab, 0x35, 0xca, 0x6f, 0xe4, 0xd6, 0x0d, 0xee, 0x24, 0x9b, 0xb8, 0xe2,
    0x2b, 0x5c, 0xee, 0xdc, 0xe0, 0x22, 0xe3, 0x49, 0xff, 0x12, 0x51, 0xea, 0x26, 0x9d, 0x26, 0x31,
    0x96, 0x71, 0xd2, 0xaf, 0x5e, 0xa2, 0x7c, 0x75, 0x5c, 0xc2, 0x04, 0x5c, 0x71, 0x2c, 0x0b, 0xa3,
    0x29, 0x1d, 0x75, 0x47, 0xd6, 0xe7, 0xfe, 0xcb, 0x7b, 0x0e, 0x65, 0xb0, 0xc7, 0xc6, 0x99, 0x87,
};

constexpr unsigned char MismatchSignature[] {
    0x4d, 0xf5, 0xf6, 0x3a, 0x85, 0x0a, 0xbc, 0x2d, 0x38, 0x28, 0x8d, 0x55, 0x82, 0x47, 0x76, 0x8e,
    0x78, 0xfa, 0x13, 0x26, 0xfd, 0x2d, 0x2e, 0xbd, 0xec, 0x5a, 0x3e, 0x56, 0xef, 0xfc, 0xd6, 0xd1,
    0x54, 0xbb, 0x0b, 0xb4, 0x52, 0x78, 0x01, 0xde, 0xb0, 0xed, 0x1e, 0x1c, 0x85, 0x96, 0x23, 0x42,
    0x13, 0x3c, 0xf9, 0xbd, 0x94, 0x85, 0x21, 0xcf, 0xa3, 0x8d, 0xa3, 0x69, 0x01, 0x90, 0x50, 0xb1,
    0xb1, 0x43, 0x58, 0xcf, 0x50, 0x01, 0x9c, 0x7a, 0xad, 0x6a, 0x4d, 0x9e, 0x2d, 0x26, 0xe3, 0x68,
    0xa9, 0x6d, 0xd4, 0xad, 0x33, 0x90, 0xf3, 0xde, 0x3a, 0x32, 0x6e, 0x5e, 0x0a, 0x89, 0xb7, 0x2d,
    0x7c, 0x79, 0x3d, 0x81, 0x36, 0xed, 0x1f, 0xa6, 0x35, 0x7f, 0x4b, 0x4c, 0x67, 0x5f, 0x6a, 0xb5,
    0x7a, 0xff, 0x5f, 0x04, 0x9a, 0xfb, 0xf5, 0x74, 0x68, 0x40, 0xf7, 0x29, 0x30, 0x1a, 0x70, 0x4f,
};

constexpr unsigned char ShortDigestSignature[] {
    0x2a, 0xf8, 0x14, 0xc8, 0x3c, 0xa7, 0x4b, 0x21, 0xf9, 0x87, 0xa3, 0xc6, 0xe9, 0x91, 0x53, 0xc6,
    0x1c, 0x23, 0x8b, 0xf5, 0xc0, 0x4f, 0x1e, 0x37, 0x20, 0x82, 0x8e, 0x19, 0x0a, 0xac, 0xb7, 0xa2,
    0xa1, 0x0d, 0xe9, 0x72, 0xf4, 0x91, 0x24, 0x0b, 0x1f, 0x65, 0x9d, 0xad, 0x52, 0x8e, 0xa4, 0xdf,
    0xcf, 0x21, 0x6e, 0x0b, 0xf7, 0x6e, 0x93, 0x8f, 0xed, 0x0a, 0x63, 0x67, 0x7d, 0x71, 0x24, 0xcf,
    0x8b, 0x65, 0xb8, 0xf4, 0x43, 0x66, 0xf6, 0x80, 0xcb, 0x83, 0xd6, 0x08, 0x2f, 0x82, 0x1d, 0xa2,
    0x34, 0x28, 0x89, 0x91, 0x6c, 0x1f, 0x18, 0x25, 0x13, 0xa4, 0x9a, 0xa5, 0xc2, 0xaa, 0x73, 0xee,
    0xdb, 0x98, 0xf7, 0x6d, 0xb3, 0x6f, 0x86, 0x27, 0x63, 0x80, 0xfa, 0xb0, 0xcf, 0x1d, 0x98, 0x01,
    0x65, 0x30, 0x4a, 0x13, 0xd5, 0xbf, 0xf5, 0x9d, 0x3c, 0x8e, 0xde, 0xd4, 0x33, 0xfe, 0xad, 0xdc,
};

constexpr unsigned char Sha256Message0[] {
    0x04, 0x17, 0x17, 0x00, 0x7a, 0xb1, 0xfb, 0xee, 0x0d, 0xf4, 0xed, 0x8d, 0xf5, 0x59, 0x0c, 0x16,
    0x89, 0xc7, 0x5a, 0x7f, 0xdd, 0xf3, 0x56, 0xc2, 0xc8, 0x48, 0xe0, 0xd6, 0xd6, 0x7b, 0x1a, 0x3a,
};

constexpr unsigned char PublicExponent[] {1, 0, 1};

std::unordered_map<void*, std::size_t> live;
constexpr std::size_t GuardBytes = 256;
constexpr unsigned char GuardValue = 0xa5;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 RSA X9.31 check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

template<typename TCall> void GuestFaults(TCall call, std::source_location location = std::source_location::current()) {
    bool faulted = false;
    try {
        call();
    } catch (const std::exception& error) {
        faulted = std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    Require(faulted, location);
}

template<typename TCall> void Rejects(TCall call, std::string_view message, std::source_location location = std::source_location::current()) {
    bool rejected = false;
    try {
        call();
    } catch (const std::invalid_argument& error) {
        rejected = std::string_view(error.what()).find(message) != std::string_view::npos;
    }
    Require(rejected, location);
}

class ReadOnlyPage {
public:
    ReadOnlyPage() {
#ifdef _WIN32
        bytes = static_cast<unsigned char*>(VirtualAlloc(nullptr, Size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(bytes != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(bytes, Size, PAGE_READONLY, &previous) != 0);
#else
        void* mapped = mmap(nullptr, Size, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        bytes = static_cast<unsigned char*>(mapped);
#endif
    }

    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(bytes, 0, MEM_RELEASE);
#else
        munmap(bytes, Size);
#endif
    }

    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;

    static constexpr std::size_t Size = 65536;
    unsigned char* bytes = nullptr;
};

void* Track(void* pointer, std::size_t size) {
    if (!pointer) return nullptr;
    std::memset(static_cast<unsigned char*>(pointer) + size, GuardValue, GuardBytes);
    live.emplace(pointer, size);
    return pointer;
}
std::size_t Untrack(void* pointer) {
    const auto found = live.find(pointer);
    Require(found != live.end());
    const std::size_t size = found->second;
    const auto* guard = static_cast<const unsigned char*>(pointer) + size;
    Require(std::all_of(guard, guard + GuardBytes, [](unsigned char value) { return value == GuardValue; }));
    live.erase(found);
    return size;
}

void* APS5_VABI HeapAllocate(std::size_t size) {
    return Track(std::malloc(size + GuardBytes), size);
}
void APS5_VABI HeapRelease(void* pointer) {
    if (!pointer) return;
    Untrack(pointer);
    std::free(pointer);
}
void* APS5_VABI HeapCallocate(std::size_t count, std::size_t size) {
    Require(size == 0 || count <= (std::numeric_limits<std::size_t>::max() - GuardBytes) / size);
    return Track(std::calloc(1, count * size + GuardBytes), count * size);
}
void* APS5_VABI HeapReallocate(void* pointer, std::size_t size) {
    const std::size_t previous = pointer ? Untrack(pointer) : 0;
    void* moved = std::realloc(pointer, size + GuardBytes);
    if (!moved) {
        if (pointer) Track(pointer, previous);
        return nullptr;
    }
    return Track(moved, size);
}
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

constexpr std::uint64_t RsaCode(std::uint64_t reason) { return 0x04fff000ULL | reason; }
constexpr std::uint64_t EvpCode(std::uint64_t reason) { return 0x06fff000ULL | reason; }

void ExpectErrors(std::initializer_list<std::uint64_t> codes, std::source_location location = std::source_location::current()) {
    for (const auto code : codes) Require(ERR_get_error_nid_postfix() == code, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

using Block = std::array<unsigned char, KeyBytes>;

void* Pointer(const void* value) { return const_cast<void*>(value); }

LibreSsl3Rsa* NewRsa(const unsigned char* modulus, std::size_t modulusBytes, const unsigned char* privateExponent,
    std::size_t privateBytes) {
    auto* rsa = RSA_new_nid_disambig1_nid_postfix();
    Require(rsa != nullptr);
    auto* n = LibreSsl3::NewRsaBignum_nid_no_patch(modulus, modulusBytes);
    auto* e = LibreSsl3::NewRsaBignum_nid_no_patch(PublicExponent, sizeof(PublicExponent));
    auto* d = LibreSsl3::NewRsaBignum_nid_no_patch(privateExponent, privateBytes);
    Require(n != nullptr && e != nullptr && d != nullptr);
    Require(RSA_set0_key_nid_postfix(rsa, n, e, d) == 1);
    return rsa;
}

LibreSsl3Rsa* NewKeyRsa() {
    return NewRsa(KeyModulus, sizeof(KeyModulus), KeyPrivateExponent, sizeof(KeyPrivateExponent));
}

LibreSsl3EvpPkey* NewPkey(LibreSsl3Rsa* rsa) {
    auto* key = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(key != nullptr);
    key->type = LibreSsl3PkeyRsa;
    key->method = FindNativePkeyAsn1Method_nid_no_patch(LibreSsl3PkeyRsa);
    Require(key->method != nullptr);
    key->key = rsa;
    return key;
}

LibreSsl3PkeyContext* X931Context(LibreSsl3EvpPkey* key, bool sign, const void* digest) {
    auto* context = EVP_PKEY_CTX_new_nid_postfix(key, nullptr);
    Require(context != nullptr);
    Require((sign ? EVP_PKEY_sign_init_nid_postfix(context) : EVP_PKEY_verify_init_nid_postfix(context)) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlRsaPadding,
        LibreSsl3RsaPaddingX931, nullptr) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlMessageDigest, 0,
        Pointer(digest)) == 1);
    return context;
}

void RawPadding() {
    auto* rsa = NewKeyRsa();
    std::array<unsigned char, 21> data {};
    std::memcpy(data.data(), Sha1DigestDirect, sizeof(Sha1DigestDirect));
    data[20] = 0x33;
    Block signature {};
    Require(RSA_private_encrypt_nid_disambig1_nid_postfix(data.size(), data.data(), signature.data(), rsa,
        LibreSsl3RsaPaddingX931) == KeyBytes);
    Require(std::memcmp(signature.data(), Sha1SignatureDirect, KeyBytes) == 0);
    Block recovered {};
    Require(RSA_public_decrypt_nid_disambig1_nid_postfix(KeyBytes, signature.data(), recovered.data(), rsa,
        LibreSsl3RsaPaddingX931) == static_cast<int>(data.size()));
    Require(std::memcmp(recovered.data(), data.data(), data.size()) == 0);

    std::memcpy(data.data(), Sha1DigestFlipped, sizeof(Sha1DigestFlipped));
    Require(RSA_private_encrypt_nid_disambig1_nid_postfix(data.size(), data.data(), signature.data(), rsa,
        LibreSsl3RsaPaddingX931) == KeyBytes);
    Require(std::memcmp(signature.data(), Sha1SignatureFlipped, KeyBytes) == 0);
    recovered.fill(0);
    Require(RSA_public_decrypt_nid_disambig1_nid_postfix(KeyBytes, signature.data(), recovered.data(), rsa,
        LibreSsl3RsaPaddingX931) == static_cast<int>(data.size()));
    Require(std::memcmp(recovered.data(), data.data(), data.size()) == 0);

    std::array<unsigned char, KeyBytes - 2> filled {};
    for (std::size_t i = 0; i < filled.size(); ++i) filled[i] = static_cast<unsigned char>(i * 7 + 3);
    Require(RSA_private_encrypt_nid_disambig1_nid_postfix(filled.size(), filled.data(), signature.data(), rsa,
        LibreSsl3RsaPaddingX931) == KeyBytes);
    Require(std::memcmp(signature.data(), NoPaddingSignature, KeyBytes) == 0);
    recovered.fill(0);
    Require(RSA_public_decrypt_nid_disambig1_nid_postfix(KeyBytes, signature.data(), recovered.data(), rsa,
        LibreSsl3RsaPaddingX931) == static_cast<int>(filled.size()));
    Require(std::memcmp(recovered.data(), filled.data(), filled.size()) == 0);

    std::array<unsigned char, KeyBytes - 3> singleFill {};
    for (std::size_t i = 0; i < singleFill.size(); ++i) singleFill[i] = static_cast<unsigned char>(i * 11 + 5);
    Require(RSA_private_encrypt_nid_disambig1_nid_postfix(singleFill.size(), singleFill.data(), signature.data(), rsa,
        LibreSsl3RsaPaddingX931) == KeyBytes);
    Require(std::memcmp(signature.data(), SingleFillSignature, KeyBytes) == 0);
    recovered.fill(0);
    Require(RSA_public_decrypt_nid_disambig1_nid_postfix(KeyBytes, signature.data(), recovered.data(), rsa,
        LibreSsl3RsaPaddingX931) == -1);
    ExpectErrors({RsaCode(138), RsaCode(114)});

    std::array<unsigned char, KeyBytes - 1> tooLong {};
    Require(RSA_private_encrypt_nid_disambig1_nid_postfix(tooLong.size(), tooLong.data(), signature.data(), rsa,
        LibreSsl3RsaPaddingX931) == -1);
    ExpectErrors({RsaCode(110)});
    GuestFaults([&] {
        RSA_private_encrypt_nid_disambig1_nid_postfix(4, nullptr, signature.data(), rsa, LibreSsl3RsaPaddingX931);
    });
    GuestFaults([&] {
        RSA_private_encrypt_nid_disambig1_nid_postfix(-1, data.data(), signature.data(), rsa, LibreSsl3RsaPaddingX931);
    });
    ERR_clear_error_nid_postfix();

    Require(RSA_public_encrypt_nid_disambig1_nid_postfix(data.size(), data.data(), signature.data(), rsa,
        LibreSsl3RsaPaddingX931) == -1);
    ExpectErrors({RsaCode(118)});
    Require(RSA_private_decrypt_nid_disambig1_nid_postfix(KeyBytes, Sha1SignatureDirect, recovered.data(), rsa,
        LibreSsl3RsaPaddingX931) == -1);
    ExpectErrors({RsaCode(118)});

    struct {
        const unsigned char* signature;
        std::uint64_t reason;
    } failures[] {
        {BadHeaderSignature, 137},
        {BadPaddingSignature, 138},
        {EmptyPaddingSignature, 138},
        {BadTrailerSignature, 139},
    };
    for (const auto& failure : failures) {
        Require(RSA_public_decrypt_nid_disambig1_nid_postfix(KeyBytes, failure.signature, recovered.data(), rsa,
            LibreSsl3RsaPaddingX931) == -1);
        ExpectErrors({RsaCode(failure.reason), RsaCode(114)});
    }
    const Block zero {};
    GuestFaults([&] {
        RSA_public_decrypt_nid_disambig1_nid_postfix(KeyBytes, zero.data(), recovered.data(), rsa,
            LibreSsl3RsaPaddingX931);
    });
    GuestFaults([&] {
        RSA_public_decrypt_nid_disambig1_nid_postfix(0, zero.data(), recovered.data(), rsa, LibreSsl3RsaPaddingX931);
    });
    ExpectErrors({});
    Require(RSA_public_decrypt_nid_disambig1_nid_postfix(-1, Sha1SignatureDirect, recovered.data(), rsa,
        LibreSsl3RsaPaddingX931) == -1);
    ExpectErrors({});
    RSA_free_nid_disambig1_nid_postfix(rsa);
}

void Signatures() {
    struct {
        const void* digest;
        const unsigned char* digestBytes;
        std::size_t digestSize;
        const unsigned char* signature;
    } tests[] {
        {EVP_sha1_nid_postfix(), Sha1DigestDirect, sizeof(Sha1DigestDirect), Sha1SignatureDirect},
        {EVP_sha1_nid_postfix(), Sha1DigestFlipped, sizeof(Sha1DigestFlipped), Sha1SignatureFlipped},
        {EVP_sha256_nid_postfix(), Sha256DigestDirect, sizeof(Sha256DigestDirect), Sha256SignatureDirect},
        {EVP_sha256_nid_postfix(), Sha256DigestFlipped, sizeof(Sha256DigestFlipped), Sha256SignatureFlipped},
    };
    auto* key = NewPkey(NewKeyRsa());
    for (const auto& test : tests) {
        auto* context = X931Context(key, true, test.digest);
        Block signature {};
        std::size_t length = 0;
        Require(EVP_PKEY_sign_nid_postfix(context, nullptr, &length, test.digestBytes, test.digestSize) == 1);
        Require(length == KeyBytes);
        Require(EVP_PKEY_sign_nid_postfix(context, signature.data(), &length, test.digestBytes, test.digestSize) == 1);
        Require(length == KeyBytes);
        Require(std::memcmp(signature.data(), test.signature, KeyBytes) == 0);
        Require(EVP_PKEY_sign_nid_postfix(context, signature.data(), &length, test.digestBytes,
            test.digestSize - 1) == -1);
        ExpectErrors({RsaCode(143)});
        const ReadOnlyPage readOnly;
        length = KeyBytes;
        Rejects([&] { EVP_PKEY_sign_nid_postfix(context, readOnly.bytes, &length, test.digestBytes, test.digestSize); },
            "EVP_PKEY_sign with an unwritable signature buffer");
        Require(std::all_of(readOnly.bytes, readOnly.bytes + KeyBytes, [](unsigned char value) { return value == 0; }));
        ExpectErrors({});
        EVP_PKEY_CTX_free_nid_postfix(context);

        context = X931Context(key, false, test.digest);
        Require(EVP_PKEY_verify_nid_postfix(context, test.signature, KeyBytes, test.digestBytes, test.digestSize) == 1);
        ExpectErrors({});
        std::array<unsigned char, 32> altered {};
        std::memcpy(altered.data(), test.digestBytes, test.digestSize);
        altered[0] ^= 1;
        Require(EVP_PKEY_verify_nid_postfix(context, test.signature, KeyBytes, altered.data(), test.digestSize) == 0);
        ExpectErrors({});
        Block corrupted {};
        std::memcpy(corrupted.data(), test.signature, KeyBytes);
        corrupted[KeyBytes - 1] ^= 0x40;
        Require(EVP_PKEY_verify_nid_postfix(context, corrupted.data(), KeyBytes, test.digestBytes, test.digestSize) == 0);
        ExpectErrors({RsaCode(137), RsaCode(114)});
        EVP_PKEY_CTX_free_nid_postfix(context);
    }

    auto* context = X931Context(key, false, EVP_sha256_nid_postfix());
    Require(EVP_PKEY_verify_nid_postfix(context, MismatchSignature, KeyBytes, Sha256Message0, sizeof(Sha256Message0)) == 0);
    ExpectErrors({RsaCode(100)});
    Require(EVP_PKEY_verify_nid_postfix(context, ShortDigestSignature, KeyBytes, Sha256Message0,
        sizeof(Sha256Message0)) == 0);
    ExpectErrors({RsaCode(143)});
    Require(EVP_PKEY_verify_nid_postfix(context, Sha256SignatureFlipped, KeyBytes, Sha256Message0, 20) == -1);
    ExpectErrors({RsaCode(143)});
    EVP_PKEY_CTX_free_nid_postfix(context);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

void DigestRestrictions() {
    auto* key = NewPkey(NewKeyRsa());
    auto* context = EVP_PKEY_CTX_new_nid_postfix(key, nullptr);
    Require(context != nullptr);
    Require(EVP_PKEY_sign_init_nid_postfix(context) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlMessageDigest, 0,
        Pointer(EVP_sha224_nid_postfix())) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlRsaPadding,
        LibreSsl3RsaPaddingX931, nullptr) == 0);
    ExpectErrors({RsaCode(142)});
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlMessageDigest, 0,
        Pointer(EVP_sha384_nid_postfix())) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlRsaPadding,
        LibreSsl3RsaPaddingX931, nullptr) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlMessageDigest, 0,
        Pointer(EVP_sha224_nid_postfix())) == 0);
    ExpectErrors({RsaCode(142)});
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlMessageDigest, 0,
        Pointer(EVP_sha512_nid_postfix())) == 1);
    ExpectErrors({});
    EVP_PKEY_CTX_free_nid_postfix(context);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);

    auto* small = NewPkey(NewRsa(SmallModulus, sizeof(SmallModulus), SmallPrivateExponent, sizeof(SmallPrivateExponent)));
    context = X931Context(small, true, EVP_sha512_nid_postfix());
    std::array<unsigned char, 64> digest {};
    std::array<unsigned char, 64> signature {};
    std::size_t length = signature.size();
    Require(EVP_PKEY_sign_nid_postfix(context, signature.data(), &length, digest.data(), digest.size()) == -1);
    ExpectErrors({RsaCode(120)});
    EVP_PKEY_CTX_free_nid_postfix(context);
    EVP_PKEY_free_nid_disambig1_nid_postfix(small);
}

void HashIdentifiers() {
    struct {
        LibreSsl3Rsa* rsa;
        const void* digest;
        std::size_t digestSize;
        unsigned char identifier;
    } tests[] {
        {NewRsa(SmallModulus, sizeof(SmallModulus), SmallPrivateExponent, sizeof(SmallPrivateExponent)),
            EVP_sha384_nid_postfix(), 48, 0x36},
        {NewKeyRsa(), EVP_sha512_nid_postfix(), 64, 0x35},
        {NewKeyRsa(), EVP_sha256_nid_postfix(), 32, 0x34},
        {NewKeyRsa(), EVP_sha1_nid_postfix(), 20, 0x33},
    };
    for (const auto& test : tests) {
        auto* key = NewPkey(test.rsa);
        const int bytes = RSA_size_nid_disambig1_nid_postfix(test.rsa);
        std::array<unsigned char, 64> digest {};
        for (std::size_t i = 0; i < test.digestSize; ++i) digest[i] = static_cast<unsigned char>(0xa0 + i);
        auto* context = X931Context(key, true, test.digest);
        Block signature {};
        std::size_t length = static_cast<std::size_t>(bytes);
        Require(EVP_PKEY_sign_nid_postfix(context, signature.data(), &length, digest.data(), test.digestSize) == 1);
        Require(length == static_cast<std::size_t>(bytes));
        EVP_PKEY_CTX_free_nid_postfix(context);
        Block recovered {};
        Require(RSA_public_decrypt_nid_disambig1_nid_postfix(bytes, signature.data(), recovered.data(), test.rsa,
            LibreSsl3RsaPaddingX931) == static_cast<int>(test.digestSize + 1));
        Require(std::memcmp(recovered.data(), digest.data(), test.digestSize) == 0);
        Require(recovered[test.digestSize] == test.identifier);
        context = X931Context(key, false, test.digest);
        Require(EVP_PKEY_verify_nid_postfix(context, signature.data(), length, digest.data(), test.digestSize) == 1);
        EVP_PKEY_CTX_free_nid_postfix(context);
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    }
    ExpectErrors({});
}

void PssArguments() {
    auto* rsa = NewKeyRsa();
    const auto* sha256 = reinterpret_cast<const LibreSsl3::DigestMethod*>(EVP_sha256_nid_postfix());
    Block encoded {};
    Require(RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(rsa, encoded.data(), Sha256Message0, nullptr, nullptr, -1) == 0);
    ExpectErrors({EvpCode(159)});
    Require(RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(nullptr, encoded.data(), Sha256Message0, sha256, nullptr, -3) == 0);
    ExpectErrors({RsaCode(136)});
    Require(RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(rsa, nullptr, nullptr, sha256, nullptr, KeyBytes) == 0);
    ExpectErrors({RsaCode(110)});
    GuestFaults([&] {
        RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(nullptr, encoded.data(), Sha256Message0, sha256, nullptr, -1);
    });
    GuestFaults([&] {
        RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(rsa, nullptr, Sha256Message0, sha256, nullptr, -1);
    });
    GuestFaults([&] {
        RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(rsa, encoded.data(), nullptr, sha256, nullptr, -1);
    });
    ERR_clear_error_nid_postfix();
    bool unsettled = false;
    try {
        RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(rsa, encoded.data(), Sha256Message0, sha256, nullptr,
            std::numeric_limits<int>::max());
    } catch (const std::exception& error) {
        unsettled = std::string_view(error.what()).find("not implemented") != std::string_view::npos;
    }
    Require(unsettled);
    ExpectErrors({});

    auto* small = NewRsa(SmallModulus, sizeof(SmallModulus), SmallPrivateExponent, sizeof(SmallPrivateExponent));
    const auto* sha512 = reinterpret_cast<const LibreSsl3::DigestMethod*>(EVP_sha512_nid_postfix());
    std::array<unsigned char, 64> smallBlock {};
    std::array<unsigned char, 64> sha512Hash {};
    Require(RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(small, smallBlock.data(), sha512Hash.data(), sha512, nullptr,
        -1) == 0);
    ExpectErrors({RsaCode(110)});
    Require(RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(small, smallBlock.data(), sha512Hash.data(), sha512, nullptr,
        0) == 0);
    ExpectErrors({RsaCode(110)});
    GuestFaults([&] {
        RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(small, smallBlock.data(), sha512Hash.data(), sha512, nullptr, -2);
    });
    ExpectErrors({});
    RSA_free_nid_disambig1_nid_postfix(small);

    Require(RSA_padding_add_PKCS1_PSS_mgf1_nid_postfix(rsa, encoded.data(), Sha256Message0, sha256, nullptr, -1) == 1);
    Require(encoded[KeyBytes - 1] == 0xbc);
    Require(LibreSsl3::RsaVerifyPkcs1PssMgf1_nid_no_patch(rsa, Sha256Message0, sha256, sha256, encoded.data(), -1) == 1);
    ExpectErrors({});
    RSA_free_nid_disambig1_nid_postfix(rsa);
}

LibreSsl3PkeyContext* OaepContext(LibreSsl3EvpPkey* key, bool encrypt) {
    auto* context = EVP_PKEY_CTX_new_nid_postfix(key, nullptr);
    Require(context != nullptr);
    Require((encrypt ? EVP_PKEY_encrypt_init_nid_postfix(context) : EVP_PKEY_decrypt_init_nid_postfix(context)) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlRsaPadding,
        LibreSsl3RsaPaddingOaep, nullptr) == 1);
    return context;
}

void SetDigest(LibreSsl3PkeyContext* context, const void* digest) {
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlMessageDigest, 0,
        Pointer(digest)) == 1);
}

void SetPadding(LibreSsl3PkeyContext* context, int padding) {
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlRsaPadding, padding,
        nullptr) == 1);
}

void OaepRoundTrip(LibreSsl3PkeyContext* encrypter, LibreSsl3PkeyContext* decrypter, int modulusBytes) {
    constexpr unsigned char message[] {0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe, 0x01, 0x23, 0x45, 0x67};
    Block cipher {};
    std::size_t cipherLength = cipher.size();
    Require(EVP_PKEY_encrypt_nid_postfix(encrypter, cipher.data(), &cipherLength, message, sizeof(message)) == 1);
    Require(cipherLength == static_cast<std::size_t>(modulusBytes));
    Block plain {};
    std::size_t plainLength = plain.size();
    Require(EVP_PKEY_decrypt_nid_postfix(decrypter, plain.data(), &plainLength, cipher.data(), cipherLength) == 1);
    Require(plainLength == sizeof(message));
    Require(std::memcmp(plain.data(), message, sizeof(message)) == 0);
}

void KeyGrowth() {
    auto* rsa = NewRsa(SmallModulus, sizeof(SmallModulus), SmallPrivateExponent, sizeof(SmallPrivateExponent));
    auto* key = NewPkey(rsa);
    auto* signer = X931Context(key, true, EVP_sha256_nid_postfix());
    auto* verifier = X931Context(key, false, EVP_sha256_nid_postfix());
    auto* encrypter = OaepContext(key, true);
    auto* decrypter = OaepContext(key, false);
    std::array<unsigned char, 64> digest {};
    for (std::size_t i = 0; i < digest.size(); ++i) digest[i] = static_cast<unsigned char>(i * 3 + 1);
    Block signature {};
    std::size_t length = signature.size();
    Require(EVP_PKEY_sign_nid_postfix(signer, signature.data(), &length, digest.data(), 32) == 1);
    Require(length == sizeof(SmallModulus));
    Require(EVP_PKEY_verify_nid_postfix(verifier, signature.data(), length, digest.data(), 32) == 1);
    OaepRoundTrip(encrypter, decrypter, sizeof(SmallModulus));

    auto* n = LibreSsl3::NewRsaBignum_nid_no_patch(KeyModulus, sizeof(KeyModulus));
    auto* e = LibreSsl3::NewRsaBignum_nid_no_patch(PublicExponent, sizeof(PublicExponent));
    auto* d = LibreSsl3::NewRsaBignum_nid_no_patch(KeyPrivateExponent, sizeof(KeyPrivateExponent));
    Require(n != nullptr && e != nullptr && d != nullptr);
    Require(RSA_set0_key_nid_postfix(rsa, n, e, d) == 1);

    SetDigest(signer, EVP_sha512_nid_postfix());
    SetDigest(verifier, EVP_sha512_nid_postfix());
    length = signature.size();
    Require(EVP_PKEY_sign_nid_postfix(signer, signature.data(), &length, digest.data(), digest.size()) == 1);
    Require(length == KeyBytes);
    Require(EVP_PKEY_verify_nid_postfix(verifier, signature.data(), length, digest.data(), digest.size()) == 1);
    Require(EVP_PKEY_verify_nid_postfix(verifier, NoPaddingSignature, KeyBytes, digest.data(), digest.size()) == 0);
    ExpectErrors({RsaCode(100)});

    SetPadding(signer, LibreSsl3RsaPaddingPss);
    SetPadding(verifier, LibreSsl3RsaPaddingPss);
    length = signature.size();
    Require(EVP_PKEY_sign_nid_postfix(signer, signature.data(), &length, digest.data(), digest.size()) == 1);
    Require(length == KeyBytes);
    Require(EVP_PKEY_verify_nid_postfix(verifier, signature.data(), length, digest.data(), digest.size()) == 1);
    OaepRoundTrip(encrypter, decrypter, KeyBytes);
    ExpectErrors({});

    for (auto* context : {signer, verifier, encrypter, decrypter}) EVP_PKEY_CTX_free_nid_postfix(context);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

bool Unchanged(const ReadOnlyPage& page) {
    return std::all_of(page.bytes, page.bytes + KeyBytes, [](unsigned char value) { return value == 0; });
}

void UnwritableOutputs() {
    constexpr int Sha256Type = 672;
    std::array<unsigned char, 32> digest {};
    for (std::size_t i = 0; i < digest.size(); ++i) digest[i] = static_cast<unsigned char>(i * 7 + 3);
    const struct {
        int padding;
        const void* digest;
    } signers[] {
        {LibreSsl3RsaPaddingPkcs1, EVP_sha256_nid_postfix()},
        {LibreSsl3RsaPaddingPss, EVP_sha256_nid_postfix()},
        {LibreSsl3RsaPaddingPkcs1, nullptr},
    };
    auto* key = NewPkey(NewKeyRsa());
    for (const auto& signer : signers) {
        auto* context = EVP_PKEY_CTX_new_nid_postfix(key, nullptr);
        Require(context != nullptr);
        Require(EVP_PKEY_sign_init_nid_postfix(context) == 1);
        SetPadding(context, signer.padding);
        if (signer.digest) SetDigest(context, signer.digest);
        Block signature {};
        std::size_t length = signature.size();
        Require(EVP_PKEY_sign_nid_postfix(context, signature.data(), &length, digest.data(), digest.size()) == 1);
        Require(length == KeyBytes);
        const ReadOnlyPage readOnly;
        length = KeyBytes;
        Rejects([&] { EVP_PKEY_sign_nid_postfix(context, readOnly.bytes, &length, digest.data(), digest.size()); },
            "RSA_private_encrypt: unwritable output");
        Require(Unchanged(readOnly));
        ExpectErrors({});
        EVP_PKEY_CTX_free_nid_postfix(context);
    }
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);

    auto* rsa = NewKeyRsa();
    const ReadOnlyPage readOnly;
    const int digestBytes = static_cast<int>(digest.size());
    Rejects([&] {
        RSA_private_encrypt_nid_disambig1_nid_postfix(digestBytes, digest.data(), readOnly.bytes, rsa, LibreSsl3RsaPaddingPkcs1);
    }, "RSA_private_encrypt: unwritable output");
    Rejects([&] {
        RSA_public_encrypt_nid_disambig1_nid_postfix(digestBytes, digest.data(), readOnly.bytes, rsa, LibreSsl3RsaPaddingPkcs1);
    }, "RSA_public_encrypt: unwritable output");
    unsigned int signatureLength = 0;
    Rejects([&] {
        RSA_sign_nid_disambig1_nid_postfix(Sha256Type, digest.data(), static_cast<unsigned int>(digest.size()), readOnly.bytes,
            &signatureLength, rsa);
    }, "RSA_private_encrypt: unwritable output");
    Require(signatureLength == 0);
    Require(Unchanged(readOnly));
    ExpectErrors({});
    RSA_free_nid_disambig1_nid_postfix(rsa);
}

}

int main() {
    std::array<void*, 10> heapApi{
        reinterpret_cast<void*>(HeapAllocate),
        reinterpret_cast<void*>(HeapRelease),
        reinterpret_cast<void*>(HeapCallocate),
        reinterpret_cast<void*>(HeapReallocate),
        reinterpret_cast<void*>(UnexpectedAlign),
        reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    RawPadding();
    Signatures();
    DigestRestrictions();
    HashIdentifiers();
    PssArguments();
    KeyGrowth();
    UnwritableOutputs();
    Require(live.empty());
    std::puts("LibreSSL3 RSA X9.31 tests passed");
    return 0;
}
