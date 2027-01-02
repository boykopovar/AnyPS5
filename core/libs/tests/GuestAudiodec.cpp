#include "prx/libSceAudiodec/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <stdexcept>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#if defined(__linux__)
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#endif

#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(leak_sanitizer) || __has_feature(memory_sanitizer)
#define AUDIODEC_SKIP_ADDRESS_LIMIT 1
#endif
#endif

static void Require(bool value) { if (!value) std::abort(); }

namespace {

const std::uint8_t AAC_ADTS[] = {
    0xFF, 0xF1, 0x4C, 0x80, 0x0F, 0x9F, 0xFC, 0xDC, 0x00, 0x4C, 0x61, 0x76, 0x63, 0x36, 0x33, 0x2E, 0x31, 0x2E, 0x31, 0x30, 0x32, 0x00, 0x42, 0x4D,
    0x9F, 0xFF, 0xFF, 0xE1, 0x40, 0xC9, 0xA1, 0xA2, 0xF4, 0x44, 0x23, 0x8E, 0xEA, 0x91, 0x95, 0xA9, 0x2E, 0xE5, 0xDC, 0x92, 0x3B, 0x65, 0xC0, 0xCE,
    0xCF, 0x8E, 0x0C, 0xEC, 0xEC, 0xEC, 0xEC, 0xED, 0x59, 0x49, 0x61, 0xBC, 0xA3, 0x44, 0xEA, 0x53, 0xA7, 0x08, 0x22, 0x06, 0x36, 0x6C, 0xD9, 0xB0,
    0x64, 0x48, 0xA5, 0x06, 0x36, 0x6C, 0x18, 0x19, 0x10, 0x30, 0x31, 0xB3, 0x66, 0xCD, 0x83, 0x22, 0x45, 0x29, 0xB3, 0x72, 0xCB, 0x14, 0x51, 0x45,
    0x14, 0x51, 0x45, 0x14, 0x51, 0x45, 0x40, 0x37, 0xD1, 0x78, 0x8E, 0x3B, 0xAA, 0x46, 0x56, 0xA4, 0xBB, 0x97, 0x72, 0x48, 0xED, 0x80, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x0E, 0xFF, 0xF1, 0x4C, 0x80, 0x18, 0xFF, 0xFC, 0x21, 0x48, 0x6C, 0xFE, 0x7E, 0x7E, 0x7E, 0x47, 0x51, 0x4B, 0xAA, 0xC9, 0x71,
    0x64, 0xB8, 0xB2, 0x5C, 0x3F, 0xFE, 0xD7, 0xFD, 0xFE, 0xB8, 0xD3, 0xBF, 0x5D, 0x7F, 0xFD, 0xFF, 0xFA, 0xFD, 0xFA, 0xE3, 0x8D, 0x7C, 0x7F, 0xFE,
    0x4F, 0xFA, 0xFD, 0xFA, 0xE3, 0x8D, 0x7E, 0xFF, 0xFF, 0x5F, 0xFD, 0xBE, 0xFD, 0x71, 0xD7, 0x01, 0xB7, 0x49, 0xCD, 0xA0, 0x90, 0x90, 0x96, 0xAF,
    0x1B, 0x1C, 0xBC, 0xFB, 0x50, 0x49, 0xFB, 0x71, 0x11, 0x44, 0x26, 0x28, 0x81, 0xA2, 0x53, 0x71, 0x2B, 0xE9, 0x11, 0x4E, 0x3E, 0x9C, 0xF1, 0x14,
    0xE3, 0xE9, 0xF4, 0x88, 0xA7, 0x1F, 0x4F, 0xA5, 0x8B, 0x0C, 0x9E, 0x62, 0x69, 0x10, 0xD3, 0x20, 0xBE, 0x58, 0x4A, 0x6D, 0x72, 0x38, 0xAE, 0x2C,
    0x4C, 0x51, 0x03, 0x44, 0xA6, 0xE2, 0x57, 0xD2, 0x22, 0x9C, 0x7D, 0x39, 0xE2, 0x29, 0xC7, 0xD3, 0xE9, 0x11, 0x4E, 0x3E, 0x9F, 0x42, 0x38, 0x42,
    0x93, 0xE5, 0x39, 0x62, 0x28, 0xA2, 0x88, 0xA2, 0x8A, 0x28, 0xA3, 0x87, 0x6A, 0x1D, 0xE8, 0x77, 0xA1, 0xDE, 0x9F, 0xFF, 0x6B, 0xFE, 0xFF, 0x5C,
    0x69, 0xDF, 0xAE, 0xBF, 0xFE, 0xFF, 0xFD, 0x7E, 0xFD, 0x70, 0x7F, 0x8F, 0xFF, 0xC9, 0xFF, 0x5F, 0xBF, 0x5C, 0x1F, 0xF3, 0xFF, 0xF5, 0xFF, 0xDB,
    0xEF, 0xD7, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0xFF, 0xF1, 0x4C, 0x80, 0x0B, 0xFF, 0xFC, 0x21, 0x77, 0x4F, 0xFF, 0xFF, 0xF0,
    0x24, 0x0A, 0xFA, 0x67, 0x34, 0xD7, 0x8E, 0xF7, 0xBC, 0xFF, 0xB7, 0xFE, 0xFA, 0xFA, 0x74, 0xD5, 0xAE, 0xE3, 0xBE, 0x4B, 0x40, 0xEF, 0xBF, 0xBF,
    0xBC, 0x2F, 0xFC, 0x7C, 0x7C, 0x66, 0x40, 0xF8, 0xF8, 0xF8, 0x03, 0xDF, 0xDE, 0x11, 0xF1, 0xF0, 0xD8, 0xCF, 0xEF, 0xA0, 0x64, 0xF8, 0x6C, 0x67,
    0xF7, 0x84, 0x64, 0xF8, 0x6C, 0x67, 0xF7, 0x29, 0x01, 0xBE, 0x99, 0xCD, 0x35, 0xE3, 0xBD, 0xEF, 0x3F, 0xED, 0xFF, 0xBE, 0xBE, 0x9D, 0x35, 0x6B,
    0xB8, 0xEF, 0x92, 0xD0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0xFF, 0xF1, 0x4C, 0x80, 0x0C, 0xFF, 0xFC, 0x21, 0x17, 0x4F, 0xFF, 0xFF, 0xF8, 0x26,
    0x0A, 0x88, 0x5D, 0x20, 0xA5, 0x56, 0x67, 0x3F, 0xF6, 0xFF, 0xDF, 0xAE, 0x2E, 0xE5, 0xC9, 0x72, 0x48, 0xE9, 0x90, 0x31, 0xAF, 0x1A, 0xF1, 0xAF,
    0xBA, 0xBE, 0xE5, 0xE0, 0x23, 0x2A, 0xCA, 0xBC, 0x6B, 0xC6, 0xBC, 0x6B, 0xC6, 0xBC, 0x6B, 0xC6, 0xBC, 0x6B, 0xC6, 0xB4, 0x69, 0x28, 0xA4, 0x46,
    0x92, 0x8A, 0x44, 0x69, 0x28, 0xA4, 0x46, 0x91, 0x1D, 0x24, 0x69, 0x11, 0xA4, 0x47, 0x30, 0x38, 0xF0, 0xE9, 0x05, 0x2A, 0xB3, 0x39, 0xFF, 0xB7,
    0xFE, 0xFD, 0x71, 0x77, 0x2E, 0x4B, 0x92, 0x1D, 0x32, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x80, 0xFF, 0xF1, 0x4C, 0x80, 0x0C, 0xFF, 0xFC,
    0x21, 0x17, 0x4F, 0xFF, 0xFF, 0xF8, 0x28, 0x59, 0xC4, 0xAD, 0x28, 0x99, 0x29, 0xAE, 0xF7, 0xF5, 0x6A, 0xB9, 0x2D, 0x25, 0xC7, 0x5C, 0x92, 0x02,
    0x13, 0x42, 0x16, 0x62, 0x16, 0x67, 0x76, 0x6D, 0xDA, 0xA9, 0x9A, 0xBF, 0xE3, 0xC9, 0x27, 0x5E, 0x8A, 0xE4, 0xA6, 0x6A, 0xE4, 0xA5, 0x1C, 0x73,
    0x35, 0x9B, 0x46, 0x6D, 0x19, 0xB4, 0x39, 0xA3, 0x36, 0x8C, 0xCD, 0x38, 0xD3, 0x8D, 0x66, 0x69, 0xC6, 0xB3, 0x68, 0xCD, 0xA3, 0x36, 0x8C, 0xDA,
    0x33, 0x50, 0x8E, 0x34, 0xA2, 0x64, 0xA6, 0xBB, 0xDF, 0xD5, 0xAA, 0xE4, 0xB4, 0x97, 0x1D, 0x72, 0x48, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1C,
};

const std::uint8_t AAC_RAW_51[] = {
    0x00, 0xDE, 0x34, 0xAC, 0xF1, 0x1D, 0x0C, 0x05, 0x89, 0xA2, 0x61, 0x40,
    0xB4, 0x4A, 0x37, 0x8D, 0xFF, 0x7F, 0xFD, 0x3F, 0xCF, 0xFB, 0x79, 0xE7,
    0xE3, 0xCE, 0x4C, 0x8B, 0x5D, 0xD5, 0xD5, 0x3F, 0xE9, 0x47, 0x6A, 0x5D,
    0x69, 0xBA, 0xB1, 0x9A, 0x78, 0xAA, 0x3C, 0xD4, 0xF7, 0xA6, 0xD3, 0x13,
    0xCC, 0x21, 0x93, 0x2B, 0x3E, 0x67, 0xDE, 0x74, 0x1A, 0xA3, 0xE7, 0x31,
    0xE2, 0x47, 0xE8, 0x68, 0xFB, 0xD5, 0xF6, 0xB5, 0xFC, 0x57, 0xDE, 0x9E,
    0x43, 0x6F, 0x3E, 0xF5, 0xF2, 0x1F, 0xBC, 0xFB, 0xC5, 0xBC, 0x53, 0x16,
    0xE4, 0x57, 0xAC, 0x64, 0x14, 0xE6, 0x88, 0xAF, 0x66, 0xBA, 0x8C, 0x7A,
    0x86, 0xF5, 0x8D, 0xC4, 0xA2, 0x36, 0x89, 0xE3, 0x21, 0xF9, 0xA5, 0x8A,
    0xAF, 0xF0, 0xE5, 0x91, 0x2C, 0x15, 0xA2, 0x67, 0xF4, 0x97, 0xDA, 0x40,
    0x0A, 0x00, 0x8A, 0x45, 0x7C, 0x92, 0xEA, 0x8F, 0x87, 0x56, 0xC2, 0x40,
    0xE1, 0xA2, 0x23, 0x1E, 0x89, 0xE7, 0xBA, 0x61, 0xA3, 0xD5, 0xB9, 0x77,
    0x27, 0x13, 0x73, 0x49, 0xE4, 0x98, 0x83, 0x3A, 0x25, 0x86, 0x3A, 0x10,
    0x3D, 0x5C, 0xC8, 0xC0, 0x8F, 0xDB, 0x58, 0x50, 0xB0, 0xFB, 0x3F, 0x33,
    0xAD, 0xE1, 0xD7, 0xC2, 0xF7, 0xB3, 0x98, 0xDF, 0x39, 0x87, 0xE2, 0x97,
    0x34, 0xB4, 0x2A, 0x3A, 0xA0, 0x64, 0x0A, 0x80, 0x76, 0x84, 0xA6, 0x1D,
    0x43, 0xF4, 0x0E, 0x12, 0x3E, 0xF2, 0xE2, 0x6A, 0x1F, 0x30, 0xA1, 0xD5,
    0xE8, 0x0A, 0x22, 0x39, 0x9E, 0x44, 0xF3, 0xD1, 0x81, 0x6F, 0x49, 0x5A,
    0x9C, 0x1F, 0x54, 0xB9, 0x2B, 0xB4, 0x73, 0xA3, 0x8D, 0x74, 0x6F, 0x87,
    0x2D, 0x51, 0xCE, 0x3A, 0x39, 0xED, 0x38, 0x49, 0x55, 0x7C, 0x7D, 0xBE,
    0xED, 0x65, 0x29, 0xAE, 0x3E, 0xBE, 0x70, 0xD1, 0x08, 0xD2, 0x1B, 0xEC,
    0xF0, 0x66, 0x56, 0x8A, 0x03, 0xA9, 0x80, 0xE9, 0x5F, 0x2F, 0xFA, 0x7F,
    0xF1, 0xFE, 0xFF, 0xED, 0xE7, 0x9F, 0x8F, 0x3C, 0xEB, 0x37, 0xAC, 0xEA,
    0xD9, 0x75, 0x02, 0xD4, 0xDC, 0xDD, 0x45, 0xED, 0x9C, 0x2A, 0x83, 0x34,
    0xF1, 0x54, 0xD2, 0x3F, 0xBD, 0x36, 0x98, 0x69, 0x87, 0x04, 0xAA, 0x5F,
    0x99, 0xF7, 0x9D, 0x06, 0xA8, 0xF9, 0xCC, 0x78, 0x91, 0xFA, 0x1A, 0x3E,
    0xF5, 0x7C, 0xD8, 0xF7, 0x9F, 0x7A, 0x79, 0x0D, 0xD5, 0x45, 0x5C, 0x55,
    0x2A, 0x4A, 0xA0, 0x66, 0x59, 0xC6, 0x82, 0x89, 0x66, 0x0C, 0x65, 0xF5,
    0xE1, 0xEA, 0xEE, 0xD9, 0x9E, 0x5F, 0x5B, 0xB4, 0xE0, 0x93, 0x0F, 0x11,
    0xA2, 0x49, 0xC3, 0x2F, 0xC7, 0xA1, 0x6E, 0x1A, 0x81, 0xFF, 0x57, 0x7D,
    0x6F, 0xC3, 0xAB, 0x61, 0x20, 0x70, 0xD1, 0x11, 0x8F, 0x44, 0xEB, 0x3C,
    0xF4, 0x60, 0x59, 0xA4, 0xAD, 0x4E, 0x0F, 0x54, 0xB4, 0x5C, 0xDF, 0x67,
    0x88, 0x68, 0xA0, 0x3A, 0x9F, 0x0E, 0x95, 0xF2, 0xFF, 0xB7, 0xFE, 0x3F,
    0xDF, 0xFD, 0xBC, 0xF3, 0xF1, 0xE7, 0xBE, 0xB2, 0xA6, 0xFA, 0xBA, 0x49,
    0x02, 0xD5, 0x6E, 0x6E, 0xA2, 0x61, 0xC2, 0xA8, 0x33, 0x4F, 0x15, 0x4D,
    0x23, 0xFB, 0xD3, 0x69, 0x86, 0x6C, 0x70, 0x4A, 0xA5, 0xF9, 0x9F, 0x79,
    0xD0, 0x6A, 0x8F, 0x9C, 0xC7, 0x89, 0x1F, 0xA1, 0xA3, 0xEF, 0x57, 0xCD,
    0x2D, 0xE7, 0xEF, 0x4F, 0x21, 0xB7, 0x9F, 0x7A, 0xF9, 0x0F, 0xDE, 0x3B,
    0xC5, 0xBC, 0x50, 0x0B, 0x33, 0xEB, 0x19, 0x05, 0x39, 0xA2, 0x2B, 0xD9,
    0xAE, 0xA3, 0x1D, 0x81, 0xCC, 0x1B, 0xCC, 0x9C, 0xA3, 0x5F, 0x03, 0xE4,
    0x96, 0xE6, 0xF8, 0xAC, 0xC0, 0x98, 0x22, 0xA8, 0x3E, 0x29, 0x7A, 0xC8,
    0x30, 0xEA, 0xD8, 0x48, 0x1C, 0x34, 0x44, 0x63, 0xD1, 0x39, 0x18, 0xD2,
    0x1B, 0xEC, 0xF1, 0x0D, 0x14, 0x07, 0x52, 0xE1, 0xD2, 0xBE, 0x5F, 0xF6,
    0xFF, 0xC7, 0xFB, 0xFF, 0xB7, 0x9E, 0x7E, 0x3C, 0xF7, 0xD6, 0x54, 0xDF,
    0x57, 0x49, 0x20, 0x5A, 0xAD, 0xCD, 0xD4, 0x4C, 0x6F, 0x85, 0x50, 0x66,
    0x9E, 0x2A, 0x9A, 0x47, 0xF7, 0xA6, 0xD3, 0x0C, 0xD8, 0xE0, 0x95, 0x4B,
    0xF3, 0x3E, 0xF3, 0xA0, 0xD5, 0x1F, 0x39, 0x8F, 0x12, 0x3F, 0x43, 0x47,
    0xDE, 0xAF, 0x9A, 0x5B, 0xCF, 0xDE, 0x9E, 0x43, 0x6F, 0x3E, 0xF5, 0xF2,
    0x1F, 0xBC, 0x77, 0x8B, 0x78, 0xA0, 0x16, 0x67, 0xD6, 0x32, 0x0A, 0x73,
    0x44, 0x57, 0xB3, 0x5D, 0x46, 0x3B, 0x03, 0x98, 0x37, 0x99, 0x39, 0x46,
    0xBE, 0x07, 0xC9, 0x2D, 0xCD, 0xF1, 0x59, 0x81, 0x30, 0x45, 0x50, 0x7C,
    0x52, 0xF5, 0x90, 0x61, 0xD5, 0xB0, 0x90, 0x38, 0x68, 0x88, 0xC7, 0xA2,
    0x7B, 0x9D, 0x3C, 0x6A, 0xE3, 0x56, 0xE9, 0x8F, 0x73, 0x3A, 0xA6, 0xFB,
    0x3C, 0x43, 0x45, 0x01, 0xD4, 0xF8, 0x74, 0xAF, 0x97, 0xFD, 0xBF, 0xF1,
    0xFE, 0xFF, 0xED, 0xE7, 0x9F, 0x8F, 0x3D, 0xF5, 0x95, 0x37, 0xD5, 0xD2,
    0x48, 0x16, 0xAB, 0x73, 0x75, 0x13, 0x0E, 0x15, 0x41, 0x9A, 0x78, 0xAA,
    0x69, 0x1F, 0xDE, 0x9B, 0x4C, 0x33, 0x63, 0x82, 0x55, 0x2F, 0xCC, 0xFB,
    0xCE, 0x83, 0x54, 0x7C, 0xE6, 0x3C, 0x48, 0xFD, 0x0D, 0x1F, 0x7A, 0xBE,
    0x69, 0x6F, 0x3F, 0x7A, 0x79, 0x0D, 0xBC, 0xFB, 0xD7, 0xC8, 0x7E, 0xF1,
    0xDE, 0x2D, 0xE2, 0x80, 0x59, 0x9F, 0x58, 0xC8, 0x29, 0xCD, 0x11, 0x5E,
    0xCD, 0x75, 0x18, 0xEC, 0x0E, 0x60, 0xDE, 0x64, 0xE5, 0x1A, 0xF8, 0x1F,
    0x24, 0xB7, 0x37, 0xC5, 0x66, 0x04, 0xC1, 0x15, 0x41, 0xF1, 0x4B, 0xD6,
    0x41, 0x87, 0x56, 0xC2, 0x40, 0xE1, 0xA2, 0x23, 0x1E, 0x89, 0xD8, 0x3B,
    0x00, 0x6B, 0x1B, 0xED, 0x80, 0x8B, 0x8E, 0x4A, 0x30, 0x78, 0x0D, 0xAE,
    0x19, 0x60, 0x33, 0x3A, 0x38,
};

const std::uint8_t MP3_MONO[] = {
    0xFF, 0xFB, 0x14, 0xC4, 0x00, 0x00, 0x03, 0xB0, 0x21, 0x5E, 0xF4, 0x30, 0x80, 0x30, 0x98, 0x88, 0xA9, 0x83, 0x34, 0x70, 0x00, 0x18, 0x89, 0xCB,
    0x20, 0x00, 0x3B, 0xBB, 0xB9, 0x9F, 0xD7, 0x0E, 0x06, 0x06, 0x06, 0x2C, 0x3E, 0xEF, 0x83, 0xE7, 0xF1, 0x00, 0x63, 0x83, 0xFD, 0x4E, 0xFC, 0xFF,
    0x29, 0xE1, 0xF7, 0xD9, 0x87, 0x7E, 0xFF, 0x65, 0x9E, 0x21, 0xAF, 0x46, 0x58, 0xBB, 0x46, 0x58, 0xBA, 0x64, 0x40, 0x21, 0xB2, 0x6C, 0xFA, 0x6C,
    0xF8, 0x42, 0x0E, 0x7C, 0x1E, 0x8F, 0x0D, 0xBF, 0x1B, 0x02, 0xBC, 0x24, 0x0D, 0x37, 0xCA, 0x9D, 0x52, 0xFD, 0x77, 0xE0, 0x16, 0xBA, 0x02, 0x04,
    0xFF, 0xFB, 0x14, 0xC4, 0x03, 0x83, 0xC4, 0xE0, 0x2B, 0x28, 0x1D, 0xE4, 0x80, 0x20, 0x5D, 0x95, 0x60, 0x41, 0x70, 0x16, 0xC8, 0xD3, 0x02, 0x00,
    0x2F, 0x12, 0x02, 0xD0, 0x40, 0x1D, 0x98, 0x4D, 0x06, 0x99, 0x84, 0xF2, 0x68, 0x98, 0xBF, 0x86, 0xD1, 0x84, 0xC8, 0x18, 0x2A, 0xA9, 0x79, 0x50,
    0x85, 0xDE, 0x14, 0x88, 0x9A, 0xF8, 0x44, 0x02, 0xB0, 0x60, 0x62, 0x5E, 0x11, 0xE9, 0xDC, 0x18, 0x65, 0x8F, 0xFF, 0x7F, 0xFC, 0xB3, 0xF8, 0x58,
    0xEF, 0xFF, 0xFF, 0xE1, 0x95, 0xF8, 0x44, 0x02, 0xB0, 0x60, 0x62, 0x5E, 0x11, 0xE9, 0xDC, 0x18, 0x65, 0x8F, 0xFF, 0x7F, 0xFC, 0xB3, 0xF8, 0x58,
    0xFF, 0xFB, 0x14, 0xC4, 0x09, 0x83, 0xC2, 0xEC, 0xAB, 0x02, 0x0B, 0x80, 0xB6, 0x40, 0x5D, 0x95, 0x60, 0x41, 0x70, 0x16, 0xC8, 0xEF, 0xFF, 0xFF,
    0xE1, 0x9F, 0x08, 0x80, 0x56, 0x0C, 0x0C, 0x4B, 0xC2, 0x3D, 0x3B, 0x83, 0x0C, 0xB1, 0xFF, 0xEF, 0xFF, 0x96, 0x7F, 0x0B, 0x1D, 0xFF, 0xFF, 0xFC,
    0x31, 0xF8, 0x44, 0x02, 0xB0, 0x60, 0x62, 0x5E, 0x11, 0xE9, 0xDC, 0x18, 0x65, 0x8F, 0xFF, 0x7F, 0xFC, 0xB3, 0xF8, 0x58, 0xEF, 0xFF, 0xFF, 0xE1,
    0x9F, 0x08, 0x80, 0x56, 0x0C, 0x0C, 0x4B, 0xC2, 0x3D, 0x3B, 0x83, 0x0C, 0xB1, 0xFF, 0xEF, 0xFF, 0x96, 0x7F, 0x0B, 0x1D, 0xFF, 0xFF, 0xFC, 0x31,
    0xFF, 0xFB, 0x14, 0xC4, 0x17, 0x83, 0xC2, 0xEC, 0xAB, 0x02, 0x0B, 0x80, 0xB6, 0x40, 0x5D, 0x95, 0x60, 0x41, 0x70, 0x16, 0xC8, 0x96, 0x55, 0x8D,
    0xBF, 0xE9, 0xD8, 0x50, 0x01, 0xA6, 0x17, 0x80, 0x34, 0x61, 0x00, 0x17, 0xC6, 0x15, 0x40, 0xD4, 0x61, 0x56, 0x25, 0x66, 0x3E, 0xA4, 0x92, 0x62,
    0xC3, 0xED, 0x26, 0x23, 0xA5, 0x5C, 0x63, 0x10, 0x01, 0xC6, 0x0F, 0x20, 0x9E, 0x60, 0x62, 0x08, 0x26, 0x06, 0xE0, 0x12, 0xD6, 0x22, 0x02, 0x6C,
    0x93, 0xC7, 0x04, 0x3E, 0xBF, 0xFE, 0xBF, 0xFF, 0x72, 0x62, 0x28, 0x22, 0xD1, 0x2F, 0xEF, 0xFD, 0xF1, 0x15, 0x09, 0x83, 0x08, 0x8C, 0x00, 0xFE,
    0xFF, 0xFB, 0x14, 0xC4, 0x25, 0x80, 0x07, 0x74, 0x2D, 0x16, 0x15, 0xE7, 0x80, 0x00, 0xF2, 0x0C, 0xE8, 0x83, 0x36, 0xB0, 0x00, 0xC4, 0x42, 0x82,
    0xC0, 0x86, 0x24, 0x2A, 0x02, 0x11, 0xFF, 0x02, 0x70, 0xF6, 0x07, 0x80, 0x9B, 0xCB, 0xCD, 0x0D, 0x00, 0x7C, 0x49, 0x1D, 0xBF, 0xD3, 0xDE, 0x3B,
    0x52, 0x36, 0xFE, 0xFA, 0xF3, 0x66, 0xB5, 0x13, 0xDF, 0x06, 0x84, 0xA1, 0x2F, 0xCB, 0x05, 0x41, 0x5F, 0xF5, 0x2A, 0x4C, 0x41, 0x4D, 0x45, 0x34,
    0x2E, 0x30, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
    0xFF, 0xFB, 0x14, 0xC4, 0x0E, 0x83, 0xC0, 0x00, 0x01, 0xA4, 0x1C, 0x00, 0x00, 0x20, 0x00, 0x00, 0x34, 0x80, 0x00, 0x00, 0x04, 0xAA, 0xAA, 0xAA,
    0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
    0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
    0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA,
};

const std::uint8_t MP3_STEREO[] = {
    0xFF, 0xFB, 0x14, 0x64, 0x00, 0x00, 0x00, 0x66, 0x05, 0x54, 0x85, 0x24, 0x00, 0x0A, 0x00, 0x00,
    0x0D, 0x20, 0xA0, 0x00, 0x01, 0x03, 0x84, 0x1D, 0x54, 0xB9, 0x91, 0x00, 0x00, 0x00, 0x00, 0x34,
    0x83, 0x00, 0x00, 0x00, 0x15, 0x8A, 0xD1, 0xC8, 0x80, 0x10, 0x04, 0x01, 0x02, 0x4D, 0x8E, 0x1E,
    0x3C, 0x09, 0x24, 0x00, 0x00, 0x19, 0x90, 0x05, 0xE8, 0x64, 0xC1, 0x96, 0x3E, 0x04, 0xAC, 0x59,
    0x9A, 0xC4, 0x40, 0xF8, 0xB0, 0x7F, 0x2E, 0xA6, 0xC1, 0x5C, 0x24, 0x7B, 0x2C, 0xD5, 0x6B, 0x71,
    0x91, 0x14, 0x67, 0xCC, 0xC5, 0xEA, 0x77, 0xAD, 0xEE, 0xC8, 0xA8, 0xC0, 0xD7, 0x00, 0x02, 0xB2,
};

const std::uint8_t MPEG2_MONO[] = {
    0xFF, 0xF3, 0x40, 0xC4, 0x00, 0x12, 0xB0, 0x5E, 0x8C, 0x5F, 0x4F, 0x18, 0x00, 0x01, 0xA7, 0xDB, 0x6F, 0xF8, 0x57, 0xA7, 0xD0, 0xF4, 0x3D, 0x0F,
    0x57, 0xC7, 0x80, 0xAC, 0x34, 0xC8, 0x38, 0x85, 0x83, 0x9C, 0x24, 0x62, 0x66, 0x5C, 0xD4, 0x6F, 0xE2, 0x52, 0x8F, 0x22, 0x02, 0x01, 0x88, 0x3E,
    0x1F, 0x3F, 0x94, 0xE5, 0xCF, 0xF2, 0x8E, 0x9C, 0xE9, 0xF3, 0x9C, 0xBF, 0x9C, 0xE5, 0xFC, 0xE7, 0x4F, 0xBB, 0x28, 0x09, 0x83, 0xE1, 0xF2, 0xE0,
    0xF8, 0x20, 0x08, 0x38, 0x40, 0x03, 0x07, 0xCF, 0xC3, 0xE0, 0x81, 0xCC, 0xB8, 0x7F, 0xBB, 0xA5, 0x82, 0x48, 0x01, 0x20, 0xC3, 0x09, 0x82, 0xB4,
    0x54, 0x03, 0xE4, 0xC8, 0x4C, 0xAA, 0x56, 0x30, 0xFF, 0xF3, 0x42, 0xC4, 0x10, 0x17, 0xE9, 0x66, 0x70, 0x0B, 0x9C, 0x80, 0x00, 0xF5, 0xFD, 0x40,
    0x0D, 0x08, 0x52, 0x26, 0x1E, 0x19, 0x33, 0xB0, 0x6F, 0x71, 0x01, 0x87, 0xC4, 0x01, 0x23, 0x21, 0xE0, 0x41, 0x9E, 0x44, 0xCB, 0x0A, 0x16, 0x4A,
    0x16, 0x1A, 0x16, 0x83, 0xF8, 0xA4, 0x84, 0xA4, 0x21, 0x6F, 0xC8, 0x68, 0xE6, 0x8C, 0xA9, 0x35, 0xFE, 0x39, 0xC3, 0x2C, 0x4C, 0x91, 0x52, 0x03,
    0xFF, 0x99, 0x17, 0x8B, 0xC6, 0x25, 0xD2, 0xEA, 0x5F, 0xFF, 0x97, 0x8B, 0xC8, 0x97, 0x4B, 0xA0, 0xD0, 0x57, 0xFE, 0x0A, 0x88, 0x82, 0xA0, 0xA8,
    0x88, 0xF1, 0xDF, 0xFF, 0x42, 0x00, 0x6D, 0xC4, 0xDA, 0xED, 0x87, 0xEE, 0x96, 0xAB, 0xD0, 0x5B, 0x20, 0xFF, 0xF3, 0x40, 0xC4, 0x0C, 0x10, 0xD8,
    0x56, 0x4C, 0x7F, 0xDE, 0x00, 0x00, 0x28, 0x30, 0x18, 0x09, 0x82, 0x11, 0x82, 0x38, 0x06, 0x18, 0x17, 0x84, 0xC1, 0x87, 0x38, 0x60, 0x1A, 0xC5,
    0x8F, 0xF9, 0x87, 0x80, 0x58, 0x94, 0x03, 0xE2, 0x83, 0x00, 0x40, 0x09, 0x7B, 0xB1, 0x17, 0xFA, 0x57, 0x3B, 0xFE, 0xAA, 0xFF, 0x4F, 0xFF, 0xC5,
    0x77, 0xFD, 0xBF, 0xFF, 0xD9, 0xFB, 0xF6, 0x7F, 0x45, 0x9D, 0xBF, 0xDF, 0xFD, 0xF5, 0xA0, 0x00, 0x00, 0xC3, 0x75, 0xA6, 0xB7, 0x61, 0x9E, 0x40,
    0xC0, 0x5D, 0x99, 0xAD, 0x2E, 0x62, 0x26, 0xB0, 0x43, 0x60, 0x08, 0x95, 0xA9, 0x8D, 0x7D, 0x97, 0x74, 0xFB, 0x22, 0xBD, 0xDF, 0xF9, 0x1F, 0xF6,
    0xB3, 0xFF, 0xF3, 0x42, 0xC4, 0x23, 0x0B, 0x20, 0x3E, 0x4E, 0x5E, 0x0F, 0x9E, 0x24, 0xFF, 0xF6, 0xFF, 0xEA, 0xFE, 0xAE, 0xEF, 0xFF, 0x5E, 0x95,
    0xFD, 0xEA, 0xEC, 0xD2, 0xD9, 0x30, 0x22, 0x43, 0x3A, 0x0A, 0x80, 0x0C, 0x5F, 0xD3, 0x00, 0x28, 0x00, 0x33, 0x01, 0x0C, 0x03, 0x83, 0x9C, 0x8C,
    0xE2, 0xD3, 0xB9, 0x08, 0x0E, 0x35, 0x42, 0x26, 0x83, 0x0A, 0x96, 0x08, 0x08, 0xA2, 0xA5, 0x77, 0xD3, 0xF4, 0x7B, 0x5E, 0x97, 0xBA, 0xBE, 0xFD,
    0x72, 0x0E, 0x23, 0x59, 0xFB, 0xB7, 0xD3, 0xAE, 0x1A, 0x8B, 0xF2, 0xD7, 0x28, 0x26, 0xF8, 0x1B, 0xD2, 0xA5, 0x2C, 0xA5, 0xE4, 0x97, 0x5D, 0xBD,
    0x89, 0x53, 0xB5, 0x29, 0x24, 0xF4, 0x0D, 0xFD, 0x76, 0xD8, 0xFF, 0xF3, 0x40, 0xC4, 0x52, 0x15, 0x61, 0x56, 0x10, 0x00, 0xFE, 0xCA, 0x64, 0x32,
    0x9B, 0xDC, 0xF5, 0x16, 0xC7, 0x23, 0x72, 0x09, 0x06, 0x7F, 0x85, 0x49, 0x63, 0x86, 0x22, 0x0C, 0x46, 0x41, 0x93, 0x0B, 0x41, 0xF3, 0x0F, 0x86,
    0x43, 0x1B, 0x81, 0x63, 0xDE, 0x0F, 0xC3, 0x1C, 0xC2, 0xB0, 0x00, 0x24, 0x0A, 0x02, 0x10, 0x52, 0x03, 0xB5, 0xBB, 0xF8, 0x58, 0xF5, 0x0C, 0x15,
    0x2F, 0xD1, 0xED, 0x4C, 0x32, 0xAF, 0xFE, 0x4F, 0xFE, 0xFD, 0xFD, 0x56, 0xEA, 0x74, 0xE7, 0xFF, 0xFD, 0x9E, 0x29, 0xFD, 0x5E, 0x51, 0x58, 0x00,
    0x34, 0xA2, 0x41, 0x20, 0x90, 0x4A, 0x1C, 0x0D, 0x80, 0x05, 0x9B, 0x49, 0x46, 0x22, 0x10, 0x0E, 0x63, 0x06, 0xFF, 0xF3, 0x42, 0xC4, 0x57, 0x10,
    0xB0, 0x56, 0x58, 0x7F, 0x5D, 0x10, 0x02, 0x20, 0xA2, 0x41, 0x60, 0x13, 0x2B, 0xEE, 0x07, 0x0D, 0x9B, 0xAC, 0x19, 0x8C, 0xA2, 0x19, 0xB3, 0xA9,
    0xC5, 0x02, 0x2B, 0xB0, 0xF7, 0x07, 0xBC, 0xDA, 0x0F, 0xC3, 0x86, 0x1B, 0x03, 0x40, 0x20, 0x38, 0x61, 0x6F, 0x60, 0x6B, 0xA6, 0x81, 0xB0, 0x12,
    0x00, 0xA8, 0x38, 0x84, 0xE1, 0xF3, 0x92, 0x60, 0xDF, 0x43, 0xBC, 0x0D, 0x8F, 0x78, 0x6A, 0xB2, 0x78, 0x9C, 0x2D, 0x89, 0xB8, 0x2E, 0x78, 0x52,
    0x62, 0x03, 0x7C, 0x80, 0x15, 0x08, 0x21, 0x52, 0x3D, 0x88, 0x4A, 0x6C, 0x39, 0x24, 0xB7, 0xF2, 0x70, 0xE9, 0xBA, 0x65, 0xF7, 0x27, 0xC5, 0x9A,
    0x2E, 0x11, 0xAC, 0xFF, 0xF3, 0x40, 0xC4, 0x70, 0x25, 0x89, 0xC2, 0x7D, 0xBF, 0x9B, 0xA0, 0x00, 0x40, 0x4A, 0x03, 0x9C, 0x65, 0xFF, 0x76, 0x74,
    0x19, 0x06, 0xA0, 0x45, 0x8B, 0xE4, 0xD1, 0xF2, 0x65, 0x23, 0x13, 0x53, 0x1F, 0xE9, 0x2E, 0x5F, 0x95, 0x10, 0x88, 0x8B, 0x01, 0x87, 0xAF, 0xFF,
    0xFF, 0xFF, 0xFF, 0x47, 0xFE, 0x85, 0xAA, 0x4B, 0x63, 0x0C, 0x40, 0x30, 0xCD, 0x4D, 0x1E, 0x53, 0xA4, 0x64, 0x03, 0x4E, 0x03, 0x9E, 0x40, 0xE3,
    0x41, 0x25, 0x1A, 0x27, 0x02, 0x8E, 0x77, 0xD5, 0x2B, 0xC8, 0x17, 0x00, 0xC5, 0x11, 0x5E, 0xA5, 0x51, 0x6D, 0x91, 0xF9, 0xD6, 0xAB, 0x79, 0xF6,
    0x67, 0x46, 0x42, 0xC0, 0x08, 0x12, 0x26, 0xB4, 0x28, 0x59, 0xDB, 0xFF, 0xF3, 0x42, 0xC4, 0x34, 0x13, 0xB8, 0xC6, 0x1C, 0x01, 0xD9, 0x48, 0x00,
    0x8F, 0xAE, 0xA9, 0x08, 0xA5, 0xA5, 0x50, 0xB2, 0xE2, 0xA1, 0xB1, 0x28, 0x2A, 0xA0, 0x68, 0x60, 0x76, 0x22, 0x0E, 0x08, 0x8F, 0x7C, 0xA9, 0xD2,
    0xBF, 0xFC, 0x45, 0x4C, 0x41, 0x4D, 0x45, 0x34, 0x2E, 0x31, 0x20, 0x28, 0x61, 0x6C, 0x70, 0x68, 0x61, 0x20, 0x30, 0x29, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
    0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55,
};

const std::uint8_t HEAAC_V2_MONO[] = {
    0xFF, 0xF1, 0x58, 0x40, 0x10, 0x02, 0x80, 0x01, 0x40, 0x22, 0x80, 0xA3, 0x6E, 0xEF, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4A, 0x80,
    0x00, 0x06, 0xF5, 0x61, 0x0A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A,
    0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A,
    0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A,
    0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A,
    0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5E, 0xFF, 0xF1, 0x58, 0x40, 0x10, 0x02, 0x80, 0x01, 0x40, 0x42, 0x80, 0xA3, 0x78, 0x46, 0x81, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x38, 0x76, 0xE4, 0x89, 0xB5, 0x65, 0xE5, 0xDF, 0xFE, 0xB7, 0x32, 0x7C, 0x7F, 0xF0, 0x00, 0x06, 0xF4, 0xC1, 0x0A, 0x5A,
    0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A,
    0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A,
    0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A,
    0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x5E, 0xFF, 0xF1, 0x58, 0x40, 0x18, 0xA2, 0x38, 0x01,
    0x0A, 0x97, 0x98, 0xD8, 0x73, 0x75, 0x18, 0xBB, 0x6D, 0xCD, 0xA6, 0xE8, 0x7F, 0x09, 0xD5, 0xA0, 0x7E, 0x99, 0xC7, 0x42, 0xF2, 0x57, 0xBB, 0xC8,
    0xAB, 0x51, 0x57, 0x0A, 0xBF, 0x56, 0x8A, 0x40, 0x48, 0xFB, 0xCC, 0xF1, 0xFF, 0x4E, 0x4C, 0x21, 0xEE, 0x7F, 0x10, 0xFD, 0xA6, 0xB4, 0xE2, 0xCC,
    0x52, 0xA9, 0x38, 0x00, 0x00, 0xC4, 0x1A, 0x9A, 0xD2, 0x05, 0xE8, 0x94, 0xDB, 0xA5, 0x47, 0xFE, 0x92, 0xFC, 0x12, 0x41, 0x11, 0x08, 0x01, 0x22,
    0x65, 0x54, 0x28, 0x24, 0x16, 0x72, 0xE9, 0xAA, 0xC7, 0x45, 0x33, 0xEC, 0x74, 0x13, 0xAC, 0x84, 0xD5, 0xD4, 0x95, 0xCB, 0x41, 0x9B, 0x55, 0x2D,
    0xD5, 0xAC, 0x5C, 0xEF, 0xD4, 0x75, 0xF8, 0xD5, 0xCE, 0xC9, 0x64, 0xD9, 0xF5, 0x80, 0xD3, 0xD9, 0xAA, 0x5F, 0x1E, 0x45, 0x4F, 0xEA, 0x5F, 0xF8,
    0xBF, 0x48, 0x1F, 0xAD, 0xDF, 0x0C, 0xE5, 0xF1, 0x7F, 0x65, 0xC0, 0x12, 0xFA, 0xBF, 0xE6, 0x40, 0x0D, 0xAA, 0xFD, 0x40, 0x02, 0x58, 0x64, 0xA4,
    0x03, 0x2A, 0xC1, 0xAA, 0x79, 0x01, 0x6D, 0x37, 0x60, 0x78, 0x7B, 0x2B, 0x1B, 0x62, 0x6C, 0x87, 0xA7, 0xA2, 0xDB, 0x65, 0x00, 0xDE, 0x0F, 0xA0,
    0x50, 0x00, 0x00, 0x00, 0x00, 0x01, 0xDB, 0x92, 0x26, 0xD5, 0x97, 0x97, 0x7F, 0xFA, 0xDC, 0xC9, 0xF1, 0xFF, 0xC0, 0x01, 0xC0, 0xFF, 0xF1, 0x58,
    0x40, 0x15, 0x02, 0x10, 0x01, 0x3C, 0xF3, 0x08, 0xB6, 0xA1, 0x99, 0x0C, 0x42, 0x0A, 0xA1, 0x40, 0xF6, 0x05, 0x0A, 0x6C, 0x0B, 0xC0, 0x1F, 0x1F,
    0x19, 0x9D, 0x15, 0x2A, 0x56, 0x97, 0x6C, 0x63, 0x88, 0xF4, 0x89, 0x13, 0x53, 0xA1, 0x9D, 0x8E, 0x9A, 0x93, 0x0C, 0x6A, 0x18, 0x0F, 0x2C, 0xCB,
    0x53, 0xB3, 0x93, 0xA9, 0xA9, 0x32, 0x63, 0xC3, 0x0C, 0x07, 0xF0, 0xF1, 0x3C, 0x98, 0xB9, 0x6B, 0x75, 0xB0, 0x95, 0xAD, 0x62, 0xDC, 0xA4, 0xB4,
    0x75, 0xE1, 0xAD, 0xE9, 0x64, 0x31, 0x51, 0x24, 0xAE, 0x6E, 0x20, 0xC0, 0x9D, 0x70, 0x25, 0x47, 0x1D, 0x67, 0x4D, 0x5C, 0xE1, 0xDA, 0x4E, 0x8A,
    0x9E, 0xF9, 0xFA, 0x62, 0x16, 0xDA, 0x99, 0x9F, 0xD0, 0xDC, 0x7D, 0xBD, 0x5F, 0x31, 0x8B, 0xC2, 0xE8, 0xD0, 0xB8, 0xE5, 0xC6, 0xC0, 0x37, 0x8F,
    0x68, 0xBC, 0x92, 0x4C, 0xD0, 0x00, 0x01, 0xFC, 0xFD, 0x43, 0xF2, 0xF5, 0xFF, 0x9F, 0xBF, 0xAD, 0x6D, 0x56, 0x0D, 0x3F, 0xF4, 0xA5, 0xD9, 0x17,
    0xFF, 0x20, 0x02, 0x7C, 0x02, 0xCC, 0x8B, 0x26, 0x49, 0xFF, 0xFB, 0x9E, 0xA2, 0x00, 0x0F, 0xE4, 0xDF, 0xF0, 0x00, 0x00, 0x70,
};

const std::uint8_t HEAAC_STEREO[] = {
    0xFF, 0xF1, 0x58, 0x80, 0x10, 0x02, 0xC0, 0x21, 0x21, 0x45, 0x00, 0x14, 0x50, 0x01, 0x46, 0xAD, 0xD5, 0x81, 0x75, 0x00, 0x00, 0x00, 0x1C, 0x60,
    0x18, 0x0D, 0xEA, 0xC2, 0x14, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4,
    0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4,
    0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4,
    0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4,
    0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xB4, 0xBC, 0xFF, 0xF1, 0x58, 0x80, 0x1B, 0x62, 0x90, 0x21, 0x4A, 0xCC, 0x80, 0x1F, 0xEA, 0xFE, 0xBF, 0xC8,
    0x87, 0x77, 0x07, 0x5B, 0x6B, 0x0A, 0xDA, 0x70, 0x6A, 0xC6, 0x8F, 0xE1, 0xE6, 0xC4, 0x36, 0x01, 0x48, 0xB1, 0x94, 0xF0, 0x67, 0x71, 0x13, 0x21,
    0x28, 0xB0, 0x74, 0xC1, 0x02, 0x0B, 0xED, 0x1B, 0x75, 0xF2, 0x1D, 0x89, 0x8A, 0xFA, 0xCB, 0x17, 0x0D, 0x51, 0xAE, 0x81, 0x2D, 0xB3, 0x27, 0x07,
    0x00, 0x69, 0x11, 0x1E, 0x51, 0x2E, 0x56, 0x4C, 0xD1, 0x9C, 0x39, 0x65, 0xED, 0x43, 0x53, 0x4E, 0x4E, 0x22, 0x8D, 0x5D, 0x48, 0x56, 0x50, 0x66,
    0x75, 0x4B, 0x3D, 0x6B, 0x10, 0xE5, 0x38, 0x97, 0x8D, 0x5C, 0xEC, 0xCC, 0x6F, 0xDA, 0x1D, 0xD5, 0x99, 0x0C, 0xBD, 0x50, 0xDB, 0x92, 0xDE, 0x06,
    0xD1, 0x0A, 0xE2, 0xD5, 0x32, 0x9C, 0xEA, 0x82, 0x1A, 0x30, 0x72, 0x92, 0xC1, 0x30, 0x88, 0xAC, 0x38, 0x15, 0xD9, 0xE7, 0x22, 0x5A, 0x97, 0x94,
    0x0D, 0xE4, 0xFF, 0xFF, 0xFC, 0xC8, 0xD0, 0xEE, 0xDB, 0x60, 0x26, 0x6D, 0x11, 0x0D, 0x69, 0x10, 0x61, 0x63, 0xA7, 0xE7, 0xB7, 0x58, 0x11, 0x63,
    0x29, 0xE0, 0xFB, 0xBD, 0x8E, 0x3C, 0x98, 0xBC, 0x01, 0x7E, 0x8F, 0x7B, 0xF7, 0xCB, 0x3A, 0xC2, 0xC0, 0xC2, 0xC2, 0xCB, 0x01, 0x1F, 0xA3, 0x94,
    0xE8, 0x28, 0x44, 0x40, 0x52, 0x10, 0x42, 0x48, 0x0A, 0x94, 0x53, 0x9D, 0x57, 0xB0, 0x4B, 0x3E, 0x50, 0x80, 0xDF, 0xD2, 0x70, 0x30, 0x95, 0x33,
    0x92, 0x2C, 0xAD, 0x9D, 0x59, 0x74, 0x83, 0xC0, 0x00, 0x00, 0x38, 0xFF, 0xF1, 0x58, 0x80, 0x16, 0xC2, 0x74, 0x21, 0x79, 0x08, 0x00, 0x87, 0xFF,
    0xFF, 0xCF, 0x11, 0x6C, 0xCC, 0x21, 0x92, 0x14, 0x02, 0x80, 0xE8, 0x05, 0x50, 0x10, 0x50, 0x3F, 0xC7, 0xC6, 0x67, 0x50, 0xB0, 0xBB, 0x63, 0x1A,
    0x77, 0x48, 0xF3, 0x0E, 0x0A, 0x02, 0x2F, 0xC6, 0xDA, 0xD2, 0xFA, 0xDA, 0x2D, 0x32, 0x15, 0x6E, 0xEE, 0xF0, 0x11, 0x7F, 0x0F, 0x13, 0xC9, 0x48,
    0xEB, 0x84, 0x2D, 0x63, 0xAD, 0xAD, 0x61, 0xCA, 0x43, 0x5E, 0x1A, 0xDC, 0x31, 0x76, 0x4B, 0x9C, 0xBB, 0xD1, 0xF7, 0xD4, 0x84, 0xF0, 0x35, 0x83,
    0x78, 0xEE, 0x95, 0x05, 0x2E, 0x61, 0x76, 0xDB, 0xE1, 0x68, 0xC9, 0x23, 0xA4, 0x1E, 0xAA, 0x71, 0xCA, 0x9A, 0xA5, 0xEE, 0x88, 0x0D, 0x0F, 0xE7,
    0xFE, 0x55, 0x6D, 0x0F, 0x61, 0xA3, 0xAE, 0xEE, 0xF3, 0x08, 0xCB, 0x13, 0x08, 0x28, 0x0A, 0x1E, 0x28, 0x40, 0x70, 0xA0, 0xA7, 0x84, 0x14, 0x15,
    0xF5, 0xD0, 0x50, 0x53, 0x51, 0x5F, 0x32, 0x89, 0xA8, 0xAC, 0x1F, 0x73, 0x62, 0xD1, 0x67, 0x53, 0x57, 0x86, 0x2C, 0x80, 0x44, 0xFB, 0xC2, 0xF4,
    0xAF, 0x24, 0x93, 0x1D, 0x40, 0x00, 0xFF, 0x89, 0x36, 0xFF, 0xC6, 0x45, 0x23, 0x7F, 0xF0, 0x5B, 0xCC, 0x00, 0x00, 0x00, 0x03, 0x20, 0x0C, 0x01,
    0x38,
};
constexpr std::int32_t errorApiFail = static_cast<std::int32_t>(0x807F0000);
constexpr std::int32_t errorInvalidType = static_cast<std::int32_t>(0x807F0001);
constexpr std::int32_t errorArg = static_cast<std::int32_t>(0x807F0002);
constexpr std::int32_t errorInvalidParamSize = static_cast<std::int32_t>(0x807F0004);
constexpr std::int32_t errorInvalidBsiInfoSize = static_cast<std::int32_t>(0x807F0005);
constexpr std::int32_t errorInvalidAuInfoSize = static_cast<std::int32_t>(0x807F0006);
constexpr std::int32_t errorInvalidCtrlPointer = static_cast<std::int32_t>(0x807F0008);
constexpr std::int32_t errorInvalidParamPointer = static_cast<std::int32_t>(0x807F0009);
constexpr std::int32_t errorInvalidBsiInfoPointer = static_cast<std::int32_t>(0x807F000A);
constexpr std::int32_t errorInvalidAuInfoPointer = static_cast<std::int32_t>(0x807F000B);
constexpr std::int32_t errorInvalidAuPointer = static_cast<std::int32_t>(0x807F000D);
constexpr std::int32_t errorInvalidPcmPointer = static_cast<std::int32_t>(0x807F000E);
constexpr std::int32_t errorInvalidHandle = static_cast<std::int32_t>(0x807F000F);
constexpr std::int32_t errorInvalidWordLength = static_cast<std::int32_t>(0x807F0010);
constexpr std::int32_t errorInvalidAuSize = static_cast<std::int32_t>(0x807F0011);
constexpr std::int32_t errorInvalidPcmSize = static_cast<std::int32_t>(0x807F0012);
constexpr std::int32_t errorInvalidConfigNumber = static_cast<std::int32_t>(0x807F0303);
constexpr std::int32_t errorInvalidAt9Config = static_cast<std::int32_t>(0x807F1000);

struct Streams {
    AudiodecAuInfo au{sizeof(AudiodecAuInfo), nullptr, 0};
    AudiodecPcmItem pcm{sizeof(AudiodecPcmItem), nullptr, 0};
    std::vector<std::uint8_t> output = std::vector<std::uint8_t>(16384);
};

std::int32_t Decode(std::int32_t handle, AudiodecCtrl& ctrl, Streams& streams, const std::uint8_t* data, std::size_t size, std::uint32_t room = 16384) {
    streams.au.p_au_addr = const_cast<std::uint8_t*>(data);
    streams.au.ui_au_size = static_cast<std::uint32_t>(size);
    streams.pcm.p_pcm_addr = streams.output.data();
    streams.pcm.ui_pcm_size = room;
    ctrl.pAuInfo = &streams.au;
    ctrl.pPcmItem = &streams.pcm;
    return sceAudiodecDecode(handle, &ctrl);
}

int ZeroCrossings(const std::int16_t* samples, std::size_t count, std::size_t stride) {
    int crossings = 0;
    for (std::size_t i = stride; i < count * stride; i += stride) crossings += (samples[i - stride] < 0) != (samples[i] < 0);
    return crossings;
}

std::size_t AdtsLength(const std::uint8_t* frame) {
    return static_cast<std::size_t>((frame[3] & 3) << 11 | frame[4] << 3 | frame[5] >> 5);
}

struct M4aacExtendedParam {
    AudiodecParamM4aac base;
    std::uint32_t enableNondelayOutput;
    std::uint32_t surroundChannelInterleaveOrder;
};

void TestAac(bool adts, std::uint32_t maxChannels = 2, std::uint32_t paramSize = sizeof(AudiodecParamM4aac), std::uint32_t enableNondelayOutput = 0, std::uint32_t surroundChannelInterleaveOrder = 0) {
    M4aacExtendedParam param{{paramSize, 1, adts ? 1u : 2u, 3, maxChannels, 0}, enableNondelayOutput, surroundChannelInterleaveOrder};
    AudiodecM4aacInfo info{sizeof(info), 0, 0, 0, 0};
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 3);
    Require(handle > 0 && info.ui_sampling_freq == 48000 && info.ui_number_of_channels == maxChannels);
    Streams streams;
    int crossings = 0;
    for (std::size_t offset = 0, frame = 0; offset < sizeof(AAC_ADTS); offset += AdtsLength(AAC_ADTS + offset), ++frame) {
        const std::size_t length = AdtsLength(AAC_ADTS + offset);
        const std::uint8_t* data = adts ? AAC_ADTS + offset : AAC_ADTS + offset + 7;
        const std::size_t size = adts ? sizeof(AAC_ADTS) - offset : length - 7;
        Require(Decode(handle, ctrl, streams, data, size) == 0);
        Require(streams.au.ui_au_size == (adts ? length : length - 7));
        Require(streams.pcm.ui_pcm_size == 1024 * 2 * 2 && info.i_result == 0);
        Require(info.ui_sampling_freq == 48000 && info.ui_number_of_channels == 2 && info.ui_heaac == 0);
        if (frame == 2) crossings = ZeroCrossings(reinterpret_cast<const std::int16_t*>(streams.output.data()), 1024, 2);
    }
    Require(crossings >= 38 && crossings <= 46);
    Require(Decode(handle, ctrl, streams, AAC_ADTS, sizeof(AAC_ADTS), 1024) == errorInvalidPcmSize);
    if (adts) {
        Require(Decode(handle, ctrl, streams, AAC_ADTS, 50) == errorApiFail && info.i_result == -5);
        Require(Decode(handle, ctrl, streams, AAC_ADTS + 1, 50) == errorApiFail && info.i_result == -4);
    }
    Require(sceAudiodecClearContext(handle) == 0);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}

std::vector<std::uint8_t> AdtsFrameOfBlocks(std::size_t blocks, bool withCrc) {
    std::vector<std::uint8_t> payload;
    std::vector<std::size_t> positions;
    const std::uint8_t* frame = AAC_ADTS;
    for (std::size_t block = 0; block < blocks; ++block, frame += AdtsLength(frame)) {
        positions.push_back(payload.size());
        payload.insert(payload.end(), frame + 7, frame + AdtsLength(frame));
        if (withCrc && blocks > 1) payload.insert(payload.end(), {0xA5, 0x5A});
    }
    std::vector<std::uint8_t> merged(AAC_ADTS, AAC_ADTS + 7);
    if (withCrc) {
        merged[1] &= 0xFE;
        for (std::size_t block = 1; block < blocks; ++block) {
            merged.push_back(static_cast<std::uint8_t>(positions[block] >> 8));
            merged.push_back(static_cast<std::uint8_t>(positions[block]));
        }
        merged.insert(merged.end(), {0xA5, 0x5A});
    }
    merged.insert(merged.end(), payload.begin(), payload.end());
    merged[3] = static_cast<std::uint8_t>((merged[3] & 0xFC) | merged.size() >> 11);
    merged[4] = static_cast<std::uint8_t>(merged.size() >> 3);
    merged[5] = static_cast<std::uint8_t>((merged[5] & 0x1F) | merged.size() << 5);
    merged[6] = static_cast<std::uint8_t>((merged[6] & 0xFC) | (blocks - 1));
    return merged;
}

void TestAdtsFrameOfBlocks(std::size_t blocks, bool withCrc) {
    AudiodecParamM4aac param{sizeof(param), 1, 1, 3, 2, 0};
    AudiodecM4aacInfo info{sizeof(info), 0, 0, 0, 0};
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 3);
    Require(handle > 0);
    Streams streams;
    constexpr std::size_t blockBytes = 1024 * 2 * 2;
    std::vector<std::uint8_t> expected;
    const std::uint8_t* frame = AAC_ADTS;
    for (std::size_t block = 0; block < blocks; ++block, frame += AdtsLength(frame)) {
        Require(Decode(handle, ctrl, streams, frame, AdtsLength(frame)) == 0);
        Require(streams.pcm.ui_pcm_size == blockBytes);
        expected.insert(expected.end(), streams.output.begin(), streams.output.begin() + blockBytes);
    }
    Require(sceAudiodecClearContext(handle) == 0);
    const std::vector<std::uint8_t> merged = AdtsFrameOfBlocks(blocks, withCrc);
    const std::int32_t result = Decode(handle, ctrl, streams, merged.data(), merged.size());
    const bool samePcm = streams.pcm.ui_pcm_size == expected.size() && std::equal(expected.begin(), expected.end(), streams.output.begin());
    std::fprintf(stderr, "ADTS frame of %zu blocks, CRC %d: result %08x, %u of %zu PCM bytes, same PCM %d\n", blocks, withCrc, static_cast<unsigned>(result), streams.pcm.ui_pcm_size, expected.size(), samePcm);
    Require(result == 0 && info.i_result == 0);
    Require(streams.au.ui_au_size == merged.size());
    Require(samePcm);
    if (withCrc && blocks > 1) {
        for (const std::uint8_t high : {std::uint8_t{0x00}, std::uint8_t{0xFF}}) {
            std::vector<std::uint8_t> misplaced = merged;
            misplaced[7] = high;
            misplaced[8] = 0;
            Require(Decode(handle, ctrl, streams, misplaced.data(), misplaced.size()) == errorApiFail && info.i_result == -4);
        }
    }
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}
void TestAacUnopenableLayout() {
    AudiodecParamM4aac param{sizeof(param), 1, 1, 3, 2, 0};
    AudiodecM4aacInfo info{sizeof(info), 0, 0, 0, 0};
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 3);
    Require(handle > 0);
    Streams streams;
    const std::size_t length = AdtsLength(AAC_ADTS);
    std::vector<std::uint8_t> reserved(AAC_ADTS, AAC_ADTS + length);
    reserved[2] = static_cast<std::uint8_t>((reserved[2] & 0xC3) | 13 << 2);
    Require(Decode(handle, ctrl, streams, reserved.data(), reserved.size()) == errorApiFail && info.i_result == -4);
    Require(streams.au.ui_au_size == 0 && streams.pcm.ui_pcm_size == 0);
    Require(Decode(handle, ctrl, streams, reserved.data(), reserved.size()) == errorApiFail && info.i_result == -4);
    Require(sceAudiodecClearContext(handle) == 0);
    Require(Decode(handle, ctrl, streams, AAC_ADTS, length) == 0);
    Require(streams.au.ui_au_size == length && streams.pcm.ui_pcm_size == 1024 * 2 * 2 && info.i_result == 0);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}

void TestAacRaw51(std::uint32_t maxChannels) {
    AudiodecParamM4aac param{sizeof(param), 1, 2, 3, maxChannels, 0};
    AudiodecM4aacInfo info{sizeof(info), 0, 0, 0, 0};
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 3);
    Require(handle > 0 && info.ui_number_of_channels == maxChannels);
    Streams streams;
    Require(Decode(handle, ctrl, streams, AAC_RAW_51, sizeof(AAC_RAW_51)) == 0);
    Require(streams.pcm.ui_pcm_size == 1024 * 6 * 2);
    Require(info.ui_sampling_freq == 48000 && info.ui_number_of_channels == 6 && info.i_result == 0);
    Require(sceAudiodecClearContext(handle) == 0);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}

void TestClearedRawAacSearchesLayoutsAgain() {
    AudiodecParamM4aac param{sizeof(param), 1, 2, 3, 6, 0};
    AudiodecM4aacInfo info{sizeof(info), 0, 0, 0, 0};
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 3);
    Require(handle > 0);
    Streams streams;
    Require(Decode(handle, ctrl, streams, AAC_ADTS + 7, AdtsLength(AAC_ADTS) - 7) == 0);
    Require(streams.pcm.ui_pcm_size == 1024 * 2 * 2 && info.ui_number_of_channels == 2);
    Require(sceAudiodecClearContext(handle) == 0);
    Require(Decode(handle, ctrl, streams, AAC_RAW_51, sizeof(AAC_RAW_51)) == 0);
    Require(streams.pcm.ui_pcm_size == 1024 * 6 * 2 && info.ui_number_of_channels == 6 && info.i_result == 0);
    Require(sceAudiodecClearContext(handle) == 0);
    Require(Decode(handle, ctrl, streams, AAC_ADTS + 7, AdtsLength(AAC_ADTS) - 7) == 0);
    Require(streams.pcm.ui_pcm_size == 1024 * 2 * 2 && info.ui_number_of_channels == 2);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}

double UpperHalfEnergyShare(const std::int16_t* samples, std::size_t count, std::size_t stride) {
    double upper = 0;
    double total = 0;
    for (std::size_t bin = 1; bin < count / 2; ++bin) {
        double real = 0;
        double imaginary = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const double phase = 2 * std::numbers::pi * static_cast<double>(bin * i % count) / static_cast<double>(count);
            real += samples[i * stride] * std::cos(phase);
            imaginary += samples[i * stride] * std::sin(phase);
        }
        total += real * real + imaginary * imaginary;
        if (bin >= count / 4) upper += real * real + imaginary * imaginary;
    }
    return upper / total;
}

void TestHeAac(const std::uint8_t* stream, std::size_t streamSize, std::uint32_t channels, bool adts, bool highEfficiency) {
    AudiodecParamM4aac param{sizeof(param), 1, adts ? 1u : 2u, 6, channels, highEfficiency ? 1u : 0u};
    AudiodecM4aacInfo info{sizeof(info), 0, 0, 0, 0};
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 3);
    Require(handle > 0);
    Streams streams;
    const std::uint32_t samples = highEfficiency ? 2048 : 1024;
    const std::uint32_t room = samples * channels * 2;
    for (std::size_t offset = 0; offset < streamSize; offset += AdtsLength(stream + offset)) {
        const std::size_t length = AdtsLength(stream + offset);
        Require(Decode(handle, ctrl, streams, adts ? stream + offset : stream + offset + 7, adts ? length : length - 7, room) == 0);
        Require(streams.au.ui_au_size == (adts ? length : length - 7));
        Require(streams.pcm.ui_pcm_size == room && info.i_result == 0);
        Require(info.ui_sampling_freq == (highEfficiency ? 48000u : 24000u) && info.ui_number_of_channels == channels);
    }
    if (highEfficiency) {
        Require(info.ui_heaac == 1);
        Require(UpperHalfEnergyShare(reinterpret_cast<const std::int16_t*>(streams.output.data()), samples, channels) > 0.02);
    }
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}

struct ProgramElements {
    std::vector<std::uint8_t> front;
    std::vector<std::uint8_t> side;
    std::vector<std::uint8_t> back;
    std::vector<std::uint8_t> lfe;
};

constexpr std::uint8_t pairElement = 0x10;

struct BitWriter {
    std::vector<std::uint8_t> bytes;
    std::size_t bits = 0;

    void Put(std::uint32_t value, int width) {
        for (int bit = width - 1; bit >= 0; --bit, ++bits) {
            if (bits % 8 == 0) bytes.push_back(0);
            bytes.back() |= static_cast<std::uint8_t>((value >> bit & 1) << (7 - bits % 8));
        }
    }
};

std::vector<std::uint8_t> ProgramConfigElement(const ProgramElements& elements, std::uint32_t samplingIndex, bool withOptionalFields = false, BitWriter writer = {}) {
    writer.Put(5, 3);
    writer.Put(withOptionalFields ? 3 : 0, 4);
    writer.Put(1, 2);
    writer.Put(samplingIndex, 4);
    writer.Put(static_cast<std::uint32_t>(elements.front.size()), 4);
    writer.Put(static_cast<std::uint32_t>(elements.side.size()), 4);
    writer.Put(static_cast<std::uint32_t>(elements.back.size()), 4);
    writer.Put(static_cast<std::uint32_t>(elements.lfe.size()), 2);
    writer.Put(withOptionalFields ? 2 : 0, 3);
    writer.Put(withOptionalFields ? 1 : 0, 4);
    for (const int width : {4, 4, 3}) {
        writer.Put(withOptionalFields, 1);
        if (withOptionalFields) writer.Put(5, width);
    }
    for (const auto* group : {&elements.front, &elements.side, &elements.back}) {
        for (const std::uint8_t element : *group) writer.Put(element, 5);
    }
    for (const std::uint8_t element : elements.lfe) writer.Put(element, 4);
    if (withOptionalFields) {
        writer.Put(0x12, 8);
        writer.Put(0x13, 5);
    }
    writer.bits = writer.bytes.size() * 8;
    writer.Put(withOptionalFields ? 3 : 0, 8);
    if (withOptionalFields) writer.Put(0xA1B2FF, 24);
    return writer.bytes;
}

std::vector<std::uint8_t> AdtsFrame(const std::uint8_t* header, std::uint32_t channelConfiguration, const std::vector<std::uint8_t>& prefix, const std::vector<std::uint8_t>& block) {
    std::vector<std::uint8_t> frame(header, header + 7);
    frame.insert(frame.end(), prefix.begin(), prefix.end());
    frame.insert(frame.end(), block.begin(), block.end());
    frame[2] = static_cast<std::uint8_t>((frame[2] & 0xFE) | channelConfiguration >> 2);
    frame[3] = static_cast<std::uint8_t>((frame[3] & 0x3C) | (channelConfiguration & 3) << 6 | frame.size() >> 11);
    frame[4] = static_cast<std::uint8_t>(frame.size() >> 3);
    frame[5] = static_cast<std::uint8_t>((frame[5] & 0x1F) | frame.size() << 5);
    return frame;
}

std::vector<std::vector<std::uint8_t>> AdtsBlocks(const std::uint8_t* stream, std::size_t size) {
    std::vector<std::vector<std::uint8_t>> blocks;
    for (std::size_t offset = 0; offset < size; offset += AdtsLength(stream + offset)) blocks.emplace_back(stream + offset + 7, stream + offset + AdtsLength(stream + offset));
    return blocks;
}

void TestClearedRawAacReplay(const std::uint8_t* stream, std::size_t size, std::uint32_t samplingIndex, bool highEfficiency) {
    AudiodecParamM4aac param{sizeof(param), 1, 2, samplingIndex, 2, highEfficiency ? 1u : 0u};
    AudiodecM4aacInfo info{sizeof(info), 0, 0, 0, 0};
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 3);
    Require(handle > 0);
    Streams streams;
    const auto blocks = AdtsBlocks(stream, size);
    const auto play = [&] {
        std::vector<std::uint8_t> pcm;
        for (const auto& block : blocks) {
            Require(Decode(handle, ctrl, streams, block.data(), block.size()) == 0);
            Require(streams.au.ui_au_size == block.size() && streams.pcm.ui_pcm_size == (highEfficiency ? 8192u : 4096u));
            pcm.insert(pcm.end(), streams.output.begin(), streams.output.begin() + streams.pcm.ui_pcm_size);
        }
        return pcm;
    };
    const auto first = play();
    Require(sceAudiodecClearContext(handle) == 0);
    Require(play() == first);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}

std::vector<std::uint8_t> JoinedBlocks(const std::vector<std::uint8_t>& first, const std::vector<std::uint8_t>& second) {
    std::size_t bits = first.size() * 8;
    while ((first[(bits - 1) / 8] >> (7 - (bits - 1) % 8) & 1) == 0) --bits;
    bits -= 3;
    BitWriter writer;
    for (std::size_t bit = 0; bit < bits; ++bit) writer.Put(first[bit / 8] >> (7 - bit % 8) & 1, 1);
    for (const std::uint8_t byte : second) writer.Put(byte, 8);
    return writer.bytes;
}

struct AacDecoder {
    AudiodecParamM4aac param;
    AudiodecM4aacInfo info{sizeof(info), 0, 0, 0, 0};
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    std::int32_t handle;
    Streams streams;

    AacDecoder(std::uint32_t samplingIndex, std::uint32_t maxChannels, bool highEfficiency)
        : param{sizeof(param), 1, 1, samplingIndex, maxChannels, highEfficiency ? 1u : 0u}, handle(sceAudiodecCreateDecoder(&ctrl, 3)) {
        Require(handle > 0);
        streams.output.resize(65536);
    }
    AacDecoder(const AacDecoder&) = delete;
    AacDecoder& operator=(const AacDecoder&) = delete;
    ~AacDecoder() { Require(sceAudiodecDeleteDecoder(handle) == 0); }

    std::vector<std::int16_t> Pcm(const std::vector<std::uint8_t>& frame) {
        Require(Decode(handle, ctrl, streams, frame.data(), frame.size(), 65536) == 0);
        Require(info.i_result == 0 && streams.au.ui_au_size == frame.size());
        std::vector<std::int16_t> pcm(streams.pcm.ui_pcm_size / 2);
        std::memcpy(pcm.data(), streams.output.data(), streams.pcm.ui_pcm_size);
        return pcm;
    }

    void Refuses(const std::vector<std::uint8_t>& frame) {
        Require(Decode(handle, ctrl, streams, frame.data(), frame.size(), 65536) == errorApiFail);
        Require(info.i_result == -4 && streams.au.ui_au_size == 0 && streams.pcm.ui_pcm_size == 0);
    }
};

void RequireSameOutput(AacDecoder& actual, const std::vector<std::uint8_t>& frame, AacDecoder& expected, const std::vector<std::uint8_t>& reference) {
    const std::vector<std::int16_t> pcm = actual.Pcm(frame);
    const std::vector<std::int16_t> wanted = expected.Pcm(reference);
    std::fprintf(stderr, "program config element: %u channels at %u Hz, HE-AAC %u, %zu samples; channel configuration: %u channels at %u Hz, HE-AAC %u, %zu samples; same PCM %d\n",
                 actual.info.ui_number_of_channels, actual.info.ui_sampling_freq, actual.info.ui_heaac, pcm.size(),
                 expected.info.ui_number_of_channels, expected.info.ui_sampling_freq, expected.info.ui_heaac, wanted.size(), pcm == wanted);
    Require(actual.info.ui_number_of_channels == expected.info.ui_number_of_channels && actual.info.ui_sampling_freq == expected.info.ui_sampling_freq);
    Require(actual.info.ui_heaac == expected.info.ui_heaac && !pcm.empty() && pcm == wanted);
}

void TestProgramConfigMatchesChannelConfiguration(const std::uint8_t* stream, std::size_t streamSize, std::uint32_t channelConfiguration, const ProgramElements& elements, bool highEfficiency, bool everyFrame, bool withOptionalFields) {
    const std::uint32_t samplingIndex = stream[2] >> 2 & 15u;
    const std::uint32_t maxChannels = channelConfiguration > 2 ? 6 : channelConfiguration;
    AacDecoder actual(samplingIndex, maxChannels, highEfficiency);
    AacDecoder expected(samplingIndex, maxChannels, highEfficiency);
    const std::vector<std::uint8_t> program = ProgramConfigElement(elements, samplingIndex, withOptionalFields);
    for (int pass = 0; pass < 2; ++pass) {
        bool first = pass == 0;
        for (const auto& block : AdtsBlocks(stream, streamSize)) {
            RequireSameOutput(actual, AdtsFrame(stream, 0, first || everyFrame ? program : std::vector<std::uint8_t>{}, block), expected, AdtsFrame(stream, channelConfiguration, {}, block));
            first = false;
        }
        Require(sceAudiodecClearContext(actual.handle) == 0 && sceAudiodecClearContext(expected.handle) == 0);
    }
}

void TestProgramConfigSurround() {
    const std::vector<std::uint8_t> block(AAC_RAW_51, AAC_RAW_51 + sizeof(AAC_RAW_51));
    for (const bool withOptionalFields : {false, true}) {
        AacDecoder actual(3, 6, false);
        AacDecoder expected(3, 6, false);
        const std::vector<std::uint8_t> program = ProgramConfigElement({{0, pairElement}, {}, {pairElement | 1}, {0}}, 3, withOptionalFields);
        RequireSameOutput(actual, AdtsFrame(AAC_ADTS, 0, program, block), expected, AdtsFrame(AAC_ADTS, 6, {}, block));
        RequireSameOutput(actual, AdtsFrame(AAC_ADTS, 0, {}, block), expected, AdtsFrame(AAC_ADTS, 6, {}, block));
        Require(actual.info.ui_number_of_channels == 6 && actual.info.ui_heaac == 0);
    }
}

void TestProgramConfigThreeChannels(bool highEfficiency) {
    AacDecoder actual(6, 2, highEfficiency);
    AacDecoder expected(6, 2, highEfficiency);
    const std::vector<std::uint8_t> program = ProgramConfigElement({{0, pairElement}, {}, {}, {}}, 6);
    const auto mono = AdtsBlocks(HEAAC_V2_MONO, sizeof(HEAAC_V2_MONO));
    const auto stereo = AdtsBlocks(HEAAC_STEREO, sizeof(HEAAC_STEREO));
    for (std::size_t frame = 0; frame < std::min(mono.size(), stereo.size()); ++frame) {
        const std::vector<std::uint8_t> block = JoinedBlocks(mono[frame], stereo[frame]);
        RequireSameOutput(actual, AdtsFrame(HEAAC_STEREO, 0, program, block), expected, AdtsFrame(HEAAC_STEREO, 3, {}, block));
        Require(actual.info.ui_number_of_channels == 3 && actual.info.ui_sampling_freq == (highEfficiency ? 48000u : 24000u));
        Require(actual.streams.pcm.ui_pcm_size == (highEfficiency ? 2048u : 1024u) * 3 * 2 && actual.info.ui_heaac == (highEfficiency ? 1u : 0u));
    }
}

void TestProgramConfigChanges() {
    const auto mono = AdtsBlocks(HEAAC_V2_MONO, sizeof(HEAAC_V2_MONO));
    const auto stereo = AdtsBlocks(HEAAC_STEREO, sizeof(HEAAC_STEREO));
    const std::vector<std::uint8_t> monoProgram = ProgramConfigElement({{0}, {}, {}, {}}, 6);
    const std::vector<std::uint8_t> stereoProgram = ProgramConfigElement({{pairElement}, {}, {}, {}}, 6);
    AacDecoder decoder(6, 2, true);
    decoder.Refuses(AdtsFrame(HEAAC_STEREO, 0, {}, stereo[0]));
    decoder.Pcm(AdtsFrame(HEAAC_STEREO, 0, stereoProgram, stereo[0]));
    Require(decoder.info.ui_number_of_channels == 2);
    decoder.Pcm(AdtsFrame(HEAAC_STEREO, 0, monoProgram, mono[0]));
    Require(decoder.info.ui_number_of_channels == 1 && decoder.info.ui_sampling_freq == 48000);
    decoder.Refuses(AdtsFrame(HEAAC_STEREO, 0, stereoProgram, mono[0]));
    decoder.Pcm(AdtsFrame(HEAAC_STEREO, 0, {}, stereo[0]));
    Require(decoder.info.ui_number_of_channels == 2);
    decoder.Pcm(AdtsFrame(HEAAC_STEREO, 1, {}, mono[0]));
    Require(decoder.info.ui_number_of_channels == 1);
    decoder.Refuses(AdtsFrame(HEAAC_STEREO, 0, {}, mono[0]));
}

void TestMalformedProgramConfig() {
    const auto blocks = AdtsBlocks(AAC_ADTS, sizeof(AAC_ADTS));
    const ProgramElements stereo{{pairElement}, {}, {}, {}};
    AacDecoder decoder(3, 2, false);
    for (const bool withOptionalFields : {false, true}) {
        const std::vector<std::uint8_t> program = ProgramConfigElement(stereo, 3, withOptionalFields);
        for (std::size_t size = 1; size <= program.size(); ++size) decoder.Refuses(AdtsFrame(AAC_ADTS, 0, {program.begin(), program.begin() + static_cast<std::ptrdiff_t>(size)}, {}));
    }
    decoder.Refuses(AdtsFrame(AAC_ADTS, 0, ProgramConfigElement({}, 3), blocks[0]));
    decoder.Refuses(AdtsFrame(AAC_ADTS, 0, std::vector<std::uint8_t>(64, 0xBF), {}));
    std::vector<std::uint8_t> longComment = ProgramConfigElement(stereo, 3);
    longComment.back() = 0xFF;
    decoder.Refuses(AdtsFrame(AAC_ADTS, 0, longComment, std::vector<std::uint8_t>(254)));
    const std::vector<std::uint8_t> program = ProgramConfigElement(stereo, 3);
    AacDecoder expected(3, 2, false);
    RequireSameOutput(decoder, AdtsFrame(AAC_ADTS, 0, program, blocks[0]), expected, AdtsFrame(AAC_ADTS, 2, {}, blocks[0]));
    decoder.Refuses(AdtsFrame(AAC_ADTS, 0, {program.begin(), program.begin() + 4}, {}));
    RequireSameOutput(decoder, AdtsFrame(AAC_ADTS, 0, program, blocks[1]), expected, AdtsFrame(AAC_ADTS, 2, {}, blocks[1]));
    RequireSameOutput(decoder, AdtsFrame(AAC_ADTS, 0, {}, blocks[2]), expected, AdtsFrame(AAC_ADTS, 2, {}, blocks[2]));
}

void TestSeveralProgramConfigs() {
    const auto mono = AdtsBlocks(HEAAC_V2_MONO, sizeof(HEAAC_V2_MONO));
    std::vector<std::uint8_t> programs = ProgramConfigElement({{0}, {}, {}, {}}, 6, true);
    const std::vector<std::uint8_t> second = ProgramConfigElement({{pairElement}, {}, {}, {}}, 6);
    programs.insert(programs.end(), second.begin(), second.end());
    AacDecoder actual(6, 1, true);
    AacDecoder expected(6, 1, true);
    for (const auto& block : mono) RequireSameOutput(actual, AdtsFrame(HEAAC_V2_MONO, 0, programs, block), expected, AdtsFrame(HEAAC_V2_MONO, 1, {}, block));
}

void TestLayoutChangeInsideFrame(bool monoFirst, bool highEfficiency) {
    const std::vector<std::uint8_t> monoProgram = ProgramConfigElement({{0}, {}, {}, {}}, 6);
    const std::vector<std::uint8_t> stereoProgram = ProgramConfigElement({{pairElement}, {}, {}, {}}, 6);
    const std::vector<std::uint8_t> mono = AdtsBlocks(HEAAC_V2_MONO, sizeof(HEAAC_V2_MONO))[0];
    const std::vector<std::uint8_t> stereo = AdtsBlocks(HEAAC_STEREO, sizeof(HEAAC_STEREO))[0];
    const std::vector<std::uint8_t>& firstProgram = monoFirst ? monoProgram : stereoProgram;
    const std::vector<std::uint8_t>& secondProgram = monoFirst ? stereoProgram : monoProgram;
    const std::vector<std::uint8_t>& first = monoFirst ? mono : stereo;
    const std::vector<std::uint8_t>& second = monoFirst ? stereo : mono;
    const std::uint32_t firstChannels = monoFirst ? 1 : 2;
    const std::uint32_t samples = highEfficiency ? 2048 : 1024;
    std::vector<std::uint8_t> payload = first;
    payload.insert(payload.end(), secondProgram.begin(), secondProgram.end());
    payload.insert(payload.end(), second.begin(), second.end());
    std::vector<std::uint8_t> twoBlocks = AdtsFrame(HEAAC_STEREO, 0, firstProgram, payload);
    twoBlocks[6] = static_cast<std::uint8_t>((twoBlocks[6] & 0xFC) | 1);
    AacDecoder decoder(6, 2, highEfficiency);
    decoder.Pcm(AdtsFrame(HEAAC_STEREO, 0, firstProgram, first));
    Require(decoder.Pcm(twoBlocks).size() == samples * 3);
    Require(decoder.Pcm(AdtsFrame(HEAAC_STEREO, 0, {}, second)).size() == samples * (3 - firstChannels));
    for (int frame = 0; frame < 2; ++frame) {
        Require(decoder.Pcm(AdtsFrame(HEAAC_STEREO, 0, firstProgram, first)).size() == samples * firstChannels);
        Require(decoder.info.ui_number_of_channels == firstChannels);
    }
    decoder.Pcm(twoBlocks);
    Require(sceAudiodecClearContext(decoder.handle) == 0);
    AacDecoder expected(6, 2, highEfficiency);
    const std::vector<std::int16_t> cleared = decoder.Pcm(AdtsFrame(HEAAC_STEREO, 0, {}, second));
    const std::vector<std::int16_t> wanted = expected.Pcm(AdtsFrame(HEAAC_STEREO, monoFirst ? 2 : 1, {}, second));
    Require(decoder.info.ui_number_of_channels == expected.info.ui_number_of_channels && decoder.info.ui_sampling_freq == expected.info.ui_sampling_freq);
    Require(decoder.info.ui_heaac == expected.info.ui_heaac && cleared.size() == wanted.size() && (highEfficiency || cleared == wanted));
    Require(decoder.Pcm(AdtsFrame(HEAAC_STEREO, 0, firstProgram, first)).size() == samples * firstChannels);
}

void TestProgramConfigAfterDataElements() {
    const auto mono = AdtsBlocks(HEAAC_V2_MONO, sizeof(HEAAC_V2_MONO));
    std::vector<std::uint8_t> second = mono[1];
    second[0] |= 1 << 1;
    const std::vector<std::uint8_t> block = JoinedBlocks(mono[0], second);
    const ProgramElements ordered{{0, 1}, {}, {}, {}};
    const ProgramElements swapped{{1, 0}, {}, {}, {}};
    for (const bool withStream : {false, true}) {
        BitWriter prefix;
        if (withStream) {
            prefix.Put(4, 3);
            prefix.Put(0, 4);
            prefix.Put(1, 1);
            prefix.Put(3, 8);
            prefix.bits = prefix.bytes.size() * 8;
            prefix.Put(0xA1B2C3, 24);
        }
        prefix.Put(6, 3);
        prefix.Put(15, 4);
        prefix.Put(1, 8);
        for (int byte = 0; byte < 15; ++byte) prefix.Put(0, 8);
        AacDecoder actual(6, 2, true);
        AacDecoder expected(6, 2, true);
        const auto same = [&](const std::vector<std::uint8_t>& program, const std::vector<std::uint8_t>& reference) {
            RequireSameOutput(actual, AdtsFrame(HEAAC_STEREO, 0, program, block), expected, AdtsFrame(HEAAC_STEREO, 0, reference, block));
        };
        const std::vector<std::uint8_t> orderedProgram = ProgramConfigElement(ordered, 6);
        const std::vector<std::uint8_t> swappedProgram = ProgramConfigElement(swapped, 6);
        same(orderedProgram, orderedProgram);
        same(ProgramConfigElement(swapped, 6, true, prefix), swappedProgram);
        same(orderedProgram, orderedProgram);
        same(ProgramConfigElement(ordered, 6, false, prefix), {});
        AacDecoder first(6, 2, true);
        first.Pcm(AdtsFrame(HEAAC_STEREO, 0, orderedProgram, block));
        const std::vector<std::int16_t> left = first.Pcm(AdtsFrame(HEAAC_STEREO, 0, ProgramConfigElement(ordered, 6, false, prefix), block));
        AacDecoder other(6, 2, true);
        other.Pcm(AdtsFrame(HEAAC_STEREO, 0, swappedProgram, block));
        const std::vector<std::int16_t> right = other.Pcm(AdtsFrame(HEAAC_STEREO, 0, ProgramConfigElement(swapped, 6, false, prefix), block));
        Require(left != right && left.size() == right.size());
        for (std::size_t sample = 0; sample < left.size(); sample += 2) Require(left[sample] == right[sample + 1] && left[sample + 1] == right[sample]);
    }
}

void TestProgramConfigElementTag() {
    AacDecoder actual(6, 1, true);
    AacDecoder expected(6, 1, true);
    for (const auto& block : AdtsBlocks(HEAAC_V2_MONO, sizeof(HEAAC_V2_MONO))) {
        std::vector<std::uint8_t> tagged = block;
        tagged[0] |= 3 << 1;
        RequireSameOutput(actual, AdtsFrame(HEAAC_V2_MONO, 0, ProgramConfigElement({{3}, {}, {}, {}}, 6), tagged), expected, AdtsFrame(HEAAC_V2_MONO, 1, {}, block));
    }
}

void TestProgramConfigFrameOfBlocks(bool withCrc) {
    const std::vector<std::uint8_t> program = ProgramConfigElement({{pairElement}, {}, {}, {}}, 3);
    const std::vector<std::uint8_t> merged = AdtsFrameOfBlocks(2, withCrc);
    std::vector<std::uint8_t> payload(merged.begin() + (withCrc ? 11 : 7), merged.end());
    payload.insert(payload.begin(), program.begin(), program.end());
    std::vector<std::uint8_t> prefix;
    if (withCrc) {
        const std::size_t position = (merged[7] << 8 | merged[8]) + program.size();
        prefix = {static_cast<std::uint8_t>(position >> 8), static_cast<std::uint8_t>(position), 0xA5, 0x5A};
    }
    AacDecoder actual(3, 2, false);
    AacDecoder expected(3, 2, false);
    RequireSameOutput(actual, AdtsFrame(merged.data(), 0, prefix, payload), expected, merged);
}

void TestProgramConfig() {
    for (const bool everyFrame : {true, false}) {
        for (const bool withOptionalFields : {false, true}) {
            for (const bool highEfficiency : {false, true}) {
                TestProgramConfigMatchesChannelConfiguration(HEAAC_V2_MONO, sizeof(HEAAC_V2_MONO), 1, {{0}, {}, {}, {}}, highEfficiency, everyFrame, withOptionalFields);
                TestProgramConfigMatchesChannelConfiguration(HEAAC_STEREO, sizeof(HEAAC_STEREO), 2, {{pairElement}, {}, {}, {}}, highEfficiency, everyFrame, withOptionalFields);
                TestProgramConfigMatchesChannelConfiguration(AAC_ADTS, sizeof(AAC_ADTS), 2, {{pairElement}, {}, {}, {}}, highEfficiency, everyFrame, withOptionalFields);
            }
        }
    }
    TestProgramConfigSurround();
    for (const bool highEfficiency : {false, true}) TestProgramConfigThreeChannels(highEfficiency);
    TestProgramConfigChanges();
    TestSeveralProgramConfigs();
    TestProgramConfigElementTag();
    TestProgramConfigAfterDataElements();
    for (const bool monoFirst : {false, true}) {
        for (const bool highEfficiency : {false, true}) TestLayoutChangeInsideFrame(monoFirst, highEfficiency);
    }
    for (const bool withCrc : {false, true}) TestProgramConfigFrameOfBlocks(withCrc);
    TestMalformedProgramConfig();
}

void TestMp3() {
    AudiodecParamMp3 param{sizeof(param), 1};
    AudiodecMp3Info info{};
    info.ui_size = sizeof(info);
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 2);
    Require(handle > 0);
    Streams streams;
    std::size_t offset = 0;
    int frames = 0;
    float peak = 0;
    while (offset < sizeof(MP3_MONO)) {
        Require(Decode(handle, ctrl, streams, MP3_MONO + offset, sizeof(MP3_MONO) - offset) == 0);
        Require(streams.au.ui_au_size == 144 * 32000 / 48000 + (MP3_MONO[offset + 2] >> 1 & 1));
        Require(streams.pcm.ui_pcm_size == 1152 * 2);
        Require(info.ui_header >> 21 == 0x7FF && info.uc_mode == 3 && info.i_result == 0);
        for (std::size_t i = 0; i < 1152; ++i) peak = std::fmax(peak, std::fabs(reinterpret_cast<const std::int16_t*>(streams.output.data())[i] / 32768.0f));
        offset += streams.au.ui_au_size;
        ++frames;
    }
    Require(offset == sizeof(MP3_MONO) && frames == 6 && peak > 0.1f && peak < 0.15f);
    Require(Decode(handle, ctrl, streams, MP3_MONO, 10) == errorApiFail);
    Require(Decode(handle, ctrl, streams, MP3_MONO + 1, 100) == errorApiFail);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}

void TestAt9() {
    AudiodecParamAt9 param{sizeof(param), 1, {0xFE, 0x72, 0x1F, 0xF0}};
    AudiodecAt9Info info{};
    info.ui_size = sizeof(info);
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 1);
    Require(handle > 0);
    Require(info.ui_channel == 2 && info.ui_sampling_rate == 48000 && info.ui_frame_samples == 256);
    Require(info.ui_super_frame_size == 1024 && info.ui_frames_in_super_frame == 4 && info.ui_bitrate == 384000);
    Streams streams;
    const std::vector<std::uint8_t> silence(1024);
    Require(Decode(handle, ctrl, streams, silence.data(), 1023) == errorApiFail);
    Require(Decode(handle, ctrl, streams, silence.data(), silence.size(), 4095) == errorInvalidPcmSize);
    Require(Decode(handle, ctrl, streams, silence.data(), silence.size()) == errorApiFail);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
    for (const std::int32_t wordSize : {0, 3, -1}) {
        param.i_bw_pcm = wordSize;
        Require(sceAudiodecCreateDecoder(&ctrl, 1) == errorInvalidWordLength);
    }
    param.i_bw_pcm = 2;
    const std::int32_t floatHandle = sceAudiodecCreateDecoder(&ctrl, 1);
    Require(floatHandle > 0 && sceAudiodecDeleteDecoder(floatHandle) == 0);
    param.i_bw_pcm = 1;
    param.ui_config_data[0] = 0xFD;
    Require(sceAudiodecCreateDecoder(&ctrl, 1) == errorInvalidAt9Config);
    for (const std::int32_t wordSize : {0, 3, -1}) {
        param.i_bw_pcm = wordSize;
        Require(sceAudiodecCreateDecoder(&ctrl, 1) == errorInvalidAt9Config);
    }
}

void TestDecodeCheckOrder() {
    AudiodecParamMp3 param{sizeof(param), 1};
    AudiodecMp3Info info{};
    info.ui_size = sizeof(info);
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 2);
    Require(handle > 0);
    Streams streams;
    Require(Decode(0, ctrl, streams, MP3_MONO, 0) == errorInvalidAuSize);
    Require(Decode(handle + 1, ctrl, streams, MP3_MONO, sizeof(MP3_MONO), 0) == errorInvalidPcmSize);
    Require(Decode(handle, ctrl, streams, MP3_MONO, UINT32_MAX) == errorInvalidAuSize);
    Require(Decode(handle, ctrl, streams, MP3_MONO, sizeof(MP3_MONO), UINT32_MAX) == errorInvalidPcmSize);
    streams.au.ui_size = 16;
    Require(Decode(handle, ctrl, streams, MP3_MONO, 0) == errorInvalidAuSize);
    Require(Decode(handle, ctrl, streams, MP3_MONO, sizeof(MP3_MONO)) == errorInvalidAuInfoSize);
    streams.au.ui_size = sizeof(AudiodecAuInfo);
    AudiodecAuInfo noAddress{sizeof(AudiodecAuInfo), nullptr, sizeof(MP3_MONO)};
    AudiodecCtrl noPcmItem{&param, &info, &noAddress, nullptr};
    Require(sceAudiodecDecode(handle, &noPcmItem) == errorInvalidAuPointer);
    info.ui_size = 16;
    Require(Decode(handle + 1, ctrl, streams, MP3_MONO, sizeof(MP3_MONO)) == errorInvalidHandle);
    Require(Decode(handle, ctrl, streams, MP3_MONO, sizeof(MP3_MONO)) == errorInvalidBsiInfoSize);
    info.ui_size = sizeof(info);
    param.ui_size = 12;
    param.i_bw_pcm = 0;
    Require(Decode(handle, ctrl, streams, MP3_MONO, sizeof(MP3_MONO)) == 0);
    Require(streams.pcm.ui_pcm_size == 1152 * 2);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}

template <typename Param, typename Info>
void TestOversizedPcmCapacity(std::uint32_t type, Param& param, Info& info,
                              const std::uint8_t* data, std::size_t size, std::uint32_t consumed, std::uint32_t produced) {
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, type);
    Require(handle > 0);
    Streams streams;
    streams.output.assign(65536, 0xA5);
    errno = 71;
    Require(Decode(handle, ctrl, streams, data, size, INT32_MAX - 1) == 0);
    Require(errno == 71 && streams.au.ui_au_size == consumed && streams.pcm.ui_pcm_size == produced);
    Require(std::all_of(streams.output.begin() + produced, streams.output.end(), [](std::uint8_t value) { return value == 0xA5; }));
    Require(sceAudiodecClearContext(handle) == 0);
    Require(Decode(handle, ctrl, streams, data, size, produced - 1) == errorInvalidPcmSize);
    Require(streams.au.ui_au_size == size && streams.pcm.ui_pcm_size == produced - 1);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
}

template <typename Param, typename Info>
void TestRetryAfterSmallPcm(std::uint32_t type, Param& param, Info& info, const std::uint8_t* data, std::size_t size, std::uint32_t frameBytes, bool partialRetry) {
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t reference = sceAudiodecCreateDecoder(&ctrl, type);
    const std::int32_t retried = sceAudiodecCreateDecoder(&ctrl, type);
    Require(reference > 0 && retried > 0);
    Streams streams;
    Require(Decode(reference, ctrl, streams, data, size) == 0);
    const std::uint32_t first = streams.au.ui_au_size;
    Require(first > 0 && first < size);
    Require(Decode(reference, ctrl, streams, data + first, size - first) == 0 && streams.pcm.ui_pcm_size == frameBytes);
    const std::uint32_t second = streams.au.ui_au_size;
    const std::vector<std::uint8_t> expected(streams.output.begin(), streams.output.begin() + frameBytes);
    Require(Decode(retried, ctrl, streams, data, size) == 0 && streams.au.ui_au_size == first);
    Require(Decode(retried, ctrl, streams, data + first, size - first, frameBytes - 1) == errorInvalidPcmSize);
    Require(streams.au.ui_au_size == size - first && streams.pcm.ui_pcm_size == frameBytes - 1);
    if (partialRetry) {
        Require(second > 7);
        Require(Decode(retried, ctrl, streams, data + first, 1) == errorApiFail);
        Require(streams.au.ui_au_size == 0 && streams.pcm.ui_pcm_size == 0);
        Require(Decode(retried, ctrl, streams, data + first, second - 1) == errorApiFail);
        Require(streams.au.ui_au_size == 0 && streams.pcm.ui_pcm_size == 0);
    }
    std::fill(streams.output.begin(), streams.output.end(), 0);
    Require(Decode(retried, ctrl, streams, data + first, size - first) == 0);
    Require(streams.au.ui_au_size == second && streams.pcm.ui_pcm_size == frameBytes);
    Require(std::equal(expected.begin(), expected.end(), streams.output.begin()));
    Require(sceAudiodecDeleteDecoder(reference) == 0 && sceAudiodecDeleteDecoder(retried) == 0);
}

void TestRetriesAfterSmallPcm() {
    AudiodecParamMp3 mp3{sizeof(mp3), 1};
    AudiodecMp3Info mp3Info{};
    mp3Info.ui_size = sizeof(mp3Info);
    AudiodecParamM4aac aacAdts{sizeof(aacAdts), 1, 1, 3, 2, 0};
    AudiodecM4aacInfo adtsInfo{sizeof(adtsInfo), 0, 0, 0, 0};
    for (bool partialRetry : {false, true}) {
        TestRetryAfterSmallPcm(2, mp3, mp3Info, MP3_MONO, sizeof(MP3_MONO), 1152 * 2, partialRetry);
        TestRetryAfterSmallPcm(3, aacAdts, adtsInfo, AAC_ADTS, sizeof(AAC_ADTS), 1024 * 2 * 2, partialRetry);
    }
}

void TestUnwritablePcmDestination() {
    AudiodecParamM4aac param{sizeof(param), 1, 1, 3, 2, 0};
    AudiodecM4aacInfo info{sizeof(info), 0, 0, 0, 0};
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::int32_t reference = sceAudiodecCreateDecoder(&ctrl, 3);
    Require(reference > 0);
    Streams streams;
    Require(Decode(reference, ctrl, streams, AAC_ADTS, sizeof(AAC_ADTS)) == 0);
    const std::uint32_t referenceBytes = streams.pcm.ui_pcm_size;
    Require(referenceBytes == 1024 * 2 * 2);
    const std::vector<std::uint8_t> expected(streams.output.begin(), streams.output.begin() + referenceBytes);
    Require(sceAudiodecDeleteDecoder(reference) == 0);

    const std::int32_t retried = sceAudiodecCreateDecoder(&ctrl, 3);
    Require(retried > 0);
    std::vector<std::uint8_t> recovered(16384, 0xA5);
    streams.au.p_au_addr = const_cast<std::uint8_t*>(AAC_ADTS);
    streams.au.ui_au_size = static_cast<std::uint32_t>(sizeof(AAC_ADTS));
    streams.pcm.p_pcm_addr = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    streams.pcm.ui_pcm_size = static_cast<std::uint32_t>(recovered.size());
    ctrl.pAuInfo = &streams.au;
    ctrl.pPcmItem = &streams.pcm;
    Require(sceAudiodecDecode(retried, &ctrl) == errorInvalidPcmPointer);
    Require(streams.au.ui_au_size == sizeof(AAC_ADTS));
    streams.pcm.p_pcm_addr = recovered.data();
    Require(sceAudiodecDecode(retried, &ctrl) == 0);
    Require(streams.pcm.ui_pcm_size == referenceBytes);
    Require(std::memcmp(recovered.data(), expected.data(), referenceBytes) == 0);
    Require(sceAudiodecDeleteDecoder(retried) == 0);
}

void TestUnwritableMpeg2PcmDestination() {
    AudiodecParamMp3 param{sizeof(param), 1};
    AudiodecMp3Info info{};
    info.ui_size = sizeof(info);
    AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
    const std::uint32_t firstBytes = 72 * 32000 / 22050 + (MPEG2_MONO[2] >> 1 & 1);
    const std::uint32_t secondBytes = 72 * 32000 / 22050 + (MPEG2_MONO[firstBytes + 2] >> 1 & 1);
    const std::uint32_t auBytes = firstBytes + secondBytes;
    const std::int32_t reference = sceAudiodecCreateDecoder(&ctrl, 2);
    Require(reference > 0);
    Streams streams;
    Require(Decode(reference, ctrl, streams, MPEG2_MONO, firstBytes) == 0);
    const std::uint32_t referenceBytes = streams.pcm.ui_pcm_size;
    Require(referenceBytes == 576 * 2);
    const std::vector<std::uint8_t> expected(streams.output.begin(), streams.output.begin() + referenceBytes);
    Require(sceAudiodecDeleteDecoder(reference) == 0);

    const std::int32_t retried = sceAudiodecCreateDecoder(&ctrl, 2);
    Require(retried > 0);
    std::vector<std::uint8_t> recovered(16384, 0xA5);
    streams.au.p_au_addr = const_cast<std::uint8_t*>(MPEG2_MONO);
    streams.au.ui_au_size = auBytes;
    streams.pcm.p_pcm_addr = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    streams.pcm.ui_pcm_size = 2000;
    ctrl.pAuInfo = &streams.au;
    ctrl.pPcmItem = &streams.pcm;
    Require(sceAudiodecDecode(retried, &ctrl) == errorInvalidPcmPointer);
    Require(streams.au.ui_au_size == auBytes);
    streams.pcm.p_pcm_addr = recovered.data();
    streams.pcm.ui_pcm_size = 2000;
    Require(sceAudiodecDecode(retried, &ctrl) == 0);
    Require(streams.au.ui_au_size == firstBytes);
    Require(streams.pcm.ui_pcm_size == referenceBytes);
    Require(std::memcmp(recovered.data(), expected.data(), referenceBytes) == 0);
    Require(sceAudiodecDeleteDecoder(retried) == 0);

    const std::int32_t tooSmall = sceAudiodecCreateDecoder(&ctrl, 2);
    Require(tooSmall > 0);
    std::fill(recovered.begin(), recovered.end(), 0xA5);
    streams.au.p_au_addr = const_cast<std::uint8_t*>(MPEG2_MONO);
    streams.au.ui_au_size = auBytes;
    streams.pcm.p_pcm_addr = recovered.data();
    streams.pcm.ui_pcm_size = firstBytes - 1;
    Require(sceAudiodecDecode(tooSmall, &ctrl) == errorInvalidPcmSize);
    streams.pcm.ui_pcm_size = 2000;
    Require(sceAudiodecDecode(tooSmall, &ctrl) == 0);
    Require(streams.au.ui_au_size == firstBytes);
    Require(streams.pcm.ui_pcm_size == referenceBytes);
    Require(std::memcmp(recovered.data(), expected.data(), referenceBytes) == 0);
    Require(sceAudiodecDeleteDecoder(tooSmall) == 0);
}

void TestLargePcmCapacity() {
    AudiodecParamMp3 mp3{sizeof(mp3), 1};
    AudiodecMp3Info mp3Info{};
    mp3Info.ui_size = sizeof(mp3Info);
    const std::size_t mp3FrameSize = 144 * 32000 / 48000 + (MP3_MONO[2] >> 1 & 1);
    TestOversizedPcmCapacity(2, mp3, mp3Info, MP3_MONO, sizeof(MP3_MONO), mp3FrameSize, 1152 * 2);
    TestOversizedPcmCapacity(2, mp3, mp3Info, MP3_STEREO, sizeof(MP3_STEREO), sizeof(MP3_STEREO), 1152 * 2 * 2);

    AudiodecParamM4aac aacAdts{sizeof(aacAdts), 1, 1, 3, 2, 0};
    AudiodecM4aacInfo adtsInfo{sizeof(adtsInfo), 0, 0, 0, 0};
    const std::size_t adtsSize = AdtsLength(AAC_ADTS);
    TestOversizedPcmCapacity(3, aacAdts, adtsInfo, AAC_ADTS, adtsSize, adtsSize, 1024 * 2 * 2);

    AudiodecParamM4aac aacRaw{sizeof(aacRaw), 1, 2, 3, 6, 0};
    AudiodecM4aacInfo rawInfo{sizeof(rawInfo), 0, 0, 0, 0};
    TestOversizedPcmCapacity(3, aacRaw, rawInfo, AAC_RAW_51, sizeof(AAC_RAW_51), sizeof(AAC_RAW_51), 1024 * 6 * 2);

    AudiodecParamM4aac aacFloat{sizeof(aacFloat), 2, 2, 3, 8, 0};
    AudiodecM4aacInfo floatInfo{sizeof(floatInfo), 0, 0, 0, 0};
    TestOversizedPcmCapacity(3, aacFloat, floatInfo, AAC_RAW_51, sizeof(AAC_RAW_51), sizeof(AAC_RAW_51), 1024 * 6 * 4);

    AudiodecParamM4aac aacHe{sizeof(aacHe), 1, 1, 6, 2, 1};
    AudiodecM4aacInfo heInfo{sizeof(heInfo), 0, 0, 0, 0};
    const std::size_t heSize = AdtsLength(HEAAC_STEREO);
    TestOversizedPcmCapacity(3, aacHe, heInfo, HEAAC_STEREO, heSize, heSize, 2048 * 2 * 2);

    AudiodecParamAt9 at9{sizeof(at9), 1, {0xFE, 0x72, 0x1F, 0xF0}};
    AudiodecAt9Info at9Info{};
    at9Info.ui_size = sizeof(at9Info);
    AudiodecCtrl at9Ctrl{&at9, &at9Info, nullptr, nullptr};
    const std::int32_t at9Handle = sceAudiodecCreateDecoder(&at9Ctrl, 1);
    Require(at9Handle > 0);
    const std::vector<std::uint8_t> silence(1024);
    Streams streams;
    Require(Decode(at9Handle, at9Ctrl, streams, silence.data(), silence.size(), 4095) == errorInvalidPcmSize);
    Require(Decode(at9Handle, at9Ctrl, streams, silence.data(), silence.size(), INT32_MAX - 1) == errorApiFail);
    Require(sceAudiodecDeleteDecoder(at9Handle) == 0);
}

class GuardedPage {
    std::uint8_t* base = nullptr;
    std::size_t size = 0;
public:
    GuardedPage() {
#if defined(_WIN32)
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        size = system.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        DWORD previous = 0;
        Require(base != nullptr && VirtualProtect(base + size, size, PAGE_NOACCESS, &previous) != 0);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapping = mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
        base = static_cast<std::uint8_t*>(mapping);
        Require(mprotect(base + size, size, PROT_NONE) == 0);
#endif
    }
    ~GuardedPage() {
#if defined(_WIN32)
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size * 2);
#endif
    }
    std::size_t Size() const { return size; }
    const std::uint8_t* Place(const std::uint8_t* data, std::size_t length) {
        std::uint8_t* start = base + size - length;
        std::memcpy(start, data, length);
        return start;
    }
};

void TestAuEndsAtUnreadablePage() {
    GuardedPage page;
    const std::size_t past = page.Size();
    Streams streams;

    AudiodecParamMp3 mp3{sizeof(mp3), 1};
    AudiodecMp3Info mp3Info{};
    mp3Info.ui_size = sizeof(mp3Info);
    AudiodecCtrl mp3Ctrl{&mp3, &mp3Info, nullptr, nullptr};
    const std::int32_t mp3Handle = sceAudiodecCreateDecoder(&mp3Ctrl, 2);
    Require(mp3Handle > 0);
    const std::size_t mp3Size = 144 * 32000 / 48000 + (MP3_MONO[2] >> 1 & 1);
    const std::uint8_t* mp3Frame = page.Place(MP3_MONO, mp3Size);
    for (const std::size_t declared : {mp3Size + past, std::size_t{INT32_MAX - 1}}) {
        Require(Decode(mp3Handle, mp3Ctrl, streams, mp3Frame, declared) == 0);
        Require(streams.au.ui_au_size == mp3Size && streams.pcm.ui_pcm_size == 1152 * 2);
    }
    Require(sceAudiodecDeleteDecoder(mp3Handle) == 0);

    AudiodecParamM4aac adts{sizeof(adts), 1, 1, 3, 2, 0};
    AudiodecM4aacInfo adtsInfo{sizeof(adtsInfo), 0, 0, 0, 0};
    AudiodecCtrl adtsCtrl{&adts, &adtsInfo, nullptr, nullptr};
    const std::int32_t adtsHandle = sceAudiodecCreateDecoder(&adtsCtrl, 3);
    Require(adtsHandle > 0);
    const std::size_t adtsSize = AdtsLength(AAC_ADTS);
    Require(Decode(adtsHandle, adtsCtrl, streams, page.Place(AAC_ADTS, adtsSize), adtsSize + past) == 0);
    Require(streams.au.ui_au_size == adtsSize && streams.pcm.ui_pcm_size == 1024 * 2 * 2);
    Require(sceAudiodecDeleteDecoder(adtsHandle) == 0);

    AudiodecParamM4aac raw{sizeof(raw), 1, 2, 3, 6, 0};
    AudiodecM4aacInfo rawInfo{sizeof(rawInfo), 0, 0, 0, 0};
    AudiodecCtrl rawCtrl{&raw, &rawInfo, nullptr, nullptr};
    const std::int32_t rawHandle = sceAudiodecCreateDecoder(&rawCtrl, 3);
    Require(rawHandle > 0);
    const std::uint8_t* rawUnit = page.Place(AAC_RAW_51, sizeof(AAC_RAW_51));
    Require(Decode(rawHandle, rawCtrl, streams, rawUnit, sizeof(AAC_RAW_51) + 1) == errorInvalidAuPointer);
    Require(Decode(rawHandle, rawCtrl, streams, rawUnit, sizeof(AAC_RAW_51)) == 0);
    Require(streams.au.ui_au_size == sizeof(AAC_RAW_51) && streams.pcm.ui_pcm_size == 1024 * 6 * 2);
    Require(sceAudiodecDeleteDecoder(rawHandle) == 0);

    AudiodecParamAt9 at9{sizeof(at9), 1, {0xFE, 0x72, 0x1F, 0xF0}};
    AudiodecAt9Info at9Info{};
    at9Info.ui_size = sizeof(at9Info);
    AudiodecCtrl at9Ctrl{&at9, &at9Info, nullptr, nullptr};
    const std::int32_t at9Handle = sceAudiodecCreateDecoder(&at9Ctrl, 1);
    Require(at9Handle > 0);
    const std::vector<std::uint8_t> silence(at9Info.ui_super_frame_size);
    const std::uint8_t* superframe = page.Place(silence.data(), silence.size());
    const std::int32_t exact = Decode(at9Handle, at9Ctrl, streams, superframe, silence.size());
    Require(Decode(at9Handle, at9Ctrl, streams, superframe, silence.size() + past) == exact);
    Require(Decode(at9Handle, at9Ctrl, streams, superframe, silence.size() + past, 4095) == errorInvalidPcmSize);
    Require(sceAudiodecDeleteDecoder(at9Handle) == 0);
}

#if defined(__linux__)
int TestPcmCapacityAddressLimit() {
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_LEAK__) || defined(AUDIODEC_SKIP_ADDRESS_LIMIT)
    return 77;
#else
    const pid_t child = fork();
    if (child < 0) return 1;
    if (child == 0) {
        char statm[64]{};
        const int file = open("/proc/self/statm", O_RDONLY);
        if (file < 0 || read(file, statm, sizeof(statm) - 1) <= 0) _exit(6);
        close(file);
        const rlim_t capacity = std::strtoull(statm, nullptr, 10) * static_cast<rlim_t>(sysconf(_SC_PAGESIZE)) + 256ull * 1024 * 1024;
        const rlimit limit{capacity, capacity};
        if (setrlimit(RLIMIT_AS, &limit) != 0) _exit(1);
        if (sceAudiodecInitLibrary(2) != 0) _exit(2);
        AudiodecParamMp3 param{sizeof(param), 1};
        AudiodecMp3Info info{};
        info.ui_size = sizeof(info);
        AudiodecCtrl ctrl{&param, &info, nullptr, nullptr};
        const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 2);
        if (handle <= 0) _exit(3);
        Streams streams;
        errno = 71;
        const std::size_t frameSize = 144 * 32000 / 48000 + (MP3_MONO[2] >> 1 & 1);
        if (Decode(handle, ctrl, streams, MP3_MONO, sizeof(MP3_MONO), INT32_MAX - 1) != 0 ||
            streams.au.ui_au_size != frameSize || streams.pcm.ui_pcm_size != 1152 * 2 || errno != 71) _exit(4);
        if (sceAudiodecDeleteDecoder(handle) != 0 || sceAudiodecTermLibrary(2) != 0) _exit(5);
        _exit(0);
    }
    int status = 0;
    return waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 1;
#endif
}
#endif

}

int main(int argc, char** argv) {
#if defined(__linux__)
    if (argc == 2 && std::strcmp(argv[1], "--pcm-capacity-rlimit") == 0) return TestPcmCapacityAddressLimit();
#endif
    Require(sceAudiodecInitLibrary(0) == errorInvalidType);
    Require(sceAudiodecInitLibrary(4) == errorInvalidType);
    Require(sceAudiodecTermLibrary(0) == errorInvalidType);
    Require(sceAudiodecTermLibrary(4) == errorInvalidType);
    Require(sceAudiodecDeleteDecoder(0) == errorInvalidHandle);
    Require(sceAudiodecDeleteDecoder(-1) == errorInvalidHandle);
    Require(sceAudiodecClearContext(0) == errorInvalidHandle);
    Require(sceAudiodecClearContext(-1) == errorInvalidHandle);
    Require(sceAudiodecDecode(0, nullptr) == errorInvalidCtrlPointer);
    Require(sceAudiodecDecode(-1, nullptr) == errorInvalidCtrlPointer);

    AudiodecParamMp3 mp3{sizeof(mp3), 1};
    AudiodecMp3Info mp3Info{};
    mp3Info.ui_size = sizeof(mp3Info);
    AudiodecCtrl ctrl{&mp3, &mp3Info, nullptr, nullptr};
    Require(sceAudiodecCreateDecoder(&ctrl, 2) == errorArg);
    for (std::uint32_t type = 1; type <= 3; ++type) Require(sceAudiodecInitLibrary(type) == 0);
    Require(sceAudiodecCreateDecoder(nullptr, 2) == errorInvalidCtrlPointer);
    AudiodecCtrl nullParamCtrl{nullptr, &mp3Info, nullptr, nullptr};
    Require(sceAudiodecCreateDecoder(&nullParamCtrl, 2) == errorInvalidParamPointer);
    AudiodecCtrl nullBsiCtrl{&mp3, nullptr, nullptr, nullptr};
    Require(sceAudiodecCreateDecoder(&nullBsiCtrl, 2) == errorInvalidBsiInfoPointer);
    Require(sceAudiodecCreateDecoder(&ctrl, 0) == errorInvalidType);
    Require(sceAudiodecCreateDecoder(&ctrl, 5) == errorInvalidType);
    mp3.ui_size = 12;
    Require(sceAudiodecCreateDecoder(&ctrl, 2) == errorInvalidParamSize);
    mp3.ui_size = sizeof(mp3);
    mp3Info.ui_size = 16;
    Require(sceAudiodecCreateDecoder(&ctrl, 2) == errorInvalidBsiInfoSize);
    mp3Info.ui_size = sizeof(mp3Info);
    for (const std::int32_t wordSize : {0, 2, 3, -1}) {
        mp3.i_bw_pcm = wordSize;
        Require(sceAudiodecCreateDecoder(&ctrl, 2) == errorInvalidWordLength);
    }
    mp3.i_bw_pcm = 1;
    AudiodecParamM4aac aac{sizeof(aac), 1, 3, 3, 2, 0};
    AudiodecM4aacInfo aacInfo{sizeof(aacInfo), 0, 0, 0, 0};
    AudiodecCtrl aacCtrl{&aac, &aacInfo, nullptr, nullptr};
    Require(sceAudiodecCreateDecoder(&aacCtrl, 3) == errorInvalidConfigNumber);
    aac.ui_config_number = 1;
    for (const std::int32_t wordSize : {0, 3, -1}) {
        aac.i_bw_pcm = wordSize;
        Require(sceAudiodecCreateDecoder(&aacCtrl, 3) == errorInvalidWordLength);
    }
    aac.i_bw_pcm = 2;
    const std::int32_t floatAac = sceAudiodecCreateDecoder(&aacCtrl, 3);
    Require(floatAac > 0 && sceAudiodecDeleteDecoder(floatAac) == 0);
    for (const std::uint32_t channels : {0u, 3u, 4u, 5u, 7u, 9u}) {
        aac.ui_max_channels = channels;
        Require(sceAudiodecCreateDecoder(&aacCtrl, 3) == static_cast<std::int32_t>(0x807F0304));
    }
    aac.ui_max_channels = 6;
    aac.ui_enable_heaac = 1;
    Require(sceAudiodecCreateDecoder(&aacCtrl, 3) == static_cast<std::int32_t>(0x807F0302));
    M4aacExtendedParam extended{{32, 1, 1, 3, 2, 0}, 0, 0};
    aacCtrl.pParam = &extended;
    for (const std::uint32_t size : {25u, 27u, 29u, 31u, 33u}) {
        extended.base.ui_size = size;
        Require(sceAudiodecCreateDecoder(&aacCtrl, 3) == errorInvalidParamSize);
    }
    for (const std::uint32_t size : {28u, 32u}) {
        extended.base.ui_size = size;
        extended.enableNondelayOutput = 2;
        Require(sceAudiodecCreateDecoder(&aacCtrl, 3) == static_cast<std::int32_t>(0x807F0305));
        for (const std::uint32_t enableNondelayOutput : {0u, 1u}) {
            extended.enableNondelayOutput = enableNondelayOutput;
            const auto extendedHandle = sceAudiodecCreateDecoder(&aacCtrl, 3);
            Require(extendedHandle > 0);
            Require(sceAudiodecDeleteDecoder(extendedHandle) == 0);
        }
        extended.enableNondelayOutput = 0;
    }
    extended.surroundChannelInterleaveOrder = 3;
    Require(sceAudiodecCreateDecoder(&aacCtrl, 3) == static_cast<std::int32_t>(0x807F0306));

    const std::int32_t handle = sceAudiodecCreateDecoder(&ctrl, 2);
    Require(handle > 0);
    Streams streams;
    Require(sceAudiodecDecode(handle, nullptr) == errorInvalidCtrlPointer);
    Require(sceAudiodecDecode(handle, &nullParamCtrl) == errorInvalidParamPointer);
    Require(sceAudiodecDecode(handle, &nullBsiCtrl) == errorInvalidBsiInfoPointer);
    Require(sceAudiodecDecode(handle, &ctrl) == errorInvalidAuInfoPointer);
    Require(Decode(handle, ctrl, streams, MP3_MONO, 0) == errorInvalidAuSize);
    Require(Decode(handle, ctrl, streams, MP3_MONO, sizeof(MP3_MONO), 0) == errorInvalidPcmSize);
    Require(Decode(handle + 1, ctrl, streams, MP3_MONO, sizeof(MP3_MONO)) == errorInvalidHandle);
    Require(sceAudiodecDeleteDecoder(handle) == 0);
    Require(sceAudiodecDeleteDecoder(handle) == errorInvalidHandle);
    Require(sceAudiodecClearContext(handle) == errorInvalidHandle);

    TestAac(true);
    TestAac(false);
    TestAac(false, 6);
    TestAac(false, 8);
    TestAac(true, 2, 28, 1);
    TestAac(false, 2, 32, 1);
    TestAac(false, 8, 28, 1);
    TestAac(false, 8, 32, 0, 2);
    TestAac(true, 2, 32, 1, 1);
    TestAacRaw51(6);
    TestAacRaw51(8);
    TestClearedRawAacSearchesLayoutsAgain();
    TestClearedRawAacReplay(AAC_ADTS, sizeof(AAC_ADTS), 3, false);
    TestClearedRawAacReplay(HEAAC_STEREO, sizeof(HEAAC_STEREO), 6, true);
    for (const bool adts : {true, false}) {
        for (const bool highEfficiency : {true, false}) {
            TestHeAac(HEAAC_V2_MONO, sizeof(HEAAC_V2_MONO), 1, adts, highEfficiency);
            TestHeAac(HEAAC_STEREO, sizeof(HEAAC_STEREO), 2, adts, highEfficiency);
        }
    }
    for (const bool withCrc : {false, true}) {
        for (std::size_t blocks = 1; blocks <= 4; ++blocks) TestAdtsFrameOfBlocks(blocks, withCrc);
    }
    TestAacUnopenableLayout();
    TestProgramConfig();
    TestMp3();
    TestAt9();
    TestDecodeCheckOrder();
    {
        auto* badCtrl = reinterpret_cast<AudiodecCtrl*>(static_cast<std::uintptr_t>(0x10));
        errno = 71;
        Require(sceAudiodecCreateDecoder(badCtrl, 2) == errorInvalidCtrlPointer);
        Require(errno == 71);
        const std::int32_t copyHandle = sceAudiodecCreateDecoder(&ctrl, 2);
        Require(copyHandle > 0);
        errno = 71;
        Require(sceAudiodecDecode(copyHandle, badCtrl) == errorInvalidCtrlPointer);
        Require(errno == 71);
        std::vector<std::uint8_t> pcmOut(4608);
        AudiodecPcmItem goodPcmItem{sizeof(AudiodecPcmItem), pcmOut.data(), static_cast<std::uint32_t>(pcmOut.size())};
        AudiodecCtrl badAuCtrl = ctrl;
        AudiodecAuInfo badAuInfo{sizeof(AudiodecAuInfo), reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10)), sizeof(MP3_MONO)};
        badAuCtrl.pAuInfo = &badAuInfo;
        badAuCtrl.pPcmItem = &goodPcmItem;
        errno = 71;
        Require(sceAudiodecDecode(copyHandle, &badAuCtrl) == errorInvalidAuPointer);
        Require(errno == 71);
        AudiodecCtrl badPcmCtrl = ctrl;
        AudiodecAuInfo goodAuInfo{sizeof(AudiodecAuInfo), const_cast<std::uint8_t*>(MP3_MONO), sizeof(MP3_MONO)};
        AudiodecPcmItem badPcmItem{sizeof(AudiodecPcmItem), reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10)), 4608};
        badPcmCtrl.pAuInfo = &goodAuInfo;
        badPcmCtrl.pPcmItem = &badPcmItem;
        errno = 71;
        Require(sceAudiodecDecode(copyHandle, &badPcmCtrl) == static_cast<std::int32_t>(0x807F000E));
        Require(errno == 71);
        Require(sceAudiodecDeleteDecoder(copyHandle) == 0);
    }
    TestLargePcmCapacity();
    TestRetriesAfterSmallPcm();
    TestAuEndsAtUnreadablePage();
    TestUnwritablePcmDestination();
    TestUnwritableMpeg2PcmDestination();
    for (std::uint32_t type = 1; type <= 3; ++type) Require(sceAudiodecTermLibrary(type) == 0);
}
