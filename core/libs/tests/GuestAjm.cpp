#include "prx/libSceAjm.native/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <opus.h>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

namespace {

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
    0xFF, 0xFB, 0x14, 0x64, 0x00, 0x00, 0x00, 0x66, 0x05, 0x54, 0x85, 0x24, 0x00, 0x0A, 0x00, 0x00, 0x0D, 0x20, 0xA0, 0x00, 0x01, 0x03, 0x84, 0x1D,
    0x54, 0xB9, 0x91, 0x00, 0x00, 0x00, 0x00, 0x34, 0x83, 0x00, 0x00, 0x00, 0x15, 0x8A, 0xD1, 0xC8, 0x80, 0x10, 0x04, 0x01, 0x02, 0x4D, 0x8E, 0x1E,
    0x3C, 0x09, 0x24, 0x00, 0x00, 0x19, 0x90, 0x05, 0xE8, 0x64, 0xC1, 0x96, 0x3E, 0x04, 0xAC, 0x59, 0x9A, 0xC4, 0x40, 0xF8, 0xB0, 0x7F, 0x2E, 0xA6,
    0xC1, 0x5C, 0x24, 0x7B, 0x2C, 0xD5, 0x6B, 0x71, 0x91, 0x14, 0x67, 0xCC, 0xC5, 0xEA, 0x77, 0xAD, 0xEE, 0xC8, 0xA8, 0xC0, 0xD7, 0x00, 0x02, 0xB2,
};

const std::uint8_t OPUS_STEREO[] = {
    0x46, 0x00, 0x7C, 0x87, 0xFC, 0xB1, 0x1D, 0xC0, 0xE3, 0x07, 0xD5, 0x9C, 0x4D, 0x91, 0x62, 0x6B, 0x73, 0x86, 0x05, 0xE8, 0xDB, 0xC6, 0x23, 0x6D,
    0x5E, 0x6F, 0x73, 0xF8, 0xF2, 0x47, 0xD9, 0x5E, 0xEA, 0xB3, 0xD2, 0x74, 0x6C, 0xE0, 0xCE, 0xE2, 0x3C, 0xFA, 0x59, 0x4A, 0xBA, 0x8F, 0x76, 0x0F,
    0x15, 0xE1, 0x3E, 0x60, 0xDF, 0x80, 0xC5, 0x44, 0xB1, 0x1B, 0xEF, 0x43, 0x03, 0x4F, 0xF2, 0xDE, 0xE3, 0xAD, 0x8B, 0x20, 0xFF, 0x68, 0x0C, 0x0A,
    0x3F, 0x00, 0x7C, 0x87, 0xFD, 0x45, 0xBD, 0x12, 0x00, 0xA5, 0xB1, 0xA0, 0x0A, 0x62, 0x24, 0x6F, 0x63, 0x70, 0xA5, 0x35, 0x13, 0x03, 0x74, 0x0D,
    0x83, 0xC9, 0x74, 0x1B, 0x79, 0xED, 0xA3, 0x09, 0x83, 0xA5, 0x02, 0xC4, 0x60, 0x49, 0xC9, 0xB6, 0x9A, 0x60, 0xAD, 0x6C, 0x77, 0x84, 0xE5, 0xC2,
    0xCE, 0x2E, 0x71, 0x07, 0x7E, 0x40, 0xCB, 0xDC, 0x13, 0xDF, 0xCF, 0x84, 0x5D, 0x55, 0x3B, 0x6B, 0x6F, 0x44, 0x00, 0x7C, 0x88, 0x01, 0xE8, 0xA1,
    0x2A, 0x12, 0x7D, 0x5E, 0xF6, 0x74, 0x78, 0xB1, 0x27, 0x2B, 0x8C, 0xF0, 0x7F, 0x95, 0x51, 0x71, 0x28, 0x18, 0xEA, 0x66, 0xEB, 0xCA, 0xAC, 0xDF,
    0x6C, 0x9C, 0xFD, 0xED, 0x88, 0x8E, 0x66, 0xD7, 0xDA, 0x36, 0xD7, 0xEB, 0x5F, 0xA6, 0x05, 0x72, 0xDA, 0x52, 0x14, 0x7F, 0xF5, 0x84, 0x54, 0xA1,
    0xA9, 0xF1, 0xAA, 0xA8, 0x73, 0x9A, 0xCC, 0x91, 0x83, 0x92, 0xD0, 0x7F, 0x3B, 0x6B, 0x65, 0x43, 0x00, 0x7C, 0x88, 0x01, 0xE8, 0xA1, 0x2A, 0x12,
    0x7D, 0x5F, 0x04, 0xF8, 0xF5, 0x1F, 0xA0, 0x85, 0x89, 0xED, 0xBA, 0x7C, 0x5F, 0x63, 0x2A, 0x9E, 0x05, 0xE8, 0x63, 0xD1, 0x73, 0x0C, 0xAF, 0xC8,
    0xC9, 0x22, 0xF7, 0x11, 0x1D, 0x8B, 0xA9, 0x9A, 0x90, 0x77, 0xF2, 0x86, 0x49, 0x15, 0x6E, 0xD6, 0x34, 0x1F, 0x50, 0x15, 0xEC, 0x85, 0xC7, 0xF5,
    0xA7, 0xFA, 0x99, 0xF9, 0x47, 0x32, 0x07, 0xAF, 0x24, 0xBF, 0x14, 0xC5,
};

const std::uint8_t AAC_STEREO[] = {
    0xFF, 0xF1, 0x4C, 0x80, 0x15, 0x1F, 0xFC, 0x21, 0x28, 0x08, 0x03, 0x00, 0x00, 0x05, 0x25, 0x24, 0x9D, 0xA6, 0x20, 0xE8, 0x87, 0x32, 0xAE, 0x49,
    0xA7, 0x13, 0x8A, 0x5A, 0x44, 0x74, 0x44, 0x93, 0xF1, 0x70, 0x36, 0x6B, 0x1D, 0x1B, 0x5A, 0xB4, 0xD5, 0xF2, 0x8E, 0xD7, 0xBF, 0x7D, 0x45, 0x62,
    0x0E, 0xC7, 0x8B, 0x8F, 0x6E, 0xAF, 0xE6, 0x65, 0xCD, 0x36, 0x5E, 0x35, 0x55, 0xF2, 0xF9, 0x65, 0xCB, 0xF2, 0xE3, 0xC7, 0x8F, 0xCB, 0x2C, 0xD9,
    0x62, 0xE3, 0x57, 0x1F, 0x96, 0x59, 0xA2, 0x8A, 0x2A, 0xAA, 0x88, 0xB8, 0xF1, 0x8B, 0x2E, 0x58, 0xA2, 0x8A, 0x75, 0xAF, 0xA6, 0x40, 0xE8, 0x87,
    0x80, 0x35, 0xBA, 0xA9, 0xCF, 0x75, 0x7E, 0xDA, 0xD5, 0x3F, 0xAE, 0x49, 0x3F, 0x7B, 0xB1, 0x4C, 0x8C, 0xED, 0x5B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B,
    0x3C, 0x23, 0xB3, 0xB3, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3A, 0x56, 0x84, 0x84, 0x85, 0x1B, 0xFC, 0xBF, 0xFB, 0x47, 0xF7, 0xDF, 0x4D, 0x6C,
    0xEC, 0xE9, 0x23, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3B, 0x3A, 0x3A, 0x6F, 0x40, 0xC6, 0xCD, 0x9B, 0x96, 0x59, 0x78,
    0xFF, 0xF1, 0x4C, 0x80, 0x22, 0x3F, 0xFC, 0x21, 0x4A, 0x6C, 0x80, 0x00, 0x00, 0x16, 0x00, 0xD0, 0xD9, 0x2B, 0xB2, 0x48, 0xF5, 0x64, 0x7A, 0xB2,
    0x5D, 0x3B, 0xFD, 0x7C, 0xF1, 0xA7, 0x16, 0xAF, 0x5F, 0xF1, 0xFE, 0xBF, 0xF7, 0xF8, 0xEB, 0x5C, 0x6B, 0x5A, 0xFD, 0x3F, 0xFE, 0xA7, 0xFD, 0x7E,
    0xBA, 0xE3, 0xAB, 0xD6, 0x9F, 0xFF, 0x87, 0xF9, 0xFF, 0x4F, 0x6E, 0x3A, 0xE3, 0x5C, 0x04, 0x5D, 0xF4, 0xC6, 0xFE, 0x94, 0x51, 0x43, 0xF1, 0xEC,
    0x7C, 0xF9, 0x28, 0xCD, 0x03, 0x51, 0xE7, 0x1F, 0xCF, 0x50, 0x7F, 0x3D, 0x41, 0xFC, 0xFC, 0xE0, 0xFE, 0x7F, 0xCF, 0xF9, 0x81, 0xE7, 0xE7, 0x51,
    0x98, 0xB2, 0xA9, 0x5E, 0xAC, 0x39, 0xB7, 0xBB, 0xAF, 0xA5, 0x15, 0xFD, 0x4D, 0xFF, 0x93, 0xF0, 0xFE, 0x5E, 0xA3, 0x7D, 0xF5, 0xCC, 0xDF, 0x7D,
    0x9B, 0x0D, 0x5A, 0xB5, 0xEB, 0xD6, 0x37, 0xEF, 0xDF, 0xAF, 0x5E, 0xB1, 0xBF, 0x7E, 0xFF, 0x0D, 0xAC, 0x96, 0xB2, 0x2E, 0x77, 0x99, 0x14, 0x51,
    0x45, 0x14, 0x44, 0xF3, 0x1E, 0x8A, 0x59, 0xEB, 0x65, 0x91, 0xE7, 0xCD, 0x91, 0x7E, 0x45, 0x73, 0xB2, 0x4F, 0xD2, 0x47, 0xF5, 0xFF, 0xC6, 0x7C,
    0x76, 0xF9, 0xE3, 0x5A, 0xFF, 0xFF, 0x9F, 0xFD, 0x7F, 0xF1, 0xF1, 0xFF, 0x3E, 0x7D, 0xB8, 0xD5, 0x79, 0xFF, 0xFB, 0x1F, 0xDB, 0xFD, 0xEF, 0xFD,
    0xBD, 0xBD, 0x55, 0x79, 0xFF, 0xFB, 0xBF, 0xA7, 0xFB, 0xFD, 0xDF, 0xF5, 0xE3, 0x5E, 0xC3, 0xB3, 0xDA, 0x95, 0xC3, 0xCE, 0xBD, 0xB5, 0xDB, 0x12,
    0xED, 0x5F, 0xB7, 0x49, 0x4A, 0x56, 0xD1, 0x26, 0xBE, 0xB1, 0x76, 0xBD, 0x67, 0xB9, 0xAF, 0x59, 0xFC, 0xEF, 0xF0, 0xD7, 0xAC, 0x7F, 0x3D, 0xE8,
    0xA7, 0xD4, 0xCE, 0xAB, 0x51, 0xF7, 0x40, 0x4A, 0x27, 0x3C, 0xC8, 0xF8, 0x07, 0xB1, 0xB3, 0x61, 0xA9, 0xEB, 0x5F, 0xC1, 0x4C, 0x66, 0x09, 0x09,
    0x09, 0x09, 0x09, 0x09, 0x09, 0x06, 0x06, 0x06, 0xE0, 0xFF, 0xF1, 0x4C, 0x80, 0x0E, 0xDF, 0xFC, 0x21, 0x78, 0xCF, 0xA2, 0x63, 0xF0, 0x00, 0x8D,
    0x2B, 0xEB, 0x1C, 0xE3, 0x9D, 0x7C, 0xE2, 0x7E, 0xDF, 0x3D, 0x9D, 0x6B, 0xFE, 0xBF, 0x1A, 0xD4, 0xB7, 0xB5, 0xD6, 0x97, 0x2E, 0x45, 0x87, 0xFE,
    0x3E, 0x3E, 0x1B, 0x75, 0xDF, 0x7F, 0x70, 0x3E, 0x07, 0xC3, 0x1D, 0x64, 0x3D, 0xDE, 0x1D, 0xDB, 0xFC, 0x05, 0xE0, 0x7C, 0x66, 0x1E, 0xFE, 0xFA,
    0x0F, 0xF1, 0xF1, 0x98, 0x7B, 0xFB, 0xE8, 0x3F, 0xC7, 0xC4, 0x68, 0xDF, 0x58, 0xE7, 0x17, 0xBD, 0xD5, 0x77, 0xFF, 0x6E, 0xCF, 0xC7, 0xE2, 0xFA,
    0xF8, 0xD6, 0xA5, 0xBE, 0x6D, 0xA5, 0xCB, 0x92, 0x40, 0x18, 0x5E, 0x6F, 0xE1, 0xD6, 0x8C, 0xFF, 0xE3, 0xE3, 0x58, 0x42, 0xB0, 0x61, 0x97, 0xF0,
    0xFE, 0x1E, 0xA3, 0xC4, 0x00, 0x01, 0xC0, 0xFF, 0xF1, 0x4C, 0x80, 0x0F, 0xFF, 0xFC, 0x21, 0x18, 0xC8, 0x00, 0x00, 0x10, 0x00, 0x7C, 0x2B, 0xEB,
    0x1E, 0xDD, 0xCC, 0x93, 0x6C, 0xCE, 0xFF, 0x4F, 0xEB, 0xFD, 0x3D, 0xD5, 0x7F, 0x1F, 0xF9, 0xFF, 0xBF, 0xDD, 0xEF, 0x09, 0x82, 0xD4, 0x13, 0x04,
    0x6B, 0x35, 0x7D, 0x2B, 0xAF, 0xD6, 0x79, 0xCF, 0x38, 0x38, 0x58, 0x99, 0xFF, 0x86, 0xF9, 0xA8, 0xE9, 0xEC, 0xC3, 0xEC, 0x23, 0x00, 0xC0, 0x50,
    0x60, 0x1E, 0x7A, 0xFF, 0x38, 0x92, 0xBE, 0xB1, 0xDF, 0xAF, 0x9F, 0xB7, 0xCC, 0xDF, 0x83, 0xE2, 0x7F, 0xE5, 0xFE, 0x7C, 0xDD, 0xDA, 0xD1, 0xD3,
    0x28, 0x4C, 0xB6, 0x41, 0xCE, 0x94, 0xA7, 0x09, 0x2B, 0xD3, 0xBF, 0xF7, 0xCB, 0x46, 0x47, 0x48, 0x36, 0x1E, 0x1F, 0x4F, 0xA7, 0xD2, 0x8D, 0x74,
    0x6B, 0xFA, 0x6B, 0xE7, 0xDD, 0xCE, 0x6D, 0xCF, 0x5E, 0xB5, 0x87, 0x82, 0x4C, 0xCE, 0xFF, 0xF1, 0x4C, 0x80, 0x1A, 0x5F, 0xFC, 0x21, 0x18, 0xC8,
    0x00, 0x3C, 0x1E, 0x00, 0x96, 0x47, 0x09, 0x91, 0xEA, 0xCA, 0x55, 0x29, 0x4A, 0xAA, 0xCA, 0xFE, 0x3C, 0x57, 0xE3, 0xCF, 0xB4, 0x4C, 0x92, 0x44,
    0x01, 0xB9, 0x65, 0x96, 0x59, 0x65, 0x96, 0x59, 0x65, 0x96, 0x59, 0x65, 0x46, 0x19, 0x78, 0x02, 0x49, 0x7F, 0x0C, 0x78, 0x01, 0x87, 0x9C, 0x30,
    0x30, 0x32, 0x60, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0,
    0xC0, 0xC0, 0xC9, 0xA6, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x98, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30,
    0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30,
    0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x32, 0x9D, 0x2C, 0x24, 0xF4, 0xB7, 0xBE,
    0x7C, 0x6E, 0x4E, 0x3E, 0x35, 0x27, 0xB5, 0x65, 0x44, 0x44, 0x4C, 0x80, 0x81, 0x6D, 0xD1, 0x72, 0xA2, 0xCC, 0x28, 0x29, 0x77, 0x83, 0x03, 0x03,
    0x03, 0x03, 0x03, 0x00, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC3, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
    0x03, 0x03, 0x03, 0x36, 0x44, 0x00, 0x00, 0xE0,
};

struct DecodeSideband {
    std::int32_t result;
    std::int32_t internalResult;
    std::int32_t inputConsumed;
    std::int32_t outputWritten;
    std::uint64_t totalDecodedSamples;
};

void TestMp3(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(0x40);
    std::vector<std::int16_t> pcm(1152);
    std::size_t offset = 0;
    std::int16_t peak = 0;
    for (int frame = 0; frame < 6; ++frame) {
        AjmBatchInfo info{};
        DecodeSideband sideband{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobDecode(&info, instance, MP3_MONO + offset, sizeof(MP3_MONO) - offset, pcm.data(), pcm.size() * sizeof(std::int16_t), &sideband) == 0);
        std::uint32_t id = 0;
        AjmBatchError error{};
        Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
        Require(sideband.result == 0 && sideband.inputConsumed == 96 && sideband.outputWritten == 1152 * 2);
        Require(sideband.totalDecodedSamples == static_cast<std::uint64_t>(frame + 1) * 1152);
        for (const std::int16_t sample : pcm) peak = std::max<std::int16_t>(peak, static_cast<std::int16_t>(std::abs(sample)));
        offset += static_cast<std::size_t>(sideband.inputConsumed);
    }
    Require(offset == sizeof(MP3_MONO) && peak > 3276 && peak < 4915);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

struct HostAccessCounter {
    std::uintptr_t begin = 0;
    std::uintptr_t end = 0;
    std::atomic<int> calls{0};
    void Watch(const void* data, std::size_t bytes) {
        begin = reinterpret_cast<std::uintptr_t>(data);
        end = begin + bytes;
        calls = 0;
    }
    void Note(std::uintptr_t address, std::size_t bytes) {
        if (address < end && begin < address + bytes) calls.fetch_add(1, std::memory_order_relaxed);
    }
};

HostAccessCounter g_inputReads;
HostAccessCounter g_pcmWrites;
HostAccessCounter g_sidebandWrites;

void CountHostRead(std::uintptr_t address, std::size_t bytes) { g_inputReads.Note(address, bytes); }

void CountHostWrite(std::uintptr_t address, std::size_t bytes) {
    g_pcmWrites.Note(address, bytes);
    g_sidebandWrites.Note(address, bytes);
}

void TestMp3MultipleFramesCopyOnce(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    constexpr std::uint64_t sidebandStream = 1ull << 47;
    struct {
        DecodeSideband stream;
        std::uint32_t frames;
        std::uint32_t reserved;
    } decoded{{-1, -1, 0, 0, 0}, 0, 0};
    std::vector<std::int16_t> pcm(6 * 1152);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobRun(&info, instance, sidebandStream | runMultipleFrames, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcm.size() * sizeof(std::int16_t), &decoded, sizeof(decoded)) == 0);
    g_inputReads.Watch(MP3_MONO, sizeof(MP3_MONO));
    g_pcmWrites.Watch(pcm.data(), pcm.size() * sizeof(std::int16_t));
    g_sidebandWrites.Watch(&decoded, sizeof(decoded));
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&CountHostRead);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&CountHostWrite);
    std::uint32_t id = 0;
    AjmBatchError error{};
    const bool ran = sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(ran);
    Require(decoded.stream.result == 0 && static_cast<std::size_t>(decoded.stream.inputConsumed) == sizeof(MP3_MONO) && decoded.stream.outputWritten == 6 * 1152 * 2 && decoded.frames == 6);
    Require(g_inputReads.calls == 1 && g_pcmWrites.calls == 1 && g_sidebandWrites.calls == 1);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void RunDecode(std::uint32_t context, std::uint32_t instance, const std::uint8_t* input, std::size_t inputSize, void* output, std::size_t outputSize, DecodeSideband& sideband) {
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, input, inputSize, output, outputSize, &sideband) == 0);
    std::uint32_t id = 0;
    AjmBatchError error{};
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
}

void TestMp3PartialHeader(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::int16_t> pcm(1152);
    const std::size_t pcmBytes = pcm.size() * sizeof(std::int16_t);
    for (std::size_t bytes = 1; bytes < 4; ++bytes) {
        DecodeSideband decoded{};
        RunDecode(context, instance, MP3_MONO, bytes, pcm.data(), pcmBytes, decoded);
        Require(decoded.result == 8 && decoded.inputConsumed == 0 && decoded.outputWritten == 0);
    }
    DecodeSideband decoded{};
    RunDecode(context, instance, MP3_MONO, 96 + 3, pcm.data(), pcmBytes, decoded);
    Require(decoded.result == 0 && decoded.inputConsumed == 96 && decoded.outputWritten == 1152 * 2);
    RunDecode(context, instance, MP3_MONO + 96, 3, pcm.data(), pcmBytes, decoded);
    Require(decoded.result == 8 && decoded.inputConsumed == 0 && decoded.outputWritten == 0);
    RunDecode(context, instance, MP3_MONO + 96, 96, pcm.data(), pcmBytes, decoded);
    Require(decoded.result == 0 && decoded.inputConsumed == 96 && decoded.totalDecodedSamples == 2 * 1152);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestOpus(std::uint32_t context, std::uint32_t mappingFamily = 0) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0);
    const std::uint32_t parameters[3] = {2, 48000, mappingFamily};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t initResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), initResult) == 0);
    std::uint32_t id = 0;
    AjmBatchError error{};
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
    Require(initResult[0] == 0);

    std::vector<std::int16_t> pcm(960 * 2);
    std::size_t offset = 0;
    std::int16_t peak = 0;
    for (int packet = 0; packet < 3; ++packet) {
        const std::size_t bytes = OPUS_STEREO[offset] | (std::size_t{OPUS_STEREO[offset + 1]} << 8u);
        DecodeSideband sideband{};
        RunDecode(context, instance, OPUS_STEREO + offset, sizeof(OPUS_STEREO) - offset, pcm.data(), pcm.size() * sizeof(std::int16_t), sideband);
        Require(sideband.result == 0 && static_cast<std::size_t>(sideband.inputConsumed) == 2 + bytes && sideband.outputWritten == 960 * 2 * 2);
        Require(sideband.totalDecodedSamples == static_cast<std::uint64_t>(packet + 1) * 960);
        if (packet > 0) {
            for (const std::int16_t sample : pcm) peak = std::max<std::int16_t>(peak, static_cast<std::int16_t>(std::abs(sample)));
        }
        offset += static_cast<std::size_t>(sideband.inputConsumed);
    }
    Require(peak > 900 && peak < 1200);

    std::vector<std::int16_t> small(512 * 2);
    DecodeSideband first{};
    RunDecode(context, instance, OPUS_STEREO + offset, sizeof(OPUS_STEREO) - offset, small.data(), small.size() * sizeof(std::int16_t), first);
    Require(first.result == 0 && static_cast<std::size_t>(first.inputConsumed) == sizeof(OPUS_STEREO) - offset && first.outputWritten == 512 * 2 * 2);
    std::array<std::int16_t, 4> shortPcm{};
    shortPcm.fill(12345);
    DecodeSideband partial{};
    RunDecode(context, instance, OPUS_STEREO + sizeof(OPUS_STEREO), 0, shortPcm.data(), 7, partial);
    Require(partial.result == 0 && partial.inputConsumed == 0 && partial.outputWritten == 4);
    Require(shortPcm[2] == 12345 && shortPcm[3] == 12345);

    DecodeSideband rest{};
    RunDecode(context, instance, OPUS_STEREO + sizeof(OPUS_STEREO), 0, small.data(), small.size() * sizeof(std::int16_t), rest);
    Require(rest.result == 0 && rest.inputConsumed == 0 && rest.outputWritten == (960 - 512 - 1) * 2 * 2);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestOpusWholeInput(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0);
    const std::uint32_t parameters[3] = {2, 48000, 0};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t initResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), initResult) == 0);
    std::uint32_t id = 0;
    AjmBatchError error{};
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
    Require(initResult[0] == 0);

    std::size_t packets = 0;
    for (std::size_t offset = 0; offset < sizeof(OPUS_STEREO); ++packets) offset += 2 + (OPUS_STEREO[offset] | (std::size_t{OPUS_STEREO[offset + 1]} << 8u));
    Require(packets > 1);
    std::vector<std::int16_t> pcm((packets + 1) * 960 * 2);
    DecodeSideband sideband{};
    RunDecode(context, instance, OPUS_STEREO, sizeof(OPUS_STEREO), pcm.data(), pcm.size() * sizeof(std::int16_t), sideband);
    Require(sideband.result == 0 && static_cast<std::size_t>(sideband.inputConsumed) == sizeof(OPUS_STEREO));
    Require(static_cast<std::size_t>(sideband.outputWritten) == packets * 960 * 2 * 2 && sideband.totalDecodedSamples == packets * 960);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestOpusSurround(std::uint32_t context, std::uint32_t channels, std::size_t activeStream) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0);
    const std::uint32_t parameters[3] = {channels, 48000, 1};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t initResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), initResult) == 0);
    std::uint32_t id = 0;
    AjmBatchError error{};
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
    Require(initResult[0] == 0);
    const std::size_t streamCount = channels == 3 || channels == 4 ? 2 : channels == 5 ? 3 : channels == 8 ? 5 : 4;
    const std::size_t coupledCount = channels == 3 ? 1 : channels >= 7 ? 3 : 2;
    std::size_t offset = 0;
    for (std::size_t packetIndex = 0; packetIndex < 3; ++packetIndex) {
        const std::size_t bytes = OPUS_STEREO[offset] | (std::size_t{OPUS_STEREO[offset + 1]} << 8u);
        Require((OPUS_STEREO[offset + 2] & 3u) == 0 && bytes < 252);
        std::vector<std::uint8_t> packet{0, 0};
        for (std::size_t stream = 0; stream < streamCount; ++stream) {
            if (stream == activeStream) {
                packet.push_back(OPUS_STEREO[offset + 2]);
                if (stream + 1 < streamCount) packet.push_back(static_cast<std::uint8_t>(bytes - 1));
                packet.insert(packet.end(), OPUS_STEREO + offset + 3, OPUS_STEREO + offset + 2 + bytes);
            } else {
                packet.push_back(stream < coupledCount ? 0xfc : 0xf8);
                if (stream + 1 < streamCount) packet.push_back(2);
                packet.push_back(0xff);
                packet.push_back(0xfe);
            }
        }
        const std::size_t payload = packet.size() - 2;
        packet[0] = static_cast<std::uint8_t>(payload);
        packet[1] = static_cast<std::uint8_t>(payload >> 8u);
        std::vector<std::int16_t> pcm(512 * channels, -12345);
        DecodeSideband first{};
        RunDecode(context, instance, packet.data(), packet.size(), pcm.data(), pcm.size() * sizeof(std::int16_t), first);
        Require(first.result == 0 && static_cast<std::size_t>(first.inputConsumed) == packet.size() && first.outputWritten == static_cast<std::int32_t>(pcm.size() * sizeof(std::int16_t)));
        std::vector<std::int16_t> rest(448 * channels, -12345);
        DecodeSideband remaining{};
        RunDecode(context, instance, packet.data() + packet.size(), 0, rest.data(), rest.size() * sizeof(std::int16_t), remaining);
        Require(remaining.result == 0 && remaining.inputConsumed == 0 && remaining.outputWritten == static_cast<std::int32_t>(rest.size() * sizeof(std::int16_t)));
        Require(remaining.totalDecodedSamples == (packetIndex + 1) * 960);
        pcm.insert(pcm.end(), rest.begin(), rest.end());
        for (std::size_t channel = 0; channel < channels; ++channel) {
            int peak = 0;
            for (std::size_t sample = channel; sample < pcm.size(); sample += channels) peak = std::max(peak, std::abs(static_cast<int>(pcm[sample])));
            const std::size_t activeChannel = activeStream == 0 ? 0 : channels == 4 ? 2 : channels == 5 ? 3 : channels == 6 ? 4 : channels == 7 ? activeStream == 1 ? 5 : 2 : activeStream == 1 ? 6 : 4;
            const std::size_t secondChannel = channels == 7 && activeStream == 2 ? 4 : activeChannel + 1;
            const bool active = channel == activeChannel || channel == secondChannel;
            Require(active ? packetIndex == 0 || peak > 900 : peak <= 2);
        }
        offset += 2 + bytes;
    }
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestOpusFamilyZeroChannels(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0);
    const std::uint32_t parameters[3] = {4, 48000, 0};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int32_t result[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), result) == 0);
    std::uint32_t id = 0;
    AjmBatchError error{};
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
    Require(result[0] == 4 && result[1] == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestOpusInputBeyondStatedData(std::uint32_t context, bool multipleFrames) {
#ifdef _WIN32
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const std::size_t pageSize = system.dwPageSize;
    auto* pages = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD oldProtection = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &oldProtection) != 0);
#else
    const long hostPageSize = sysconf(_SC_PAGESIZE);
    Require(hostPageSize > 0);
    const std::size_t pageSize = static_cast<std::size_t>(hostPageSize);
    auto* pages = static_cast<std::uint8_t*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
    const std::size_t packetBytes = 2 + (OPUS_STEREO[0] | (std::size_t{OPUS_STEREO[1]} << 8u));
    auto* packet = pages + pageSize - packetBytes;
    std::memcpy(packet, OPUS_STEREO, packetBytes);

    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0);
    const std::uint32_t parameters[3] = {2, 48000, 0};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t initResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), initResult) == 0);
    std::uint32_t id = 0;
    AjmBatchError error{};
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
    Require(initResult[0] == 0);

    std::vector<std::int16_t> pcm(960 * 2);
    if (multipleFrames) {
        constexpr std::uint64_t runMultipleFrames = 1ull << 12;
        constexpr std::uint64_t sidebandStream = 1ull << 47;
        struct {
            DecodeSideband stream;
            std::uint32_t frames;
            std::uint32_t reserved;
        } decoded{{-1, -1, 0, 0, 0}, 0, 0};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobRun(&info, instance, sidebandStream | runMultipleFrames, packet, 0xFFFFFE74u, pcm.data(), pcm.size() * sizeof(std::int16_t), &decoded, sizeof(decoded)) == 0);
        Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
        Require(decoded.stream.result == 0 && static_cast<std::size_t>(decoded.stream.inputConsumed) == packetBytes && decoded.stream.outputWritten == 960 * 2 * 2 && decoded.frames == 1);
    } else {
        DecodeSideband sideband{};
        RunDecode(context, instance, packet, 0xFFFFFE74u, pcm.data(), pcm.size() * sizeof(std::int16_t), sideband);
        Require(sideband.result == 0 && static_cast<std::size_t>(sideband.inputConsumed) == packetBytes && sideband.outputWritten == 960 * 2 * 2);
    }
    Require(sceAjmInstanceDestroy(context, instance) == 0);
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, 2 * pageSize) == 0);
#endif
}

void TestOpusPacketPastReadableInput(std::uint32_t context) {
#ifdef _WIN32
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const std::size_t pageSize = system.dwPageSize;
    auto* pages = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD oldProtection = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &oldProtection) != 0);
#else
    const long hostPageSize = sysconf(_SC_PAGESIZE);
    Require(hostPageSize > 0);
    const std::size_t pageSize = static_cast<std::size_t>(hostPageSize);
    auto* pages = static_cast<std::uint8_t*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
    auto* tail = pages + pageSize - 4;
    tail[0] = 0x6a;
    tail[1] = 0xff;
    tail[2] = OPUS_STEREO[2];
    tail[3] = OPUS_STEREO[3];

    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0);
    const std::uint32_t parameters[3] = {2, 48000, 0};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t initResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), initResult) == 0);
    std::uint32_t id = 0;
    AjmBatchError error{};
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
    Require(initResult[0] == 0);

    std::vector<std::int16_t> pcm(960 * 2);
    DecodeSideband sideband{};
    RunDecode(context, instance, tail, 0xFFFFFE74u, pcm.data(), pcm.size() * sizeof(std::int16_t), sideband);
    Require(sideband.result == 2 && sideband.inputConsumed == 0 && sideband.outputWritten == 0);
    const std::size_t packetBytes = 2 + (OPUS_STEREO[0] | (std::size_t{OPUS_STEREO[1]} << 8u));
    DecodeSideband next{};
    RunDecode(context, instance, OPUS_STEREO, packetBytes, pcm.data(), pcm.size() * sizeof(std::int16_t), next);
    Require(next.result == 0 && static_cast<std::size_t>(next.inputConsumed) == packetBytes && next.outputWritten == 960 * 2 * 2);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, 2 * pageSize) == 0);
#endif
}

bool ParsesTo(const std::uint8_t* stream, std::uint32_t streamSize, std::uint64_t frameSize, std::uint32_t channels, std::uint32_t samples, std::uint32_t bitrate, std::uint32_t sampleRate) {
    AjmDecMp3ParseFrame frame;
    std::memset(&frame, 0xFF, sizeof(frame));
    if (sceAjmDecMp3ParseFrame(stream, streamSize, 0, &frame) != 0) return false;
    return frame.frame_size == frameSize && frame.num_channels == channels && frame.samples_per_channel == samples && frame.bitrate == bitrate && frame.sample_rate == sampleRate &&
           frame.encoder_delay == 0 && frame.num_frames == 0 && frame.total_samples == 0 && frame.ofl_type == 0;
}

void TestMp3ParseFrame() {
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    static_assert(sizeof(AjmDecMp3ParseFrame) == 40);
    for (std::size_t offset = 0; offset < sizeof(MP3_MONO); offset += 96) {
        Require(ParsesTo(MP3_MONO + offset, static_cast<std::uint32_t>(sizeof(MP3_MONO) - offset), 96, 1, 1152, 32000, 48000));
    }

    const std::uint8_t mpeg1StereoPadded[4] = {0xFF, 0xFB, 0x92, 0x00};
    Require(ParsesTo(mpeg1StereoPadded, 4, 418, 2, 1152, 128000, 44100));
    const std::uint8_t mpeg1Protected[4] = {0xFF, 0xFA, 0xE8, 0x40};
    Require(ParsesTo(mpeg1Protected, 4, 1440, 2, 1152, 320000, 32000));
    const std::uint8_t mpeg2Mono[4] = {0xFF, 0xF3, 0x80, 0xC0};
    Require(ParsesTo(mpeg2Mono, 4, 208, 1, 576, 64000, 22050));
    const std::uint8_t mpeg2DualChannel[4] = {0xFF, 0xF3, 0xE8, 0x80};
    Require(ParsesTo(mpeg2DualChannel, 4, 720, 2, 576, 160000, 16000));
    const std::uint8_t mpeg25Mono[4] = {0xFF, 0xE3, 0x88, 0xC0};
    Require(ParsesTo(mpeg25Mono, 4, 576, 1, 576, 64000, 8000));
    const std::uint8_t mpeg25StereoPadded[4] = {0xFF, 0xE3, 0x12, 0x00};
    Require(ParsesTo(mpeg25StereoPadded, 4, 53, 2, 576, 8000, 11025));

    AjmDecMp3ParseFrame frame{};
    Require(sceAjmDecMp3ParseFrame(nullptr, 4, 0, &frame) == invalidParameter);
    Require(sceAjmDecMp3ParseFrame(MP3_MONO, 4, 0, nullptr) == invalidParameter);
    Require(sceAjmDecMp3ParseFrame(MP3_MONO, 3, 0, &frame) == invalidParameter);
    const std::uint8_t brokenSync[4] = {0xFF, 0xDB, 0x14, 0xC4};
    Require(sceAjmDecMp3ParseFrame(brokenSync, 4, 0, &frame) == invalidParameter);
    const std::uint8_t reservedVersion[4] = {0xFF, 0xEB, 0x14, 0xC4};
    Require(sceAjmDecMp3ParseFrame(reservedVersion, 4, 0, &frame) == invalidParameter);
    const std::uint8_t freeBitrate[4] = {0xFF, 0xFB, 0x04, 0xC4};
    Require(sceAjmDecMp3ParseFrame(freeBitrate, 4, 0, &frame) == invalidParameter);
    const std::uint8_t forbiddenBitrate[4] = {0xFF, 0xFB, 0xF4, 0xC4};
    Require(sceAjmDecMp3ParseFrame(forbiddenBitrate, 4, 0, &frame) == invalidParameter);
    const std::uint8_t reservedSampleRate[4] = {0xFF, 0xFB, 0x1C, 0xC4};
    Require(sceAjmDecMp3ParseFrame(reservedSampleRate, 4, 0, &frame) == invalidParameter);
    const std::uint8_t mpeg25Above64Kbps[4] = {0xFF, 0xE3, 0x90, 0x00};
    Require(ParsesTo(mpeg25Above64Kbps, 4, 0x20a, 2, 576, 80000, 11025));
    const std::uint8_t mpeg25At64Kbps[4] = {0xFF, 0xE3, 0x80, 0x00};
    Require(ParsesTo(mpeg25At64Kbps, 4, 0x1a1, 2, 576, 64000, 11025));
    for (const std::uint8_t index : {10u, 14u}) {
        const std::uint8_t header[4] = {0xFF, 0xE3, static_cast<std::uint8_t>(index << 4u), 0x00};
        Require(sceAjmDecMp3ParseFrame(header, sizeof(header), 0, &frame) == invalidParameter);
    }
    for (const std::uint8_t layer : {0u, 2u, 3u}) {
        const std::uint8_t header[4] = {0xFF, static_cast<std::uint8_t>(0xF9u | (layer << 1u)), 0x90, 0x04};
        for (const int parseOfl : {0, 1}) {
            std::memset(&frame, 0xA5, sizeof(frame));
            const auto previous = frame;
            Require(sceAjmDecMp3ParseFrame(header, sizeof(header), parseOfl, &frame) == invalidParameter);
            Require(std::memcmp(&frame, &previous, sizeof(frame)) == 0);
        }
    }
    const std::uint8_t layer3Header[4] = {0xFF, 0xFB, 0x90, 0x04};
    Require(ParsesTo(layer3Header, sizeof(layer3Header), 417, 2, 1152, 128000, 44100));
}

const std::uint8_t LAME_MPEG1_STEREO_VBR[] = {
    0xFF, 0xFB, 0x90, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x58, 0x69, 0x6E, 0x67, 0x00, 0x00, 0x00, 0x0F, 0x00, 0x00, 0x00, 0x0A,
    0x00, 0x00, 0x09, 0x28, 0x00, 0x53, 0x53, 0x53, 0x53, 0x53, 0x53, 0x53, 0x53, 0x53, 0x6E, 0x6E, 0x6E, 0x6E, 0x6E, 0x6E, 0x6E, 0x6E, 0x6E, 0x6E,
    0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x8D, 0x9F, 0x9F, 0x9F, 0x9F,
    0x9F, 0x9F, 0x9F, 0x9F, 0x9F, 0x9F, 0xAC, 0xAC, 0xAC, 0xAC, 0xAC, 0xAC, 0xAC, 0xAC, 0xAC, 0xAC, 0xBE, 0xBE, 0xBE, 0xBE, 0xBE, 0xBE, 0xBE, 0xBE,
    0xBE, 0xBE, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xDD, 0xDD, 0xDD, 0xDD, 0xDD, 0xDD, 0xDD, 0xDD, 0xDD, 0xDD, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x0A, 0x4C, 0x41, 0x4D, 0x45, 0x34, 0x2E, 0x30, 0x20, 0x00, 0x04, 0x48, 0x00,
    0x00, 0x00, 0x00, 0x2E, 0x1A, 0x00, 0x00, 0x15, 0x20, 0x24, 0x03, 0xB0, 0x45, 0x00, 0x01, 0x9A, 0x00, 0x00, 0x09, 0x28, 0x06, 0x5C, 0x53, 0xC5,
};

const std::uint8_t LAME_MPEG1_MONO_CBR[] = {
    0xFF, 0xFB, 0x98, 0xC4, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x49, 0x6E, 0x66,
    0x6F, 0x00, 0x00, 0x00, 0x0F, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x18, 0xC0, 0x00, 0x19, 0x19, 0x19, 0x19, 0x19, 0x19, 0x19, 0x19, 0x19, 0x33,
    0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x4C, 0x4C, 0x4C, 0x4C, 0x4C, 0x4C, 0x4C, 0x4C, 0x4C, 0x4C, 0x66, 0x66, 0x66, 0x66, 0x66,
    0x66, 0x66, 0x66, 0x66, 0x66, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99,
    0x99, 0xB3, 0xB3, 0xB3, 0xB3, 0xB3, 0xB3, 0xB3, 0xB3, 0xB3, 0xB3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xE6, 0xE6, 0xE6,
    0xE6, 0xE6, 0xE6, 0xE6, 0xE6, 0xE6, 0xE6, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x38, 0x4C, 0x41, 0x4D,
    0x45, 0x34, 0x2E, 0x30, 0x20, 0x00, 0x01, 0xA0, 0x00, 0x00, 0x00, 0x00, 0x2E, 0x15, 0x00, 0x00, 0x14, 0x80, 0x24, 0x03, 0xB0, 0x22, 0x00, 0x00,
    0x80, 0x00, 0x00, 0x18, 0xC0, 0x9A, 0x66, 0xF0, 0x95,
};

const std::uint8_t LAME_MPEG2_MONO_CBR[] = {
    0xFF, 0xF3, 0x80, 0xC4, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x49, 0x6E, 0x66, 0x6F, 0x00, 0x00, 0x00, 0x0F, 0x00, 0x00, 0x00,
    0x14, 0x00, 0x00, 0x11, 0x23, 0x00, 0x0C, 0x0C, 0x0C, 0x0C, 0x19, 0x19, 0x19, 0x19, 0x19, 0x26, 0x26, 0x26, 0x26, 0x26, 0x33, 0x33, 0x33, 0x33,
    0x33, 0x40, 0x40, 0x40, 0x40, 0x40, 0x4C, 0x4C, 0x4C, 0x4C, 0x4C, 0x59, 0x59, 0x59, 0x59, 0x59, 0x66, 0x66, 0x66, 0x66, 0x66, 0x73, 0x73, 0x73,
    0x73, 0x73, 0x80, 0x80, 0x80, 0x80, 0x80, 0x8C, 0x8C, 0x8C, 0x8C, 0x8C, 0x99, 0x99, 0x99, 0x99, 0x99, 0xA6, 0xA6, 0xA6, 0xA6, 0xA6, 0xB3, 0xB3,
    0xB3, 0xB3, 0xB3, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xD9, 0xD9, 0xD9, 0xD9, 0xD9, 0xE6, 0xE6, 0xE6, 0xE6, 0xE6, 0xF3,
    0xF3, 0xF3, 0xF3, 0xF3, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x38, 0x4C, 0x41, 0x4D, 0x45, 0x34, 0x2E, 0x30, 0x20, 0x00, 0x01, 0x6E,
    0x00, 0x00, 0x00, 0x00, 0x2E, 0x1E, 0x00, 0x00, 0x14, 0x40, 0x24, 0x03, 0xB0, 0x22, 0x00, 0x00, 0x40, 0x00, 0x00, 0x11, 0x23, 0xF6, 0xE8, 0xE2,
    0xEB,
};

const std::uint8_t FGH_FRAME[] = {
    0xFF, 0xFB, 0x90, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xB4, 0x04, 0x51, 0x00, 0x06, 0xBA, 0xA8, 0x00, 0x00, 0xA0,
};

const std::uint8_t VBRI_FRAME[] = {
    0xFF, 0xFB, 0x90, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x56, 0x42, 0x52, 0x49, 0x00, 0x01, 0x02, 0x40, 0x00, 0x4B, 0x00, 0x00,
    0x10, 0x4A, 0x00, 0x00, 0x00, 0x0A,
};

const std::uint8_t FGH_BAD_CRC_FRAME[] = {
    0xFF, 0xFB, 0x90, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xB4, 0x04, 0x51, 0x00, 0x06, 0xBA, 0xA8, 0x00, 0x00, 0xA1,
};

std::vector<std::uint8_t> Mp3Frame(const std::uint8_t* prefix, std::size_t prefixSize, std::size_t frameSize) {
    std::vector<std::uint8_t> frame(frameSize, 0);
    std::memcpy(frame.data(), prefix, prefixSize);
    return frame;
}

bool OflParsesTo(const std::vector<std::uint8_t>& stream, std::uint32_t streamSize, std::uint32_t frames, std::uint32_t delay, std::uint32_t total, std::uint32_t type) {
    AjmDecMp3ParseFrame frame;
    std::memset(&frame, 0xFF, sizeof(frame));
    if (sceAjmDecMp3ParseFrame(stream.data(), streamSize, 1, &frame) != 0) return false;
    return frame.num_frames == frames && frame.encoder_delay == delay && frame.total_samples == total && frame.ofl_type == type;
}

std::vector<std::uint8_t> ProtectedMp3Frame(std::vector<std::uint8_t> frame, bool tagAfterCrc) {
    frame[1] &= 0xFE;
    if (tagAfterCrc) {
        const auto size = frame.size();
        frame.insert(frame.begin() + 4, {0xA5, 0x5A});
        frame.resize(size);
    } else {
        frame[4] = 0xA5;
        frame[5] = 0x5A;
    }
    return frame;
}

void TestMp3ParseFrameConsoleTags() {
    for (const char* tag : {"Xing", "Info"}) {
        std::vector<std::uint8_t> stream(417, 0);
        const std::uint8_t header[4] = {0xFF, 0xFB, 0x90, 0x04};
        std::memcpy(stream.data(), header, sizeof(header));
        std::memcpy(stream.data() + 36, tag, 4);
        stream[43] = 0x0F;
        stream[47] = 100;
        stream[50] = 0xC3;
        stream[51] = 0x50;
        Require(OflParsesTo(stream, 417, 100, 0, 0, 0));
        Require(ParsesTo(stream.data(), 417, 417, 2, 1152, 128000, 44100));
    }
    std::vector<std::uint8_t> vbri(417, 0);
    const std::uint8_t header[4] = {0xFF, 0xFB, 0x90, 0x04};
    std::memcpy(vbri.data(), header, sizeof(header));
    std::memcpy(vbri.data() + 36, "VBRI", 4);
    vbri[48] = 0xC3;
    vbri[49] = 0x50;
    Require(OflParsesTo(vbri, 417, 0, 0, 0, 2));
}
void TestMp3ParseOfl() {
    const auto stereo = Mp3Frame(LAME_MPEG1_STEREO_VBR, sizeof(LAME_MPEG1_STEREO_VBR), 417);
    Require(OflParsesTo(stereo, 417, 10, 1152 + 576 + 529, 10000, 1));
    Require(ParsesTo(stereo.data(), 417, 417, 2, 1152, 128000, 44100));
    Require(OflParsesTo(stereo, 48, 10, 0, 0, 0));
    Require(OflParsesTo(stereo, 46, 0, 0, 0, 0));
    auto fewFrames = stereo;
    fewFrames[47] = 1;
    Require(OflParsesTo(fewFrames, 417, 1, 1152 + 576 + 529, 0, 1));
    auto manyFrames = stereo;
    manyFrames[44] = manyFrames[45] = manyFrames[46] = manyFrames[47] = 0xFF;
    Require(OflParsesTo(manyFrames, 417, 0xFFFFFFFFu, 1152 + 576 + 529, 0xFFFFFFFFu, 1));
    const auto mono = Mp3Frame(LAME_MPEG1_MONO_CBR, sizeof(LAME_MPEG1_MONO_CBR), 576);
    Require(OflParsesTo(mono, 576, 10, 1152 + 576 + 529, 10000, 1));
    const auto mpeg2 = Mp3Frame(LAME_MPEG2_MONO_CBR, sizeof(LAME_MPEG2_MONO_CBR), 208);
    Require(OflParsesTo(mpeg2, 208, 20, 576 + 576 + 529, 10000, 1));

    const auto fgh = Mp3Frame(FGH_FRAME, sizeof(FGH_FRAME), 417);
    Require(OflParsesTo(fgh, 417, 0, 1105, 441000, 3));
    Require(OflParsesTo(Mp3Frame(FGH_BAD_CRC_FRAME, sizeof(FGH_BAD_CRC_FRAME), 417), 417, 0, 0, 0, 0));
    const auto marker = std::find(fgh.begin() + 36, fgh.end(), 0xB4u);
    Require(marker != fgh.end() && static_cast<std::size_t>(fgh.end() - marker) >= 10);
    std::vector<std::uint8_t> misleadingFgh(417, 0);
    std::copy_n(fgh.begin(), 4, misleadingFgh.begin());
    const auto markerOffset = static_cast<std::size_t>(marker - fgh.begin());
    std::copy_n(fgh.begin() + static_cast<std::ptrdiff_t>(markerOffset), 10, misleadingFgh.begin() + 36);
    misleadingFgh[45] ^= 0x01u;
    std::copy_n(fgh.begin() + static_cast<std::ptrdiff_t>(markerOffset), 10, misleadingFgh.begin() + 48);
    Require(OflParsesTo(misleadingFgh, 417, 0, 0, 0, 0));
    auto vbri = Mp3Frame(VBRI_FRAME, sizeof(VBRI_FRAME), 417);
    Require(OflParsesTo(vbri, 417, 0, 576, 0, 2));
    vbri.insert(vbri.end(), fgh.begin(), fgh.end());
    Require(OflParsesTo(vbri, 834, 0, 576 + 1105, 441000, 4));
    Require(OflParsesTo(vbri, 480, 0, 576, 0, 2));

    for (const bool tagAfterCrc : {false, true}) {
        const auto protectedStereo = ProtectedMp3Frame(stereo, tagAfterCrc);
        Require(OflParsesTo(protectedStereo, 417, 10, 1152 + 576 + 529, 10000, 1));
        const auto protectedMono = ProtectedMp3Frame(mono, tagAfterCrc);
        Require(OflParsesTo(protectedMono, 576, 10, 1152 + 576 + 529, 10000, 1));
        const auto protectedMpeg2 = ProtectedMp3Frame(mpeg2, tagAfterCrc);
        Require(OflParsesTo(protectedMpeg2, 208, 20, 576 + 576 + 529, 10000, 1));
    }
    auto protectedNonzeroSideInfo = ProtectedMp3Frame(stereo, true);
    protectedNonzeroSideInfo[8] = 0x00;
    protectedNonzeroSideInfo[9] = 0x10;
    std::move_backward(protectedNonzeroSideInfo.begin() + 38, protectedNonzeroSideInfo.end() - 2, protectedNonzeroSideInfo.end());
    protectedNonzeroSideInfo[38] = 0;
    protectedNonzeroSideInfo[39] = 0;
    Require(OflParsesTo(protectedNonzeroSideInfo, 417, 10, 1152 + 576 + 529, 10000, 1));
    const auto protectedFgh = ProtectedMp3Frame(fgh, true);
    Require(OflParsesTo(protectedFgh, 417, 0, 1105, 441000, 3));
    auto monoVbri = Mp3Frame(VBRI_FRAME, sizeof(VBRI_FRAME), 417);
    monoVbri[3] = 0xC4;
    Require(OflParsesTo(monoVbri, 417, 0, 576, 0, 2));
    for (const std::uint8_t version : {0xF3u, 0xE3u}) {
        for (const std::uint8_t mode : {0x04u, 0xC4u}) {
            auto otherVbri = Mp3Frame(VBRI_FRAME, sizeof(VBRI_FRAME), version == 0xF3 ? 208 : 417);
            otherVbri[1] = version;
            otherVbri[2] = 0x80;
            otherVbri[3] = mode;
            Require(OflParsesTo(otherVbri, static_cast<std::uint32_t>(otherVbri.size()), 0, 576, 0, 2));
        }
    }
    const auto protectedVbri = ProtectedMp3Frame(monoVbri, false);
    Require(OflParsesTo(protectedVbri, 417, 0, 576, 0, 2));
    auto monoVbriAndFgh = monoVbri;
    monoVbriAndFgh.insert(monoVbriAndFgh.end(), protectedFgh.begin(), protectedFgh.end());
    Require(OflParsesTo(monoVbriAndFgh, 834, 0, 576 + 1105, 441000, 4));
}

void TestMp3MetadataBounds() {
    const auto stereo = Mp3Frame(LAME_MPEG1_STEREO_VBR, sizeof(LAME_MPEG1_STEREO_VBR), 417);
    const auto protectedStereo = ProtectedMp3Frame(stereo, true);
    const auto protectedLame = ProtectedMp3Frame(stereo, false);
    auto vbri = Mp3Frame(VBRI_FRAME, sizeof(VBRI_FRAME), 417);
    vbri[3] = 0xC4;
    for (const auto& complete : {stereo, protectedStereo, protectedLame, vbri}) {
        for (std::size_t length = 0; length <= complete.size(); ++length) {
            const std::vector<std::uint8_t> prefix(complete.begin(), complete.begin() + length);
            AjmDecMp3ParseFrame frame{};
            const int result = sceAjmDecMp3ParseFrame(prefix.data(), static_cast<std::uint32_t>(prefix.size()), 1, &frame);
            Require(result == (length < 4 ? static_cast<int>(0x80930005) : 0));
            if (length >= 4) Require(frame.frame_size == 417);
        }
    }
    std::vector<std::uint8_t> chain;
    for (std::size_t i = 0; i < 4096; ++i) chain.insert(chain.end(), vbri.begin(), vbri.end());
    Require(OflParsesTo(chain, static_cast<std::uint32_t>(chain.size()), 0, 576, 0, 2));
}

struct GaplessDecode {
    std::uint32_t totalSamples;
    std::uint16_t skipSamples;
    std::uint16_t skippedSamples;
};

struct GaplessSideband {
    std::int32_t result;
    std::int32_t internalResult;
    std::uint32_t totalSamples;
    std::uint16_t skipSamples;
    std::uint16_t skippedSamples;
};

struct At9CodecInfoSideband {
    std::int32_t result;
    std::int32_t internalResult;
    std::uint32_t superframeSize;
    std::uint32_t framesInSuperframe;
    std::uint32_t nextFrameSize;
    std::uint32_t frameSamples;
};

void Submit(std::uint32_t context, const AjmBatchInfo& info) {
    std::uint32_t id = 0;
    AjmBatchError error{};
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
}

bool Refused(std::uint32_t context, const AjmBatchInfo& info) {
    std::uint32_t id = 0;
    AjmBatchError error{};
    try {
        static_cast<void>(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id));
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void AppendOpusLength(std::vector<std::uint8_t>& out, std::size_t length) {
    if (length < 252) {
        out.push_back(static_cast<std::uint8_t>(length));
        return;
    }
    out.push_back(static_cast<std::uint8_t>(252 + (length - 252) % 4));
    out.push_back(static_cast<std::uint8_t>((length - 252) / 4));
}

std::vector<std::uint8_t> SelfDelimited(const std::uint8_t* packet, std::size_t bytes) {
    const std::uint32_t code = packet[0] & 3u;
    Require(code <= 1);
    std::vector<std::uint8_t> out{packet[0]};
    AppendOpusLength(out, code == 0 ? bytes - 1 : (bytes - 1) / 2);
    out.insert(out.end(), packet + 1, packet + bytes);
    return out;
}

void TestOpusMultistreamFamily255(std::uint32_t context, const std::uint8_t* packets, int packetCount) {
    constexpr std::uint32_t streamChannels = 2;
    constexpr std::uint32_t channels = 2 * streamChannels;
    std::uint32_t reference = 0;
    std::uint32_t multi = 0;
    const std::uint32_t parameters[2][3] = {{streamChannels, 48000, 0}, {channels, 48000, 255}};
    std::uint32_t* instances[2] = {&reference, &multi};
    for (std::size_t index = 0; index < 2; ++index) {
        Require(sceAjmInstanceCreate(context, 24, 0, instances[index]) == 0);
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        std::int64_t initResult[2] = {-1, -1};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobInitialize(&info, *instances[index], parameters[index], sizeof(parameters[index]), initResult) == 0);
        Submit(context, info);
        Require(initResult[0] == 0);
    }
    std::size_t offset = 0;
    for (int packet = 0; packet < packetCount; ++packet) {
        const std::size_t bytes = packets[offset] | (std::size_t{packets[offset + 1]} << 8u);
        const std::uint8_t* data = packets + offset + 2;
        std::vector<std::uint8_t> joined = SelfDelimited(data, bytes);
        joined.insert(joined.end(), data, data + bytes);
        std::vector<std::uint8_t> framed{static_cast<std::uint8_t>(joined.size()), static_cast<std::uint8_t>(joined.size() >> 8u)};
        framed.insert(framed.end(), joined.begin(), joined.end());
        std::vector<std::int16_t> single(960 * streamChannels, 12345);
        std::vector<std::int16_t> both(960 * channels, -12345);
        DecodeSideband sideband{};
        RunDecode(context, reference, packets + offset, 2 + bytes, single.data(), single.size() * sizeof(std::int16_t), sideband);
        Require(sideband.result == 0 && static_cast<std::size_t>(sideband.inputConsumed) == 2 + bytes && sideband.outputWritten == 960 * streamChannels * 2);
        RunDecode(context, multi, framed.data(), framed.size(), both.data(), both.size() * sizeof(std::int16_t), sideband);
        Require(sideband.result == 0 && static_cast<std::size_t>(sideband.inputConsumed) == framed.size() && sideband.outputWritten == 960 * channels * 2);
        Require(sideband.totalDecodedSamples == static_cast<std::uint64_t>(packet + 1) * 960);
        for (std::size_t sample = 0; sample < 960; ++sample) {
            for (std::uint32_t channel = 0; channel < streamChannels; ++channel) {
                Require(both[sample * channels + channel] == single[sample * streamChannels + channel]);
                Require(both[sample * channels + streamChannels + channel] == single[sample * streamChannels + channel]);
            }
        }
        offset += 2 + bytes;
    }
    Require(sceAjmInstanceDestroy(context, reference) == 0);
    Require(sceAjmInstanceDestroy(context, multi) == 0);
}

void TestOpusMonoFamily255(std::uint32_t context) {
    std::uint32_t instances[2] = {};
    for (std::size_t index = 0; index < 2; ++index) {
        Require(sceAjmInstanceCreate(context, 24, 0, &instances[index]) == 0);
        const std::uint32_t parameters[3] = {1, 48000, index == 0 ? 0u : 255u};
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        std::int64_t initResult[2] = {-1, -1};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobInitialize(&info, instances[index], parameters, sizeof(parameters), initResult) == 0);
        Submit(context, info);
        Require(initResult[0] == 0);
    }
    std::size_t offset = 0;
    int peak = 0;
    for (int packet = 0; packet < 3; ++packet) {
        const std::size_t bytes = OPUS_STEREO[offset] | (std::size_t{OPUS_STEREO[offset + 1]} << 8u);
        std::vector<std::int16_t> pcm[2] = {std::vector<std::int16_t>(960, -12345), std::vector<std::int16_t>(960, -12345)};
        for (std::size_t index = 0; index < 2; ++index) {
            DecodeSideband sideband{};
            RunDecode(context, instances[index], OPUS_STEREO + offset, 2 + bytes, pcm[index].data(), pcm[index].size() * sizeof(std::int16_t), sideband);
            Require(sideband.result == 0 && static_cast<std::size_t>(sideband.inputConsumed) == 2 + bytes && sideband.outputWritten == 960 * 2);
            Require(sideband.totalDecodedSamples == static_cast<std::uint64_t>(packet + 1) * 960);
        }
        Require(pcm[0] == pcm[1]);
        if (packet > 0) {
            for (const std::int16_t sample : pcm[1]) peak = std::max(peak, std::abs(static_cast<int>(sample)));
        }
        offset += 2 + bytes;
    }
    Require(peak > 900 && peak < 1200);

    const std::uint32_t refusedParameters[1][3] = {{1, 48000, 2}};
    for (const auto& parameters : refusedParameters) {
        std::uint32_t instance = 0;
        Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0);
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        std::int64_t initResult[2] = {-1, -1};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), initResult) == 0);
        Require(Refused(context, info));
        Require(sceAjmInstanceDestroy(context, instance) == 0);
    }
    for (const std::uint32_t instance : instances) Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestDecodeSingle(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(0x40);
    std::vector<std::int16_t> pcm(1152 * 6);
    AjmBatchInfo info{};
    DecodeSideband sideband{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecodeSingle(&info, instance, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcm.size() * sizeof(std::int16_t), &sideband) == 0);
    Submit(context, info);
    Require(sideband.result == 0 && sideband.inputConsumed == 96 && sideband.outputWritten == 1152 * 2 && sideband.totalDecodedSamples == 1152);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestDecodeSplit(std::uint32_t context) {
    std::uint32_t whole = 0;
    std::uint32_t split = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &whole) == 0 && sceAjmInstanceCreate(context, 0, 0, &split) == 0);
    std::vector<std::int16_t> reference(1152);
    DecodeSideband expected{};
    RunDecode(context, whole, MP3_MONO, sizeof(MP3_MONO), reference.data(), reference.size() * sizeof(std::int16_t), expected);
    std::vector<std::int16_t> first(512);
    std::vector<std::int16_t> second(640);
    const AjmBuffer input{const_cast<std::uint8_t*>(MP3_MONO), sizeof(MP3_MONO)};
    const AjmBuffer outputs[2] = {{first.data(), first.size() * sizeof(std::int16_t)}, {second.data(), second.size() * sizeof(std::int16_t)}};
    std::vector<std::uint8_t> batch(0x100);
    AjmBatchInfo info{};
    DecodeSideband sideband{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecodeSplit(&info, split, &input, 1, outputs, 2, &sideband) == 0);
    Submit(context, info);
    Require(expected.result == 0 && sideband.result == 0 && sideband.inputConsumed == expected.inputConsumed && sideband.outputWritten == expected.outputWritten && sideband.totalDecodedSamples == expected.totalDecodedSamples);
    Require(std::equal(first.begin(), first.end(), reference.begin()) && std::equal(second.begin(), second.end(), reference.begin() + 512));
    Require(sceAjmInstanceDestroy(context, whole) == 0 && sceAjmInstanceDestroy(context, split) == 0);
}

void TestMp3DecodePacketsWithinOutput(std::uint32_t context) {
    constexpr std::size_t frameSamples = 1152;
    constexpr std::size_t packetBytes = 96;
    constexpr std::size_t packets = sizeof(MP3_MONO) / packetBytes;
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::int16_t> pcm(packets * frameSamples + 1, -12345);
    DecodeSideband first{};
    RunDecode(context, instance, MP3_MONO, sizeof(MP3_MONO), pcm.data(),
              (2 * frameSamples + 1) * sizeof(pcm[0]), first);
    Require(first.result == 0 && first.inputConsumed == 2 * packetBytes &&
            first.outputWritten == 2 * frameSamples * sizeof(pcm[0]) && pcm[2 * frameSamples] == -12345);
    DecodeSideband rest{};
    RunDecode(context, instance, MP3_MONO + first.inputConsumed, sizeof(MP3_MONO) - first.inputConsumed,
              pcm.data() + 2 * frameSamples, (pcm.size() - 2 * frameSamples) * sizeof(pcm[0]), rest);
    Require(rest.result == 0 && rest.inputConsumed == sizeof(MP3_MONO) - 2 * packetBytes &&
            rest.outputWritten == (packets - 2) * frameSamples * sizeof(pcm[0]) &&
            rest.totalDecodedSamples == packets * frameSamples && pcm.back() == -12345);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestGaplessDecode(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(4096);
    const GaplessDecode gapless{2000, 100, 0};
    AjmBatchInfo info{};
    std::int32_t setResult[2] = {-1, -1};
    GaplessSideband before{-1, -1, 0, 0, 0xffff};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetGaplessDecode(&info, instance, &gapless, 1, setResult) == 0);
    Require(sceAjmBatchJobGetGaplessDecode(&info, instance, &before) == 0);
    Submit(context, info);
    Require(setResult[0] == 0);
    Require(before.result == 0 && before.internalResult == 0 && before.totalSamples == 2000 && before.skipSamples == 100 && before.skippedSamples == 0);

    constexpr std::size_t packetBytes = 96;
    constexpr std::size_t firstSamples = 1152 - 100;
    constexpr std::size_t lastSamples = 2000 - firstSamples;
    constexpr std::int16_t untouched = -12345;
    std::array<std::int16_t, firstSamples + 1> pcm;
    pcm.fill(untouched);
    const auto decode = [&](std::size_t offset, std::size_t capacity) {
        DecodeSideband decoded{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobDecodeSingle(&info, instance, MP3_MONO + offset, packetBytes,
                                           pcm.data(), capacity * sizeof(pcm[0]), &decoded) == 0);
        Submit(context, info);
        return decoded;
    };

    const auto shortOutput = decode(0, firstSamples - 1);
    Require(shortOutput.result == 0x10 && shortOutput.inputConsumed == 0 &&
            shortOutput.outputWritten == 0 && shortOutput.totalDecodedSamples == 0);
    Require(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t sample) { return sample == untouched; }));

    const auto first = decode(0, firstSamples);
    Require(first.result == 0 && first.inputConsumed == packetBytes &&
            first.outputWritten == firstSamples * sizeof(pcm[0]) &&
            first.totalDecodedSamples == firstSamples && pcm[firstSamples] == untouched);
    GaplessSideband after{-1, -1, 0, 0, 0};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobGetGaplessDecode(&info, instance, &after) == 0);
    Submit(context, info);
    Require(after.result == 0 && after.skippedSamples == 100);

    pcm.fill(untouched);
    const auto last = decode(packetBytes, lastSamples);
    Require(last.result == 0 && last.inputConsumed == packetBytes &&
            last.outputWritten == lastSamples * sizeof(pcm[0]) &&
            last.totalDecodedSamples == 2000 && pcm[lastSamples] == untouched);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestCodecInfo(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    At9CodecInfoSideband early{-1, -1, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobGetCodecInfo(&info, instance, &early, sizeof(early)) == 0);
    Submit(context, info);
    Require(early.result == 1 && early.superframeSize == 0xaaaaaaaau);

    const std::uint8_t config[8] = {0xFE, 0x72, 0x1F, 0xF0};
    std::int32_t initResult[2] = {-1, -1};
    At9CodecInfoSideband codec{-1, -1, 0, 0, 0, 0};
    At9CodecInfoSideband bounded{-1, -1, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, config, sizeof(config), initResult) == 0);
    Require(sceAjmBatchJobGetCodecInfo(&info, instance, &codec, sizeof(codec)) == 0);
    Require(sceAjmBatchJobGetCodecInfo(&info, instance, &bounded, 2 * sizeof(std::int32_t)) == 0);
    Submit(context, info);
    Require(initResult[0] == 0);
    Require(codec.result == 0 && codec.internalResult == 0 && codec.superframeSize == 1024 && codec.framesInSuperframe == 4 && codec.nextFrameSize == 1024 && codec.frameSamples == 256);
    Require(bounded.result == 0 && bounded.superframeSize == 0xaaaaaaaau && bounded.frameSamples == 0xaaaaaaaau);

    constexpr std::uint64_t runGetCodecInfo = 1ull << 11;
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    std::uint8_t sideband[64] = {};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobRun(&info, instance, runGetCodecInfo | runMultipleFrames, nullptr, 0, nullptr, 0, sideband, sizeof(sideband)) == 0);
    Require(Refused(context, info));
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobGetCodecInfo(&info, instance, sideband, sizeof(sideband)) == 0);
    Require(Refused(context, info));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestDtsEncoderJobGuard(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, AJM_CODEC_DTS_ENCODER, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int32_t result = -1;
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobClearContext(&info, instance, &result) == 0);
    Require(Refused(context, info));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

struct FormatSideband {
    std::int32_t result;
    std::int32_t internalResult;
    std::uint32_t numChannels;
    std::uint32_t channelMask;
    std::uint32_t sampleRate;
    std::uint32_t sampleEncoding;
    std::uint32_t bitrate;
    std::uint32_t reserved;
};

void TestGetInfo(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    FormatSideband early{-1, -1, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobGetInfo(&info, instance, &early) == 0);
    Submit(context, info);
    Require(early.result == 1 && early.numChannels == 0xaaaaaaaau && early.sampleRate == 0xaaaaaaaau);

    const std::uint8_t config[8] = {0xFE, 0x72, 0x1F, 0xF0};
    std::int32_t initResult[2] = {-1, -1};
    FormatSideband at9{-1, -1, 0, 0, 0, 0xaaaaaaaau, 0, 0xaaaaaaaau};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, config, sizeof(config), initResult) == 0);
    Require(sceAjmBatchJobGetInfo(&info, instance, &at9) == 0);
    Submit(context, info);
    Require(initResult[0] == 0);
    Require(at9.result == 0 && at9.internalResult == 0 && at9.numChannels == 2 && at9.channelMask == 0x3 && at9.sampleRate == 48000 && at9.sampleEncoding == 0 && at9.bitrate == 1024 * 8 * 48000 / (4 * 256) && at9.reserved == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::int16_t> pcm(1152);
    DecodeSideband decoded{};
    FormatSideband mp3{-1, -1, 0, 0, 0, 0xaaaaaaaau, 0, 0xaaaaaaaau};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecodeSingle(&info, instance, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcm.size() * sizeof(std::int16_t), &decoded) == 0);
    Require(sceAjmBatchJobGetInfo(&info, instance, &mp3) == 0);
    Submit(context, info);
    Require(decoded.result == 0 && decoded.inputConsumed == 96);
    Require(mp3.result == 0 && mp3.internalResult == 0 && mp3.numChannels == 1 && mp3.channelMask == 0x4 && mp3.sampleRate == 48000 && mp3.sampleEncoding == 0 && mp3.bitrate == 32000 && mp3.reserved == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestGetStatistics(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::vector<std::uint8_t> statistics(32, 0xaa);
    FormatSideband format{-1, -1, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau, 0xaaaaaaaau};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobGetStatistics(&info, 1.0f, statistics.data()) == 0);
    Require(sceAjmBatchJobGetInfo(&info, instance, &format) == 0);
    Submit(context, info);
    Require(std::all_of(statistics.begin(), statistics.begin() + 24, [](std::uint8_t value) { return value == 0; }));
    Require(std::all_of(statistics.begin() + 24, statistics.end(), [](std::uint8_t value) { return value == 0xaa; }));
    Require(format.result == 1 && format.numChannels == 0xaaaaaaaau);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

std::string BatchFailure(std::uint32_t context, const AjmBatchInfo& info) {
    std::uint32_t id = 0;
    AjmBatchError error{};
    try {
        static_cast<void>(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id));
    } catch (const std::runtime_error& failure) {
        return failure.what();
    }
    return {};
}

void TestJobBuffersUnmapped(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0);
    const std::uint32_t parameters[3] = {2, 48000, 0};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t initResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), initResult) == 0);
    Submit(context, info);
    Require(initResult[0] == 0);
    auto* unmapped = reinterpret_cast<std::uint8_t*>(std::uintptr_t{0x10});
    std::vector<std::int16_t> pcm(960 * 2);
    const std::size_t pcmBytes = pcm.size() * sizeof(std::int16_t);
    DecodeSideband sideband{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, unmapped, 64, pcm.data(), pcmBytes, &sideband) == 0);
    Require(BatchFailure(context, info) == "AJM job input is unreadable");
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, nullptr, 64, pcm.data(), pcmBytes, &sideband) == 0);
    Require(BatchFailure(context, info) == "AJM job input is unreadable");
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, OPUS_STEREO, sizeof(OPUS_STEREO), unmapped, pcmBytes, &sideband) == 0);
    Require(BatchFailure(context, info) == "AJM job output buffer is unwritable");
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, OPUS_STEREO, sizeof(OPUS_STEREO), pcm.data(), pcmBytes, reinterpret_cast<DecodeSideband*>(unmapped)) == 0);
    Require(BatchFailure(context, info) == "AJM job sideband is unwritable");
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    std::uint32_t mp3 = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &mp3) == 0);
    std::vector<std::int16_t> mp3Pcm(1152 * 2);
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecodeSingle(&info, mp3, unmapped, sizeof(MP3_MONO), mp3Pcm.data(), mp3Pcm.size() * sizeof(std::int16_t), &sideband) == 0);
    Require(BatchFailure(context, info) == "AJM job input is unreadable");
    Require(sceAjmInstanceDestroy(context, mp3) == 0);

    std::uint32_t at9 = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &at9) == 0);
    const std::uint8_t config[8] = {0xFE, 0x72, 0x1F, 0xF0};
    std::int32_t at9Init[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, at9, config, sizeof(config), at9Init) == 0);
    Submit(context, info);
    Require(at9Init[0] == 0);
    std::vector<std::int16_t> at9Pcm(4096 * 2);
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecode(&info, at9, unmapped, 4096, at9Pcm.data(), at9Pcm.size() * sizeof(std::int16_t), &sideband) == 0);
    Require(BatchFailure(context, info) == "AJM job input is unreadable");
    Require(sceAjmInstanceDestroy(context, at9) == 0);
}

void TestBatchBounds(std::uint32_t context) {
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    std::vector<std::uint8_t> storage(128);
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(storage.data(), storage.size(), &info) == 0);
    Require(sceAjmBatchInitialize(nullptr, storage.size(), &info) == invalidParameter);
    Require(sceAjmBatchInitialize(storage.data(), storage.size(), nullptr) == invalidParameter);
    errno = 71;
    Require(sceAjmBatchInitialize(storage.data(), storage.size(), reinterpret_cast<AjmBatchInfo*>(0x10)) == invalidParameter);
    Require(errno == 71);
    const std::uint32_t parameters[3] = {2, 48000, 0};
    std::int32_t result[2] = {-1, -1};
    Require(sceAjmBatchJobInitialize(&info, 0, parameters, sizeof(parameters), result) == 0);
    const auto completeBytes = info.offset;
#ifdef _WIN32
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const std::size_t pageSize = system.dwPageSize;
    auto* pages = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD oldProtection = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &oldProtection) != 0);
#else
    const long hostPageSize = sysconf(_SC_PAGESIZE);
    Require(hostPageSize > 0);
    const std::size_t pageSize = static_cast<std::size_t>(hostPageSize);
    auto* pages = static_cast<std::uint8_t*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
    Require(completeBytes < pageSize);
    for (std::size_t bytes = 1; bytes < completeBytes; ++bytes) {
        auto* truncated = pages + pageSize - bytes;
        std::memcpy(truncated, storage.data(), bytes);
        AjmBatchInfo partial{truncated, bytes, bytes};
        std::uint32_t batch = 0xdeadbeef;
        bool threw = false;
        try {
            sceAjmBatchStart(context, &partial, SCE_AJM_PRIORITY_MIN, nullptr, &batch);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw && batch == 0xdeadbeef && result[0] == -1 && result[1] == -1);
    }
    for (std::uint8_t value : {std::uint8_t{0}, std::uint8_t{0xff}}) {
        std::fill(storage.begin(), storage.end(), value);
        std::uint32_t batch = 0xdeadbeef;
        bool threw = false;
        try {
            sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, nullptr, &batch);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw && batch == 0xdeadbeef && result[0] == -1 && result[1] == -1);
    }
    std::uint32_t batch = 0xdeadbeef;
    AjmBatchInfo invalid{pages + pageSize, 1, 0};
    Require(sceAjmBatchStart(context, &invalid, SCE_AJM_PRIORITY_MIN, nullptr, &batch) == invalidParameter);
    invalid = {nullptr, 1, 1};
    Require(sceAjmBatchStart(context, &invalid, SCE_AJM_PRIORITY_MIN, nullptr, &batch) == invalidParameter);
    Require(batch == 0xdeadbeef);
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, 2 * pageSize) == 0);
#endif
}

void TestBatchJobCountRange(std::uint32_t context) {
    (void)context;
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    std::vector<std::uint8_t> storage(256);
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(storage.data(), storage.size(), &info) == 0);
    const AjmBuffer buffer{storage.data(), 16};
    const std::size_t wrapped = (std::size_t{1} << 32) + 1;
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, &buffer, wrapped, &buffer, 1, nullptr, 0) == invalidParameter);
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, &buffer, 1, &buffer, wrapped, nullptr, 0) == invalidParameter);
    Require(info.offset == 0);
}

void TestBatchJobRunSplitChecks() {
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    constexpr int outOfResources = static_cast<int>(0x80930007);
    constexpr int jobCreation = static_cast<int>(0x80930012);
    std::vector<std::uint8_t> storage(256);
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(storage.data(), storage.size(), &info) == 0);
    const AjmBuffer buffer{storage.data(), 16};
    const AjmBuffer five[5]{buffer, buffer, buffer, buffer, buffer};
    std::int64_t result = -1;
    const std::size_t wrapped = (std::size_t{1} << 32) + 1;
    Require(sceAjmBatchJobRunSplit(nullptr, 0, 0, &buffer, 1, &buffer, 1, &result, sizeof(result)) == invalidParameter);
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, &buffer, 1, &buffer, 1, &result, 7) == invalidParameter);
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, nullptr, 0, nullptr, 0, nullptr, 0) == invalidParameter);
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, nullptr, 1, &buffer, 1, &result, sizeof(result)) == invalidParameter);
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, &buffer, 1, nullptr, 1, &result, sizeof(result)) == invalidParameter);
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, nullptr, 1, nullptr, 0, nullptr, 0) == invalidParameter);
    Require(info.offset == 0);
    const auto refusedFor = [&](std::size_t inputs, std::size_t outputs) {
        AjmBatchInfo fresh{};
        Require(sceAjmBatchInitialize(storage.data(), storage.size(), &fresh) == 0);
        return sceAjmBatchJobRunSplit(&fresh, 0, 0, &buffer, inputs, &buffer, outputs, &result, sizeof(result)) == jobCreation && fresh.offset == 0x20 + (inputs + outputs) * 16;
    };
    Require(refusedFor(wrapped, 1) && refusedFor(1, wrapped) && refusedFor(300, 0) && refusedFor(15, 0));
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, &buffer, 1, &buffer, 1, &result, sizeof(result)) == 0 && info.offset == 64);
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, five, 5, five, 5, &result, sizeof(result)) == 0 && info.offset == storage.size());
    Require(sceAjmBatchJobRunSplit(&info, 0, 0, nullptr, 0, nullptr, 0, &result, sizeof(result)) == jobCreation && info.offset == storage.size() + 0x20);
    Require(sceAjmBatchJobClearContext(&info, 0, &result) == outOfResources && info.offset == storage.size() + 0x20);
}

void TestBatchStartPriority(std::uint32_t context) {
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    constexpr int invalidPriority = static_cast<int>(0x8093000E);
    std::vector<std::uint8_t> storage(256);
    AjmBatchInfo info{};
    std::uint8_t statistics[24]{};
    Require(sceAjmBatchInitialize(storage.data(), storage.size(), &info) == 0);
    Require(sceAjmBatchJobGetStatistics(&info, 1.0f, statistics) == 0);
    for (const int priority : {9, 10, 19, 20, 100, 101, -1, std::numeric_limits<int>::max()}) {
        AjmBatchError error{};
        std::uint32_t id = 0xdeadbeefu;
        const int result = sceAjmBatchStart(context, &info, priority, &error, &id);
        if (priority >= SCE_AJM_PRIORITY_MIN && priority <= SCE_AJM_PRIORITY_MAX) {
            Require(result == 0 && id != 0xdeadbeefu);
            Require(sceAjmBatchWait(context, id, 0, &error) == 0);
        } else {
            Require(result == invalidPriority);
            Require(error.error_code == 0 && error.job_addr == nullptr && error.cmd_offset == 0 && error.job_ra == nullptr);
        }
    }
    AjmBatchInfo empty{};
    AjmBatchError error{};
    std::uint32_t id = 0xdeadbeefu;
    Require(sceAjmBatchInitialize(storage.data(), storage.size(), &empty) == 0);
    Require(sceAjmBatchStart(context, &empty, 0, &error, &id) == invalidParameter);
    Require(id == 0xdeadbeefu && error.error_code == 0);
}

void TestBatchWaitRelease(std::uint32_t context) {
    constexpr int invalidBatch = static_cast<int>(0x80930004);
    std::vector<std::uint8_t> batch(64);
    AjmBatchInfo info{};
    AjmBatchError error{};
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::uint8_t statistics[24]{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobGetStatistics(&info, 1.0f, statistics) == 0);
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &first) == 0);
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &second) == 0 && second != first);
    Require(sceAjmBatchWait(context, second, 0, &error) == 0);
    Require(sceAjmBatchWait(context, first, 0, &error) == 0);
    Require(sceAjmBatchWait(context, first, 0, &error) == invalidBatch);
    Require(sceAjmBatchWait(context, second, 0, &error) == invalidBatch);
    Require(sceAjmBatchWait(context, 0, 0, &error) == invalidBatch);
    Require(sceAjmBatchWait(context, second + 1, 0, &error) == invalidBatch);
}

void TestBatchCancel(std::uint32_t context) {
    constexpr int invalidContext = static_cast<int>(0x80930002);
    constexpr int invalidBatch = static_cast<int>(0x80930004);
    std::vector<std::uint8_t> batch(64);
    AjmBatchInfo info{};
    AjmBatchError error{};
    std::uint32_t id = 0;
    std::uint8_t statistics[24]{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobGetStatistics(&info, 1.0f, statistics) == 0);
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &id) == 0);
    Require(sceAjmBatchCancel(context, id) == 0);
    Require(sceAjmBatchCancel(context, id) == 0);
    Require(sceAjmBatchCancel(0, id) == invalidContext);
    Require(sceAjmBatchCancel(context + 1, id) == invalidContext);
    Require(sceAjmBatchWait(context, id, 0, &error) == 0);
    Require(sceAjmBatchCancel(context, id) == invalidBatch);
    Require(sceAjmBatchCancel(context, 0) == invalidBatch);
    Require(sceAjmBatchCancel(context, id + 1) == invalidBatch);
}

void TestModuleRegistration() {
    constexpr int invalidContext = static_cast<int>(0x80930002);
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    constexpr int alreadyRegistered = static_cast<int>(0x80930009);
    constexpr int notRegistered = static_cast<int>(0x8093000A);
    constexpr int busy = static_cast<int>(0x8093000D);
    std::uint32_t context = 0;
    Require(sceAjmInitialize(0, &context) == 0);
    std::uint32_t untouched = 0xfeedu;
    Require(sceAjmInstanceCreate(context, 1, 0, &untouched) == notRegistered && untouched == 0xfeedu);
    Require(sceAjmInstanceCreate(context, 2, 0, &untouched) == notRegistered && untouched == 0xfeedu);
    Require(sceAjmModuleUnregister(context, 2) == notRegistered);
    Require(sceAjmModuleRegister(context, 1, 1) == invalidParameter);
    Require(sceAjmModuleRegister(context, 1, 0) == 0);
    Require(sceAjmModuleRegister(context, 1, 0) == alreadyRegistered);
    std::uint32_t first = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &first) == 0);
    Require(sceAjmModuleUnregister(context, 1) == busy);
    std::uint32_t second = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &second) == 0);
    Require(sceAjmInstanceDestroy(context, second) == 0);
    Require(sceAjmInstanceDestroy(context, first) == 0);
    Require(sceAjmModuleUnregister(context, 1) == 0);
    Require(sceAjmModuleUnregister(context, 1) == notRegistered);
    Require(sceAjmInstanceCreate(context, 1, 0, &untouched) == notRegistered && untouched == 0xfeedu);
    for (std::uint32_t codec = 0; codec <= 24; ++codec) {
        const bool known = codec <= 4 || (codec >= 12 && codec <= 14) || codec >= 22;
        Require(sceAjmModuleRegister(context, codec, 0) == (known ? 0 : invalidParameter));
        Require(sceAjmModuleUnregister(context, codec) == (known ? 0 : invalidParameter));
    }
    for (const std::uint32_t codec : {25u, 31u, 32u, 99u, 0xffffffffu}) {
        Require(sceAjmModuleRegister(context, codec, 0) == invalidParameter);
        Require(sceAjmModuleUnregister(context, codec) == invalidParameter);
    }
    std::uint32_t other = 0;
    Require(sceAjmInitialize(0, &other) == 0);
    Require(sceAjmModuleRegister(context, 1, 0) == 0);
    Require(sceAjmInstanceCreate(other, 1, 0, &untouched) == notRegistered && untouched == 0xfeedu);
    Require(sceAjmModuleRegister(other, 1, 0) == 0);
    Require(sceAjmModuleUnregister(other, 1) == 0);
    Require(sceAjmModuleRegister(0, 1, 0) == invalidContext);
    Require(sceAjmModuleRegister(0xffffffffu, 1, 0) == invalidContext);
    Require(sceAjmModuleUnregister(0, 1) == invalidContext);
    Require(sceAjmModuleUnregister(0xffffffffu, 1) == invalidContext);
    Require(sceAjmInstanceCreate(context, 1, 0, &first) == 0);
    Require(sceAjmFinalize(other) == 0);
    Require(sceAjmFinalize(context) == 0);
}

void TestInstanceContextOwnership(std::uint32_t context) {
    constexpr int invalidContext = static_cast<int>(0x80930002);
    constexpr int invalidInstance = static_cast<int>(0x80930003);
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    constexpr int invalidFlags = static_cast<int>(0x8093000C);
    std::uint32_t untouched = 0xfeedu;
    Require(sceAjmInstanceCreate(0, 24, 0, &untouched) == invalidContext);
    Require(untouched == 0xfeedu);
    Require(sceAjmInstanceCreate(0xffffffffu, 24, 0, &untouched) == invalidContext);
    Require(untouched == 0xfeedu);
    Require(sceAjmInstanceCreate(0, 24, 0, nullptr) == invalidParameter);
    Require(sceAjmInstanceCreate(context, 24, 0, nullptr) == invalidParameter);
    for (const std::uint64_t flags : {0x180ull, 0x2000ull, 0x4000ull, 1ull << 60}) {
        Require(sceAjmInstanceCreate(context, 24, flags, &untouched) == invalidFlags);
        Require(sceAjmInstanceCreate(0, 24, flags, &untouched) == invalidFlags);
        Require(sceAjmInstanceCreate(context, 24, flags, nullptr) == invalidParameter);
    }
    Require(untouched == 0xfeedu);
    for (const std::uint32_t codec : {32u, 0xffffffffu}) {
        Require(sceAjmInstanceCreate(context, codec, 0x180, &untouched) == invalidFlags);
        Require(sceAjmInstanceCreate(0, codec, 0x180, &untouched) == invalidFlags);
        Require(sceAjmInstanceCreate(0, codec, 0, &untouched) == invalidContext);
        Require(sceAjmInstanceCreate(0xffffffffu, codec, 0, &untouched) == invalidContext);
        Require(sceAjmInstanceCreate(context, codec, 0x180, nullptr) == invalidParameter);
    }
    Require(untouched == 0xfeedu);
    errno = 71;
    Require(sceAjmInstanceCreate(context, 24, 0, reinterpret_cast<uint32_t*>(0x10)) == invalidParameter);
    Require(errno == 71);
    std::uint32_t other = 0;
    Require(sceAjmInitialize(0, &other) == 0 && other != context);
    Require(sceAjmModuleRegister(other, 24, 0) == 0);
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &first) == 0);
    Require(sceAjmInstanceCreate(other, 24, 0, &second) == 0);
    Require(sceAjmInstanceDestroy(0, first) == invalidContext);
    Require(sceAjmInstanceDestroy(0xffffffffu, first) == invalidContext);
    Require(sceAjmInstanceDestroy(other, first) == invalidInstance);
    Require(sceAjmInstanceDestroy(context, second) == invalidInstance);
    Require(sceAjmInstanceDestroy(context, 0) == invalidInstance);
    Require(sceAjmInstanceDestroy(other, 0xffffffffu) == invalidInstance);
    Require(sceAjmInstanceDestroy(context, first) == 0);
    Require(sceAjmInstanceDestroy(context, first) == invalidInstance);
    Require(sceAjmInstanceDestroy(other, second) == 0);
    Require(sceAjmInstanceDestroy(other, second) == invalidInstance);
    Require(sceAjmFinalize(other) == 0);
}

void TestBatchContextOwnership(std::uint32_t context) {
    constexpr int invalidContext = static_cast<int>(0x80930002);
    constexpr int invalidBatch = static_cast<int>(0x80930004);
    std::uint32_t other = 0;
    Require(sceAjmInitialize(0, &other) == 0 && other != context);
    std::uint32_t lowValue = 0;
    Require(sceAjmInitialize(0x20, &lowValue) == 0 && lowValue != other && lowValue != context);
    std::uint32_t highHalf = 0;
    Require(sceAjmInitialize(0x300000000, &highHalf) == 0 && highHalf != lowValue && highHalf != other && highHalf != context);
    std::vector<std::uint8_t> storage(256);
    AjmBatchInfo info{};
    std::uint8_t statistics[24]{};
    Require(sceAjmBatchInitialize(storage.data(), storage.size(), &info) == 0);
    Require(sceAjmBatchJobGetStatistics(&info, 1.0f, statistics) == 0);
    AjmBatchError error{};
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &first) == 0);
    Require(sceAjmBatchStart(other, &info, SCE_AJM_PRIORITY_MIN, &error, &second) == 0);
    Require(sceAjmBatchCancel(other, first) == invalidBatch);
    Require(sceAjmBatchWait(other, first, 0, &error) == invalidBatch);
    Require(sceAjmBatchCancel(context, second) == invalidBatch);
    Require(sceAjmBatchWait(context, second, 0, &error) == invalidBatch);
    Require(sceAjmBatchWait(0, first, 0, &error) == invalidContext);
    Require(sceAjmBatchWait(highHalf + 1, first, 0, &error) == invalidContext);
    Require(sceAjmBatchCancel(context, first) == 0);
    Require(sceAjmBatchWait(context, first, 0, &error) == 0);
    Require(sceAjmBatchWait(other, second, 0, &error) == 0);
    Require(sceAjmBatchWait(context, first, 0, &error) == invalidBatch);
    Require(sceAjmBatchWait(other, second, 0, &error) == invalidBatch);
    std::uint32_t untouched = 0xfeedu;
    Require(sceAjmBatchStart(0, &info, SCE_AJM_PRIORITY_MIN, &error, &untouched) == invalidContext);
    Require(sceAjmBatchStart(highHalf + 1, &info, SCE_AJM_PRIORITY_MIN, &error, &untouched) == invalidContext);
    Require(untouched == 0xfeedu);
    Require(sceAjmFinalize(other) == 0);
    Require(sceAjmFinalize(lowValue) == 0);
    Require(sceAjmFinalize(highHalf) == 0);
}

constexpr std::uint64_t CONTROL_RESET = 1ull << 13;
constexpr std::uint64_t CONTROL_INITIALIZE = 1ull << 14;
constexpr std::uint64_t SIDEBAND_GAPLESS_DECODE = 1ull << 45;
constexpr std::uint64_t SIDEBAND_FORMAT = 1ull << 46;
constexpr std::uint64_t CONTROL_START = CONTROL_RESET | CONTROL_INITIALIZE | SIDEBAND_GAPLESS_DECODE;

struct At9Control {
    GaplessDecode gapless;
    std::uint8_t config[4];
    std::uint32_t reserved;
};

struct OpusControl {
    GaplessDecode gapless;
    std::uint32_t channels;
    std::uint32_t sampleRate;
    std::uint32_t third;
};

void RunControl(std::uint32_t context, std::uint32_t instance, std::uint64_t flags, const void* input, std::size_t inputSize, std::int32_t* result) {
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, flags, input, inputSize, result, 2 * sizeof(std::int32_t)) == 0);
    Submit(context, info);
}

void TestMp3InitializeRestartsStream(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(4096);
    const GaplessDecode gapless{2000, 100, 0};
    AjmBatchInfo info{};
    std::int32_t result[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetGaplessDecode(&info, instance, &gapless, 1, result) == 0);
    Submit(context, info);
    Require(result[0] == 0);

    const auto decodeStream = [&] {
        std::vector<std::int16_t> pcm;
        for (std::size_t offset = 0; offset < 2 * 96; offset += 96) {
            std::vector<std::int16_t> frame(1152);
            DecodeSideband decoded{};
            RunDecode(context, instance, MP3_MONO + offset, 96, frame.data(), frame.size() * sizeof(frame[0]), decoded);
            Require(decoded.result == 0 && decoded.inputConsumed == 96);
            pcm.insert(pcm.end(), frame.begin(), frame.begin() + decoded.outputWritten / static_cast<std::int32_t>(sizeof(frame[0])));
            Require(decoded.totalDecodedSamples == pcm.size());
        }
        return pcm;
    };

    const auto first = decodeStream();
    Require(first.size() == 2000);

    result[0] = -1;
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, nullptr, 0, result) == 0);
    Submit(context, info);
    Require(result[0] == 0);
    Require(decodeStream() == first);

    result[0] = -1;
    RunControl(context, instance, CONTROL_INITIALIZE, nullptr, 0, result);
    Require(result[0] == 0);
    Require(decodeStream() == first);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}


struct SyntheticAt9Channel {
    std::uint8_t header;
    std::uint8_t fill;
    std::size_t blockBytes;
};

std::vector<std::uint8_t> SyntheticAt9Block(const SyntheticAt9Channel& channel, std::uint32_t frame) {
    std::vector<std::uint8_t> block(channel.blockBytes, channel.fill);
    block[0] = frame == 0 ? channel.header : static_cast<std::uint8_t>(channel.header | 0x80u);
    return block;
}

std::vector<std::int16_t> DecodeAt9Superframe(std::uint32_t context, const std::uint8_t (&config)[4], const std::vector<std::uint8_t>& superframe, std::size_t channels) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    constexpr std::uint64_t sidebandStream = 1ull << 47;
    std::vector<std::uint8_t> batch(4096);
    std::vector<std::int16_t> pcm(1024 * channels);
    std::int32_t initResult[2] = {-1, -1};
    struct {
        DecodeSideband stream;
        std::uint32_t frames;
        std::uint32_t reserved;
    } decoded{};
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, config, sizeof(config), initResult) == 0);
    Require(sceAjmBatchJobRun(&info, instance, sidebandStream | runMultipleFrames, superframe.data(), superframe.size(), pcm.data(), pcm.size() * sizeof(std::int16_t), &decoded, sizeof(decoded)) == 0);
    Submit(context, info);
    Require(initResult[0] == 0);
    Require(decoded.stream.result == 0x18 && static_cast<std::size_t>(decoded.stream.inputConsumed) == superframe.size());
    Require(static_cast<std::size_t>(decoded.stream.outputWritten) == pcm.size() * sizeof(std::int16_t) && decoded.stream.totalDecodedSamples == 1024 && decoded.frames == 4);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
    return pcm;
}

void TestAt9DecodeSingle(std::uint32_t context) {
    const std::uint8_t config[4] = {0xFE, 0x70, 0x0B, 0xF0};
    std::vector<std::uint8_t> stream;
    for (std::uint32_t frame = 0; frame < 4; ++frame) {
        const auto block = SyntheticAt9Block({0x00, 0xA5, 27}, frame);
        stream.insert(stream.end(), block.begin(), block.end());
    }
    stream.resize(384, 0x01);
    const auto reference = DecodeAt9Superframe(context, config, stream, 1);
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int32_t initResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, config, sizeof(config), initResult) == 0);
    Submit(context, info);
    Require(initResult[0] == 0);
    std::size_t offset = 0;
    for (std::size_t sample = 0; sample < reference.size(); sample += 256) {
        std::array<std::int16_t, 1024> pcm;
        pcm.fill(12345);
        DecodeSideband decoded{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobDecodeSingle(&info, instance, stream.data() + offset, stream.size() - offset, pcm.data(), sizeof(pcm), &decoded) == 0);
        Submit(context, info);
        if (decoded.outputWritten != 256 * 2) {
            std::fprintf(stderr, "ATRAC9 DecodeSingle wrote %d bytes, expected one 512-byte frame\n", decoded.outputWritten);
            std::abort();
        }
        Require(decoded.result == 0 && decoded.totalDecodedSamples == sample + 256);
        Require(decoded.inputConsumed > 0 && static_cast<std::size_t>(decoded.inputConsumed) <= stream.size() - offset);
        offset += decoded.inputConsumed;
        Require(std::equal(pcm.begin(), pcm.begin() + 256, reference.begin() + sample));
        Require(std::all_of(pcm.begin() + 256, pcm.end(), [](std::int16_t value) { return value == 12345; }));
    }
    Require(offset == stream.size());
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestMultichannelAt9(std::uint32_t context) {
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    const std::uint8_t thirdOrder[4] = {0x30, 0x73, 0xC1, 0x7E};
    AjmDecAt9ConfigDataInfo parsed{};
    Require(sceAjmDecAt9ParseConfigData(thirdOrder, &parsed) == 0);
    Require(parsed.channels == 16 && parsed.sample_rate == 48000 && parsed.frame_samples_per_channel == 256);
    Require(parsed.superframe_samples_per_channel == 1024 && parsed.superframe_size == 6144);
    const std::uint8_t validationBitSet[4] = {0x30, 0x73, 0xE1, 0x7E};
    Require(sceAjmDecAt9ParseConfigData(validationBitSet, &parsed) == invalidParameter);

    const SyntheticAt9Channel channels[2] = {{0x00, 0xA5, 27}, {0x01, 0x0E, 22}};
    const std::uint8_t mono[4] = {0xFE, 0x70, 0x0B, 0xF0};
    std::vector<std::int16_t> reference[2];
    for (std::size_t channel = 0; channel < 2; ++channel) {
        std::vector<std::uint8_t> superframe;
        for (std::uint32_t frame = 0; frame < 4; ++frame) {
            const auto block = SyntheticAt9Block(channels[channel], frame);
            superframe.insert(superframe.end(), block.begin(), block.end());
        }
        superframe.resize(384, 0x01);
        reference[channel] = DecodeAt9Superframe(context, mono, superframe, 1);
    }

    const std::uint8_t stereoAmbisonic[4] = {0x30, 0x70, 0x41, 0x7E};
    std::vector<std::uint8_t> superframe;
    for (std::uint32_t frame = 0; frame < 4; ++frame) {
        for (const auto& channel : channels) {
            auto block = SyntheticAt9Block(channel, frame);
            if (frame == 3) block.resize(384 - 3 * channel.blockBytes, 0x01);
            superframe.insert(superframe.end(), block.begin(), block.end());
        }
    }
    Require(superframe.size() == 768);
    const auto decoded = DecodeAt9Superframe(context, stereoAmbisonic, superframe, 2);
    bool audible = false;
    for (std::size_t sample = 0; sample < 1024; ++sample) {
        Require(decoded[sample * 2] == reference[0][sample] && decoded[sample * 2 + 1] == reference[1][sample]);
        audible = audible || reference[0][sample] != 0 || reference[1][sample] != 0;
    }
    Require(audible);
}

void TestControlAt9(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    std::vector<std::uint8_t> batch(4096);
    const At9Control start{{2000, 100, 0}, {0xFE, 0x72, 0x1F, 0xF0}, 0xDEADBEEFu};
    std::int32_t result[4] = {-1, -1, -1, -1};
    At9CodecInfoSideband codec{-1, -1, 0, 0, 0, 0};
    GaplessSideband gapless{-1, -1, 0, 0, 0xffff};
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, CONTROL_START, &start, sizeof(start), result, 2 * sizeof(std::int32_t)) == 0);
    Require(sceAjmBatchJobGetCodecInfo(&info, instance, &codec, sizeof(codec)) == 0);
    Require(sceAjmBatchJobGetGaplessDecode(&info, instance, &gapless) == 0);
    Submit(context, info);
    Require(result[0] == 0 && result[1] == 0 && result[2] == -1 && result[3] == -1);
    Require(codec.result == 0 && codec.superframeSize == 1024 && codec.framesInSuperframe == 4 && codec.nextFrameSize == 1024 && codec.frameSamples == 256);
    Require(gapless.result == 0 && gapless.totalSamples == 2000 && gapless.skipSamples == 100 && gapless.skippedSamples == 0);

    At9Control broken = start;
    broken.config[0] = 0xFD;
    At9CodecInfoSideband uninitialized{-1, -1, 0, 0, 0, 0};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, CONTROL_START, &broken, sizeof(broken), result, 2 * sizeof(std::int32_t)) == 0);
    Require(sceAjmBatchJobGetCodecInfo(&info, instance, &uninitialized, sizeof(uninitialized)) == 0);
    Submit(context, info);
    Require(result[0] == 4 && uninitialized.result == 1);

    result[0] = -1;
    RunControl(context, instance, CONTROL_INITIALIZE, start.config, sizeof(start) - sizeof(start.gapless), result);
    Require(result[0] == 0);

    result[0] = -1;
    RunControl(context, instance, CONTROL_INITIALIZE, &start, sizeof(start), result);
    Require(result[0] == 4);

    result[0] = -1;
    RunControl(context, instance, CONTROL_INITIALIZE, start.config, sizeof(start) - sizeof(start.gapless), result);
    Require(result[0] == 0);

    std::int32_t gaplessResult[2] = {-1, -1};
    GaplessSideband update{-1, -1, 0, 0, 0xffff};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, CONTROL_RESET | SIDEBAND_GAPLESS_DECODE, &start, sizeof(start), gaplessResult, sizeof(gaplessResult)) == 0);
    Require(sceAjmBatchJobGetGaplessDecode(&info, instance, &update) == 0);
    Submit(context, info);
    Require(gaplessResult[0] == 0 && update.result == 0 && update.totalSamples == 2000 && update.skipSamples == 100 && update.skippedSamples == 0);

    result[0] = -1;
    RunControl(context, instance, CONTROL_INITIALIZE | SIDEBAND_GAPLESS_DECODE, &start, sizeof(start), result);
    Require(result[0] == 0);

    std::int32_t narrow[3] = {-1, -1, 0x5A5A5A5A};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, CONTROL_START, &start, sizeof(start), narrow, sizeof(narrow)) == 0);
    Submit(context, info);
    Require(narrow[0] == 0 && narrow[1] == 0 && narrow[2] == 0x5A5A5A5A);

    result[0] = -1;
    RunControl(context, instance, CONTROL_START | SIDEBAND_FORMAT, &start, sizeof(start), result);
    Require(result[0] == 4);

    result[0] = -1;
    RunControl(context, instance, CONTROL_START | (1ull << 12), &start, sizeof(start), result);
    Require(result[0] == 0);

    result[0] = -1;
    RunControl(context, instance, 0, nullptr, 0, result);
    Require(result[0] == 0);

    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, CONTROL_START, nullptr, sizeof(start), result, sizeof(result)) == 0);
    Require(BatchFailure(context, info) == "AJM control job input is unreadable");
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, 0, nullptr, 0, reinterpret_cast<void*>(std::uintptr_t{0x10}), sizeof(result)) == 0);
    Require(BatchFailure(context, info) == "AJM job sideband is unwritable");
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    result[0] = -1;
    RunControl(context, instance, CONTROL_START, &start, sizeof(start), result);
    Require(result[0] == 4);
}

void TestControlMp3(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::int16_t> pcm(1152);
    const std::size_t pcmBytes = pcm.size() * sizeof(std::int16_t);
    DecodeSideband decoded{};
    RunDecode(context, instance, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcmBytes, decoded);
    RunDecode(context, instance, MP3_MONO + 96, sizeof(MP3_MONO) - 96, pcm.data(), pcmBytes, decoded);
    Require(decoded.result == 0 && decoded.totalDecodedSamples == 2 * 1152);

    const GaplessDecode skip{0, 100, 0};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_START, &skip, sizeof(skip), result);
    RunDecode(context, instance, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcmBytes, decoded);
    Require(result[0] == 0 && decoded.result == 0 && decoded.inputConsumed == 96 && decoded.outputWritten == (1152 - 100) * 2 && decoded.totalDecodedSamples == 1152 - 100);

    result[0] = -1;
    RunControl(context, instance, CONTROL_RESET, nullptr, 0, result);
    RunDecode(context, instance, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcmBytes, decoded);
    Require(result[0] == 0 && decoded.result == 0 && decoded.outputWritten == (1152 - 100) * 2 && decoded.totalDecodedSamples == 1152 - 100);

    const GaplessDecode none{0, 0, 0};
    result[0] = -1;
    RunControl(context, instance, SIDEBAND_GAPLESS_DECODE, &none, sizeof(none), result);
    Require(result[0] == 4);

    const GaplessDecode longer{5000, 200, 0};
    result[0] = -1;
    RunControl(context, instance, CONTROL_RESET | SIDEBAND_GAPLESS_DECODE, &longer, sizeof(longer), result);
    RunDecode(context, instance, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcmBytes, decoded);
    Require(result[0] == 0 && decoded.result == 0 && decoded.outputWritten == (1152 - 200) * 2 && decoded.totalDecodedSamples == 1152 - 200);

    const std::uint32_t parameters[2] = {1, 0};
    result[0] = -1;
    RunControl(context, instance, CONTROL_INITIALIZE, parameters, sizeof(parameters), result);
    Require(result[0] == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestControlOpus(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0);
    const OpusControl start{{0, 0, 0}, 2, 48000, 0};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_START, &start, sizeof(start), result);
    Require(result[0] == 0);
    std::vector<std::int16_t> pcm(960 * 2);
    DecodeSideband decoded{};
    RunDecode(context, instance, OPUS_STEREO, sizeof(OPUS_STEREO), pcm.data(), pcm.size() * sizeof(std::int16_t), decoded);
    const std::size_t bytes = OPUS_STEREO[0] | (std::size_t{OPUS_STEREO[1]} << 8u);
    Require(decoded.result == 0 && static_cast<std::size_t>(decoded.inputConsumed) == 2 + bytes && decoded.outputWritten == 960 * 2 * 2);
    result[0] = -1;
    RunControl(context, instance, CONTROL_START, &start, sizeof(start) - sizeof(start.third), result);
    Require(result[0] == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

struct ControlFormat {
    std::uint32_t numChannels;
    std::uint32_t channelMask;
    std::uint32_t sampleRate;
    std::uint32_t sampleEncoding;
    std::uint32_t bitrate;
    std::uint32_t reserved;
};

struct ControlFormatInput {
    ControlFormat format;
    GaplessDecode gapless;
    std::uint8_t config[4];
    std::uint32_t reserved;
};

struct ControlFormatOutput {
    std::int32_t result;
    std::int32_t internalResult;
    ControlFormat format;
    GaplessDecode gapless;
};

static_assert(sizeof(ControlFormat) == 24 && sizeof(ControlFormatInput) == 40 && sizeof(ControlFormatOutput) == 40);

struct ControlResampleInput {
    ControlFormat format;
    float ratio;
    std::uint32_t flags;
};

struct ControlGaplessResampleInput {
    ControlFormat format;
    GaplessDecode gapless;
    float ratio;
    std::uint32_t flags;
};

static_assert(sizeof(ControlResampleInput) == 32 && sizeof(ControlGaplessResampleInput) == 40);

void TestControlSidebandLayout(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    const ControlFormatInput input{{1, 2, 3, 20, 5, 6}, {2000, 100, 0}, {0xFE, 0x72, 0x1F, 0xF0}, 0};
    ControlFormatOutput output{};
    std::memset(&output, 0xCD, sizeof(output));
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, CONTROL_START | SIDEBAND_FORMAT, &input, sizeof(input), &output, sizeof(output)) == 0);
    Submit(context, info);
    Require(output.result == 0 && output.internalResult == 0);
    Require(output.format.numChannels == 2 && output.format.channelMask == 0x3 && output.format.sampleRate == 48000 && output.format.sampleEncoding == 0 && output.format.bitrate == 1024 * 8 * 48000 / (4 * 256) && output.format.reserved == 0);
    Require(output.gapless.totalSamples == 2000 && output.gapless.skipSamples == 100 && output.gapless.skippedSamples == 0);

    FormatSideband infoOnly{-1, -1, 0, 0, 0, 0xaaaaaaaau, 0, 0xaaaaaaaau};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, SIDEBAND_FORMAT, nullptr, 0, &infoOnly, sizeof(infoOnly)) == 0);
    Submit(context, info);
    Require(infoOnly.result == 0 && infoOnly.internalResult == 0 && infoOnly.numChannels == 2 && infoOnly.channelMask == 3 && infoOnly.sampleRate == 48000 && infoOnly.sampleEncoding == 0 && infoOnly.bitrate == 1024 * 8 * 48000 / (4 * 256) && infoOnly.reserved == 0);

    ControlFormatOutput narrow{};
    std::memset(&narrow, 0xCD, sizeof(narrow));
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, CONTROL_START | SIDEBAND_FORMAT, &input, sizeof(input), &narrow, 32) == 0);
    Submit(context, info);
    Require(narrow.result == 0 && narrow.internalResult == 0 && narrow.format.numChannels == 2 && narrow.format.sampleRate == 48000);
    Require(narrow.gapless.totalSamples == 0xCDCDCDCDu && narrow.gapless.skipSamples == 0xCDCDu && narrow.gapless.skippedSamples == 0xCDCDu);

    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_START | SIDEBAND_FORMAT, &input.gapless, sizeof(input.gapless), result);
    Require(result[0] == 4);

    constexpr std::uint64_t controlResample = 1ull << 15;
    ControlFormatOutput refused{};
    std::memset(&refused, 0xCD, sizeof(refused));
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, SIDEBAND_FORMAT | SIDEBAND_GAPLESS_DECODE, &input, sizeof(input.format), &refused, sizeof(refused)) == 0);
    Submit(context, info);
    Require(refused.result == 4 && refused.internalResult == 0);
    Require(refused.format.numChannels == 2 && refused.format.channelMask == 0x3 && refused.format.sampleRate == 48000 && refused.format.sampleEncoding == 0 && refused.format.bitrate == 1024 * 8 * 48000 / (4 * 256) && refused.format.reserved == 0);
    Require(refused.gapless.totalSamples == 2000 && refused.gapless.skipSamples == 100 && refused.gapless.skippedSamples == 0);

    const ControlResampleInput resampleInput{{1, 2, 3, 20, 5, 6}, 0.0f, 0};
    std::memset(&refused, 0xCD, sizeof(refused));
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, SIDEBAND_FORMAT | controlResample, &resampleInput, sizeof(resampleInput), &refused, sizeof(refused) - sizeof(refused.gapless)) == 0);
    Submit(context, info);
    Require(refused.result == 4 && refused.internalResult == 0);
    Require(refused.format.numChannels == 2 && refused.format.channelMask == 0x3 && refused.format.sampleRate == 48000 && refused.format.sampleEncoding == 0 && refused.format.bitrate == 1024 * 8 * 48000 / (4 * 256) && refused.format.reserved == 0);
    Require(refused.gapless.totalSamples == 0xCDCDCDCDu && refused.gapless.skipSamples == 0xCDCDu && refused.gapless.skippedSamples == 0xCDCDu);

    const ControlGaplessResampleInput gaplessResampleInput{{1, 2, 3, 20, 5, 6}, {2000, 100, 0}, 0.0f, 0};
    std::memset(&refused, 0xCD, sizeof(refused));
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobControl(&info, instance, SIDEBAND_FORMAT | SIDEBAND_GAPLESS_DECODE | controlResample, &gaplessResampleInput, sizeof(gaplessResampleInput), &refused, sizeof(refused)) == 0);
    Submit(context, info);
    Require(refused.result == 4 && refused.internalResult == 0);
    Require(refused.format.numChannels == 2 && refused.format.sampleRate == 48000);
    Require(refused.gapless.totalSamples == 2000 && refused.gapless.skipSamples == 100 && refused.gapless.skippedSamples == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestControlGaplessUpdate(std::uint32_t context) {
    std::vector<std::uint8_t> batch(4096);
    std::vector<std::int16_t> pcm(1152);
    std::int32_t result[2] = {-1, -1};
    DecodeSideband decoded{};
    const auto stateOf = [&](std::uint32_t instance) {
        GaplessSideband state{-1, -1, 0, 0, 0xffff};
        AjmBatchInfo info{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobGetGaplessDecode(&info, instance, &state) == 0);
        Submit(context, info);
        Require(state.result == 0);
        return state;
    };
    const auto decode = [&](std::uint32_t instance) {
        RunDecode(context, instance, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcm.size() * sizeof(std::int16_t), decoded);
        return decoded;
    };
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    const GaplessDecode start{5000, 100, 0};
    result[0] = -1;
    RunControl(context, instance, CONTROL_RESET | SIDEBAND_GAPLESS_DECODE, &start, sizeof(start), result);
    Require(result[0] == 0);
    decode(instance);
    Require(decoded.outputWritten == (1152 - 100) * 2 && decoded.totalDecodedSamples == 1052);

    const GaplessDecode lowerTotal{2000, 0, 0};
    result[0] = -1;
    RunControl(context, instance, SIDEBAND_GAPLESS_DECODE, &lowerTotal, sizeof(lowerTotal), result);
    Require(result[0] == 0);
    const auto lowered = stateOf(instance);
    Require(lowered.totalSamples == 2000 && lowered.skipSamples == 100 && lowered.skippedSamples == 100);
    decode(instance);
    Require(decoded.outputWritten == (2000 - 1052) * 2 && decoded.totalDecodedSamples == 2000);

    const GaplessDecode invalidTotal{1500, 100, 0};
    result[0] = -1;
    RunControl(context, instance, SIDEBAND_GAPLESS_DECODE, &invalidTotal, sizeof(invalidTotal), result);
    Require(result[0] == 4);
    const auto refused = stateOf(instance);
    Require(refused.totalSamples == 2000 && refused.skipSamples == 100 && refused.skippedSamples == 100);
    decode(instance);
    Require(decoded.outputWritten == 0 && decoded.totalDecodedSamples == 2000);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    std::uint32_t skipInstance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &skipInstance) == 0);
    const GaplessDecode skipStart{0, 100, 0};
    result[0] = -1;
    RunControl(context, skipInstance, CONTROL_RESET | SIDEBAND_GAPLESS_DECODE, &skipStart, sizeof(skipStart), result);
    Require(result[0] == 0);
    decode(skipInstance);
    Require(decoded.outputWritten == (1152 - 100) * 2 && decoded.totalDecodedSamples == 1052);
    const GaplessDecode lowerSkip{0, 50, 0};
    result[0] = -1;
    RunControl(context, skipInstance, SIDEBAND_GAPLESS_DECODE, &lowerSkip, sizeof(lowerSkip), result);
    Require(result[0] == 4);
    decode(skipInstance);
    Require(decoded.outputWritten == 1152 * 2 && decoded.totalDecodedSamples == 1052 + 1152);
    const GaplessDecode newTotal{500, 0, 0};
    result[0] = -1;
    RunControl(context, skipInstance, SIDEBAND_GAPLESS_DECODE, &newTotal, sizeof(newTotal), result);
    Require(result[0] == 0);
    const auto restarted = stateOf(skipInstance);
    Require(restarted.totalSamples == 500 && restarted.skipSamples == 100 && restarted.skippedSamples == 100);
    decode(skipInstance);
    Require(decoded.outputWritten == 500 * 2 && decoded.totalDecodedSamples == 1052 + 1152 + 500);
    const GaplessDecode keepTotal{0, 100, 0};
    result[0] = -1;
    RunControl(context, skipInstance, SIDEBAND_GAPLESS_DECODE, &keepTotal, sizeof(keepTotal), result);
    Require(result[0] == 0);
    const auto kept = stateOf(skipInstance);
    Require(kept.totalSamples == 500 && kept.skipSamples == 100 && kept.skippedSamples == 100);
    decode(skipInstance);
    Require(decoded.outputWritten == 0 && decoded.totalDecodedSamples == 1052 + 1152 + 500);
    const GaplessDecode clear{0, 0, 0};
    result[0] = -1;
    RunControl(context, skipInstance, CONTROL_RESET | SIDEBAND_GAPLESS_DECODE, &clear, sizeof(clear), result);
    Require(result[0] == 0);
    const auto cleared = stateOf(skipInstance);
    Require(cleared.totalSamples == 0 && cleared.skipSamples == 0 && cleared.skippedSamples == 0);
    decode(skipInstance);
    Require(decoded.outputWritten == 1152 * 2 && decoded.totalDecodedSamples == 1152);
    Require(sceAjmInstanceDestroy(context, skipInstance) == 0);
}

void TestControlPcmInitialize(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 23, 0, &instance) == 0);
    const std::uint32_t parameters[3] = {0, 2, 48000};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_INITIALIZE, parameters, sizeof(parameters), result);
    Require(result[0] == 0 && result[1] == 0);
    std::vector<std::int16_t> input(128);
    for (std::size_t i = 0; i < input.size(); ++i) input[i] = static_cast<std::int16_t>(i * 13 - 500);
    std::vector<std::int16_t> output(input.size());
    DecodeSideband decoded{};
    RunDecode(context, instance, reinterpret_cast<const std::uint8_t*>(input.data()), input.size() * sizeof(std::int16_t), output.data(), output.size() * sizeof(std::int16_t), decoded);
    Require(decoded.result == 0 && decoded.inputConsumed == static_cast<std::int32_t>(input.size() * sizeof(std::int16_t)) && decoded.outputWritten == static_cast<std::int32_t>(output.size() * sizeof(std::int16_t)));
    Require(output == input && decoded.totalDecodedSamples == input.size() / 2);
    const std::uint32_t shortParameters[2] = {0, 2};
    result[0] = -1;
    RunControl(context, instance, CONTROL_INITIALIZE, shortParameters, sizeof(shortParameters), result);
    Require(result[0] == 4);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

constexpr std::uint32_t CODEC_M4AAC = 2;
constexpr std::uint64_t M4AAC_STEREO = 2ull << 3;
constexpr std::uint64_t M4AAC_FLOAT = 2ull << 7;
constexpr std::uint64_t M4AAC_NONDELAY = 1ull << 33;
constexpr std::uint64_t RUN_MULTIPLE_FRAMES = 1ull << 12;
constexpr std::uint64_t SIDEBAND_STREAM = 1ull << 47;
constexpr std::size_t AAC_FRAMES = 5;
constexpr std::size_t AAC_FRAME_SAMPLES = 1024;
constexpr std::size_t AAC_PRIMING = 1024;
constexpr std::size_t AAC_INPUT_SAMPLES = 4096;

struct AacInitialize {
    std::uint32_t configType;
    std::uint32_t frequencyIndex;
};

struct AacControl {
    GaplessDecode gapless;
    AacInitialize initialize;
};

struct AacCodecInfoSideband {
    std::int32_t result;
    std::int32_t internalResult;
    std::uint32_t heaac;
    std::uint32_t reserved;
};

struct MultipleFramesSideband {
    std::int32_t result;
    std::int32_t internalResult;
    std::int32_t inputConsumed;
    std::int32_t outputWritten;
    std::uint64_t totalDecodedSamples;
    std::uint32_t numFrames;
    std::uint32_t reserved;
};

std::vector<std::size_t> AdtsFrameOffsets() {
    std::vector<std::size_t> offsets;
    for (std::size_t offset = 0; offset < sizeof(AAC_STEREO);) {
        offsets.push_back(offset);
        offset += ((std::size_t{AAC_STEREO[offset + 3]} & 3u) << 11u) | (std::size_t{AAC_STEREO[offset + 4]} << 3u) | (AAC_STEREO[offset + 5] >> 5u);
    }
    Require(offsets.size() == AAC_FRAMES);
    offsets.push_back(sizeof(AAC_STEREO));
    return offsets;
}

double AacReference(std::size_t index, std::size_t channel) {
    const double duration = static_cast<double>(AAC_INPUT_SAMPLES) / 48000.0;
    const double t = static_cast<double>(index) / 48000.0;
    const double start = channel == 0 ? 300.0 : 2500.0;
    const double end = channel == 0 ? 3000.0 : 400.0;
    return std::sin(2.0 * 3.14159265358979323846 * (start * t + (end - start) * t * t / (2.0 * duration)));
}

double AacCorrelation(const std::vector<std::int16_t>& pcm, std::size_t channel, std::size_t referenceChannel, std::size_t lag) {
    double cross = 0;
    double decodedEnergy = 0;
    double referenceEnergy = 0;
    for (std::size_t sample = 0; sample < pcm.size() / 2; ++sample) {
        const double decoded = pcm[sample * 2 + channel];
        const double reference = AacReference(sample + lag, referenceChannel);
        cross += decoded * reference;
        decodedEnergy += decoded * decoded;
        referenceEnergy += reference * reference;
    }
    return cross / std::sqrt(decodedEnergy * referenceEnergy);
}

std::uint32_t CreateAac(std::uint32_t context, std::uint64_t flags, std::uint32_t configType, std::uint32_t frequencyIndex) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, CODEC_M4AAC, flags, &instance) == 0);
    const AacInitialize parameters{configType, frequencyIndex};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int32_t result[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, &parameters, sizeof(parameters), result) == 0);
    Submit(context, info);
    Require(result[0] == 0 && result[1] == 0);
    return instance;
}

MultipleFramesSideband RunAacFrames(std::uint32_t context, std::uint32_t instance, std::uint64_t flags, const std::uint8_t* input, std::size_t inputSize, void* output, std::size_t outputSize) {
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    MultipleFramesSideband sideband{-1, -1, -1, -1, 0, 0, 0};
    const std::size_t sidebandSize = (flags & RUN_MULTIPLE_FRAMES) ? sizeof(sideband) : sizeof(DecodeSideband);
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobRun(&info, instance, flags | SIDEBAND_STREAM, input, inputSize, output, outputSize, &sideband, sidebandSize) == 0);
    Submit(context, info);
    return sideband;
}

std::int32_t InitializeAacResult(std::uint32_t context, std::uint32_t instance, const void* parameters, std::size_t size) {
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int32_t result[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, size, result) == 0);
    Submit(context, info);
    return result[0];
}

void TestM4aacAdts(std::uint32_t context, std::vector<std::int16_t>& delayed) {
    const auto offsets = AdtsFrameOffsets();
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, CODEC_M4AAC, M4AAC_STEREO, &instance) == 0);
    const AacControl start{{0, 0, 0}, {1, 3}};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_START, &start, sizeof(start), result);
    Require(result[0] == 0 && result[1] == 0);

    std::vector<std::int16_t> pcm(AAC_FRAME_SAMPLES * 2);
    for (std::size_t frame = 0; frame < AAC_FRAMES; ++frame) {
        const auto decoded = RunAacFrames(context, instance, 0, AAC_STEREO + offsets[frame], sizeof(AAC_STEREO) - offsets[frame], pcm.data(), pcm.size() * sizeof(std::int16_t));
        const std::size_t produced = frame < 2 ? 0 : AAC_FRAME_SAMPLES;
        Require(decoded.result == 0 && static_cast<std::size_t>(decoded.inputConsumed) == offsets[frame + 1] - offsets[frame]);
        Require(static_cast<std::size_t>(decoded.outputWritten) == produced * 2 * sizeof(std::int16_t) && decoded.totalDecodedSamples == (frame < 2 ? 0 : (frame - 1) * AAC_FRAME_SAMPLES));
        delayed.insert(delayed.end(), pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(produced * 2));
    }
    Require(delayed.size() == (AAC_FRAMES - 2) * AAC_FRAME_SAMPLES * 2);
    const auto empty = RunAacFrames(context, instance, 0, AAC_STEREO + sizeof(AAC_STEREO), 0, pcm.data(), pcm.size() * sizeof(std::int16_t));
    Require(empty.result == 8 && empty.inputConsumed == 0 && empty.outputWritten == 0);

    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    FormatSideband format{-1, -1, 0, 0, 0, 0xaaaaaaaau, 0, 0xaaaaaaaau};
    AacCodecInfoSideband codec{-1, -1, 0xaaaaaaaau, 0xaaaaaaaau};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobGetInfo(&info, instance, &format) == 0);
    Require(sceAjmBatchJobGetCodecInfo(&info, instance, &codec, sizeof(codec)) == 0);
    Submit(context, info);
    const std::size_t lastFrameBytes = offsets[AAC_FRAMES] - offsets[AAC_FRAMES - 1];
    Require(format.result == 0 && format.numChannels == 2 && format.channelMask == 0x3 && format.sampleRate == 48000 && format.sampleEncoding == 0 && format.bitrate == lastFrameBytes * 8 * 48000 / AAC_FRAME_SAMPLES && format.reserved == 0);
    Require(codec.result == 0 && codec.internalResult == 0 && codec.heaac == 0 && codec.reserved == 0);

    const std::size_t lag = AAC_FRAME_SAMPLES * 2 - AAC_PRIMING;
    for (std::size_t channel = 0; channel < 2; ++channel) {
        const double aligned = AacCorrelation(delayed, channel, channel, lag);
        Require(aligned > 0.85 && AacCorrelation(delayed, channel, 1 - channel, lag) < 0.2);
        for (std::size_t shifted = lag - 64; shifted < lag; shifted += 8) Require(AacCorrelation(delayed, channel, channel, shifted) < aligned - 0.3);
    }

    result[0] = -1;
    RunControl(context, instance, CONTROL_RESET, nullptr, 0, result);
    const auto reset = RunAacFrames(context, instance, 0, AAC_STEREO, sizeof(AAC_STEREO), pcm.data(), pcm.size() * sizeof(std::int16_t));
    Require(result[0] == 0 && reset.result == 0 && static_cast<std::size_t>(reset.inputConsumed) == offsets[1] && reset.outputWritten == 0 && reset.totalDecodedSamples == 0);

    const AacControl gapless{{2000, 100, 0}, {1, 3}};
    result[0] = -1;
    RunControl(context, instance, CONTROL_START, &gapless, sizeof(gapless), result);
    std::vector<std::int16_t> all(AAC_FRAMES * AAC_FRAME_SAMPLES * 2);
    const auto trimmed = RunAacFrames(context, instance, RUN_MULTIPLE_FRAMES, AAC_STEREO, sizeof(AAC_STEREO), all.data(), all.size() * sizeof(std::int16_t));
    Require(result[0] == 0 && trimmed.result == 0 && trimmed.inputConsumed == static_cast<std::int32_t>(sizeof(AAC_STEREO)) && trimmed.numFrames == AAC_FRAMES);
    Require(trimmed.outputWritten == 2000 * 2 * static_cast<std::int32_t>(sizeof(std::int16_t)) && trimmed.totalDecodedSamples == 2000);
    Require(std::equal(all.begin(), all.begin() + 2000 * 2, delayed.begin() + 100 * 2));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestM4aacNondelay(std::uint32_t context, const std::vector<std::int16_t>& delayed) {
    const auto offsets = AdtsFrameOffsets();
    const std::uint32_t adts = CreateAac(context, M4AAC_STEREO | M4AAC_NONDELAY, 1, 0);
    std::vector<std::int16_t> whole(AAC_FRAMES * AAC_FRAME_SAMPLES * 2);
    const auto decoded = RunAacFrames(context, adts, RUN_MULTIPLE_FRAMES, AAC_STEREO, sizeof(AAC_STEREO), whole.data(), whole.size() * sizeof(std::int16_t));
    Require(decoded.result == 0 && decoded.inputConsumed == static_cast<std::int32_t>(sizeof(AAC_STEREO)) && decoded.numFrames == AAC_FRAMES);
    Require(static_cast<std::size_t>(decoded.outputWritten) == whole.size() * sizeof(std::int16_t) && decoded.totalDecodedSamples == AAC_FRAMES * AAC_FRAME_SAMPLES);
    Require(std::equal(delayed.begin(), delayed.end(), whole.begin() + 2 * AAC_FRAME_SAMPLES * 2));

    std::vector<std::int16_t> small(1000 * 2);
    const std::uint32_t fresh = CreateAac(context, M4AAC_STEREO | M4AAC_NONDELAY, 1, 0);
    const auto firstNoRoom = RunAacFrames(context, fresh, 0, AAC_STEREO, sizeof(AAC_STEREO), small.data(), small.size() * sizeof(std::int16_t));
    Require(firstNoRoom.result == 0x10 && firstNoRoom.inputConsumed == 0 && firstNoRoom.outputWritten == 0 && firstNoRoom.totalDecodedSamples == 0);
    std::vector<std::int16_t> retried(whole.size());
    const auto retry = RunAacFrames(context, fresh, RUN_MULTIPLE_FRAMES, AAC_STEREO, sizeof(AAC_STEREO), retried.data(), retried.size() * sizeof(std::int16_t));
    Require(retry.result == 0 && retry.numFrames == AAC_FRAMES && retried == whole);
    Require(sceAjmInstanceDestroy(context, fresh) == 0);

    constexpr std::uint8_t mono[] = {0xff, 0xf9, 0x4c, 0x60, 0x01, 0x60, 0x00, 0x00, 0xd0, 0x00, 0x07};
    const std::uint32_t replacement = CreateAac(context, M4AAC_STEREO | M4AAC_NONDELAY, 1, 0);
    std::array<std::int16_t, AAC_FRAME_SAMPLES> monoPcm{};
    monoPcm.fill(-1);
    const auto rejected = RunAacFrames(context, replacement, 0, AAC_STEREO, sizeof(AAC_STEREO), monoPcm.data(), sizeof(monoPcm));
    Require(rejected.result == 0x10 && rejected.inputConsumed == 0 && rejected.outputWritten == 0 && rejected.totalDecodedSamples == 0);
    const auto accepted = RunAacFrames(context, replacement, 0, mono, sizeof(mono), monoPcm.data(), sizeof(monoPcm));
    Require(accepted.result == 0 && accepted.inputConsumed == sizeof(mono) && accepted.outputWritten == sizeof(monoPcm) && accepted.totalDecodedSamples == AAC_FRAME_SAMPLES);
    Require(std::all_of(monoPcm.begin(), monoPcm.end(), [](std::int16_t sample) { return sample == 0; }));

    std::int32_t reset[2] = {-1, -1};
    RunControl(context, replacement, CONTROL_RESET, nullptr, 0, reset);
    Require(reset[0] == 0);
    const auto tooSmall = RunAacFrames(context, replacement, 0, AAC_STEREO, sizeof(AAC_STEREO), monoPcm.data(), sizeof(monoPcm));
    Require(tooSmall.result == 0x10 && tooSmall.inputConsumed == 0 && tooSmall.outputWritten == 0 && tooSmall.totalDecodedSamples == 0);
    std::fill(retried.begin(), retried.end(), -1);
    const auto restarted = RunAacFrames(context, replacement, RUN_MULTIPLE_FRAMES, AAC_STEREO, sizeof(AAC_STEREO), retried.data(), retried.size() * sizeof(std::int16_t));
    Require(restarted.result == 0 && restarted.numFrames == AAC_FRAMES && retried == whole);

    reset[0] = -1;
    RunControl(context, replacement, CONTROL_RESET, nullptr, 0, reset);
    Require(reset[0] == 0);
    std::fill(retried.begin(), retried.end(), -1);
    const auto repeated = RunAacFrames(context, replacement, RUN_MULTIPLE_FRAMES, AAC_STEREO, sizeof(AAC_STEREO), retried.data(), retried.size() * sizeof(std::int16_t));
    Require(repeated.result == 0 && repeated.numFrames == AAC_FRAMES && retried == whole);

    reset[0] = -1;
    RunControl(context, replacement, CONTROL_RESET, nullptr, 0, reset);
    Require(reset[0] == 0);
    monoPcm.fill(-1);
    const auto smaller = RunAacFrames(context, replacement, 0, mono, sizeof(mono), monoPcm.data(), sizeof(monoPcm));
    Require(smaller.result == 0 && smaller.inputConsumed == sizeof(mono) && smaller.outputWritten == sizeof(monoPcm) && smaller.totalDecodedSamples == AAC_FRAME_SAMPLES);
    Require(std::all_of(monoPcm.begin(), monoPcm.end(), [](std::int16_t sample) { return sample == 0; }));
    Require(sceAjmInstanceDestroy(context, replacement) == 0);

    const auto noRoom = RunAacFrames(context, adts, 0, AAC_STEREO, sizeof(AAC_STEREO), small.data(), small.size() * sizeof(std::int16_t));
    Require(noRoom.result == 0x10 && noRoom.inputConsumed == 0 && noRoom.outputWritten == 0);
    const auto partial = RunAacFrames(context, adts, 0, AAC_STEREO, offsets[1] - 1, whole.data(), whole.size() * sizeof(std::int16_t));
    Require(partial.result == 8 && partial.inputConsumed == 0 && partial.outputWritten == 0);
    const auto header = RunAacFrames(context, adts, 0, AAC_STEREO, 6, whole.data(), whole.size() * sizeof(std::int16_t));
    Require(header.result == 8 && header.inputConsumed == 0 && header.outputWritten == 0);
    Require(sceAjmInstanceDestroy(context, adts) == 0);

    const std::uint32_t floating = CreateAac(context, M4AAC_STEREO | M4AAC_NONDELAY | M4AAC_FLOAT, 1, 0);
    std::vector<float> samples(AAC_FRAMES * AAC_FRAME_SAMPLES * 2);
    const auto decodedFloat = RunAacFrames(context, floating, RUN_MULTIPLE_FRAMES, AAC_STEREO, sizeof(AAC_STEREO), samples.data(), samples.size() * sizeof(float));
    Require(decodedFloat.result == 0 && static_cast<std::size_t>(decodedFloat.outputWritten) == samples.size() * sizeof(float));
    for (std::size_t index = 0; index < samples.size(); ++index) Require(std::fabs(samples[index] * 32768.0f - static_cast<float>(whole[index])) <= 1.0f);
    Require(sceAjmInstanceDestroy(context, floating) == 0);

    const std::uint32_t raw = CreateAac(context, M4AAC_STEREO | M4AAC_NONDELAY, 2, 3);
    std::vector<std::int16_t> pcm(AAC_FRAME_SAMPLES * 2);
    for (std::size_t frame = 0; frame < AAC_FRAMES; ++frame) {
        const std::size_t payload = offsets[frame] + 7;
        const auto access = RunAacFrames(context, raw, 0, AAC_STEREO + payload, offsets[frame + 1] - payload, pcm.data(), pcm.size() * sizeof(std::int16_t));
        Require(access.result == 0 && static_cast<std::size_t>(access.inputConsumed) == offsets[frame + 1] - payload && static_cast<std::size_t>(access.outputWritten) == pcm.size() * sizeof(std::int16_t));
        Require(std::equal(pcm.begin(), pcm.end(), whole.begin() + static_cast<std::ptrdiff_t>(frame * pcm.size())));
    }
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    MultipleFramesSideband sideband{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobRun(&info, raw, RUN_MULTIPLE_FRAMES | SIDEBAND_STREAM, AAC_STEREO + 7, offsets[1] - 7, pcm.data(), pcm.size() * sizeof(std::int16_t), &sideband, sizeof(sideband)) == 0);
    Require(Refused(context, info));
    Require(sceAjmInstanceDestroy(context, raw) == 0);
}

void TestM4aacInitialize(std::uint32_t context) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, CODEC_M4AAC, M4AAC_STEREO, &instance) == 0);
    std::vector<std::int16_t> pcm(AAC_FRAME_SAMPLES * 2);
    const auto early = RunAacFrames(context, instance, 0, AAC_STEREO, sizeof(AAC_STEREO), pcm.data(), pcm.size() * sizeof(std::int16_t));
    Require(early.result == 1);
    const AacInitialize noType{0, 3};
    const AacInitialize badType{3, 3};
    const AacInitialize badIndex{2, 12};
    Require(InitializeAacResult(context, instance, &noType, sizeof(noType)) == 4);
    Require(InitializeAacResult(context, instance, &badType, sizeof(badType)) == 4);
    Require(InitializeAacResult(context, instance, &badIndex, sizeof(badIndex)) == 4);
    Require(InitializeAacResult(context, instance, &badIndex, 4) == 4);
    const auto stillEarly = RunAacFrames(context, instance, 0, AAC_STEREO, sizeof(AAC_STEREO), pcm.data(), pcm.size() * sizeof(std::int16_t));
    Require(stillEarly.result == 1);

    const AacControl invalid{{0, 0, 0}, {0, 3}};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_START, &invalid, sizeof(invalid), result);
    Require(result[0] == 4);
    result[0] = -1;
    RunControl(context, instance, CONTROL_START, &invalid, sizeof(invalid) - 4, result);
    Require(result[0] == 4);
    result[0] = -1;
    RunControl(context, instance, CONTROL_INITIALIZE, &invalid, sizeof(invalid), result);
    Require(result[0] == 4);
    const AacInitialize adts{1, 15};
    result[0] = -1;
    RunControl(context, instance, CONTROL_INITIALIZE, &adts, sizeof(adts), result);
    Require(result[0] == 0);

    std::vector<std::uint8_t> broken(AAC_STEREO, AAC_STEREO + sizeof(AAC_STEREO));
    broken[1] = 0x00;
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    DecodeSideband sideband{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, broken.data(), broken.size(), pcm.data(), pcm.size() * sizeof(std::int16_t), &sideband) == 0);
    Require(Refused(context, info));
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    Require(sceAjmInstanceCreate(context, CODEC_M4AAC, 1ull << 3, &instance) == 0);
    Require(InitializeAacResult(context, instance, &adts, sizeof(adts)) == 0);
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, AAC_STEREO, sizeof(AAC_STEREO), pcm.data(), pcm.size() * sizeof(std::int16_t), &sideband) == 0);
    Require(Refused(context, info));
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    Require(sceAjmInstanceCreate(context, CODEC_M4AAC, 7ull << 3, &instance) == 0);
    const AacInitialize raw{2, 3};
    std::int32_t rawResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, &raw, sizeof(raw), rawResult) == 0);
    Require(Refused(context, info));
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    bool unknownFlagThrows = false;
    try {
        static_cast<void>(sceAjmInstanceCreate(context, CODEC_M4AAC, M4AAC_STEREO | (1ull << 36), &instance));
    } catch (const std::runtime_error&) {
        unknownFlagThrows = true;
    }
    Require(unknownFlagThrows);
}

struct ResampleInfo {
    std::int32_t result;
    std::int32_t internalResult;
    float ratio;
    std::int32_t samples;
    std::uint32_t reserved[8];
};
static_assert(sizeof(ResampleInfo) == 48);

std::uint32_t CreateOpus(std::uint32_t context, std::uint64_t encoding = 0) {
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 24, encoding << 7, &instance) == 0);
    const std::uint32_t parameters[3] = {2, 48000, 0};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t result[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), result) == 0);
    Submit(context, info);
    Require(result[0] == 0);
    return instance;
}

void TestOpusDecodeSingle(std::uint32_t context) {
    const auto reference = CreateOpus(context);
    const auto single = CreateOpus(context);
    constexpr std::size_t packetSamples = 960 * 2;
    std::array<std::int16_t, 4 * packetSamples> expected{};
    DecodeSideband whole{};
    RunDecode(context, reference, OPUS_STEREO, sizeof(OPUS_STEREO), expected.data(), sizeof(expected), whole);
    Require(whole.result == 0 && whole.inputConsumed == sizeof(OPUS_STEREO) && whole.outputWritten == sizeof(expected));

    std::size_t offset = 0;
    for (std::size_t packet = 0; packet < 4; ++packet) {
        Require(offset + 2 <= sizeof(OPUS_STEREO));
        const std::size_t bytes = 2 + (OPUS_STEREO[offset] | (std::size_t{OPUS_STEREO[offset + 1]} << 8u));
        Require(offset + bytes <= sizeof(OPUS_STEREO));
        std::array<std::uint8_t, 0x40> batch{};
        std::array<std::int16_t, 2 * packetSamples> pcm{};
        AjmBatchInfo info{};
        DecodeSideband decoded{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobDecodeSingle(&info, single, OPUS_STEREO + offset, sizeof(OPUS_STEREO) - offset, pcm.data(), sizeof(pcm), &decoded) == 0);
        Submit(context, info);
        Require(decoded.result == 0 && decoded.inputConsumed == static_cast<std::int32_t>(bytes));
        Require(decoded.outputWritten == packetSamples * sizeof(std::int16_t) && decoded.totalDecodedSamples == (packet + 1) * 960);
        Require(std::equal(pcm.begin(), pcm.begin() + packetSamples, expected.begin() + packet * packetSamples));
        offset += bytes;
    }
    Require(offset == sizeof(OPUS_STEREO));
    Require(sceAjmInstanceDestroy(context, single) == 0 && sceAjmInstanceDestroy(context, reference) == 0);
}

void TestOpusIntegerOutput(std::uint32_t context) {
    const auto s16 = CreateOpus(context, 0);
    const auto s32 = CreateOpus(context, 1);
    const auto floating = CreateOpus(context, 2);
    constexpr int frames = 960;
    constexpr int channels = 2;
    int error = OPUS_OK;
    auto* encoder = opus_encoder_create(48000, channels, OPUS_APPLICATION_RESTRICTED_LOWDELAY, &error);
    Require(encoder && error == OPUS_OK);
    float memory[channels]{};
    bool exceedsFullScale = false;
    for (int block = 0; block < 4; ++block) {
        float samples[frames * channels];
        for (int frame = 0; frame < frames; ++frame) {
            const int at = block * frames + frame;
            samples[frame * channels] = 1.4f * std::sin(at * 0.031f);
            samples[frame * channels + 1] = 0.25f * std::cos(at * 0.073f);
        }
        std::uint8_t packet[1277];
        const int bytes = opus_encode_float(encoder, samples, frames, packet + 2, sizeof(packet) - 2);
        Require(bytes > 0);
        packet[0] = static_cast<std::uint8_t>(bytes);
        packet[1] = static_cast<std::uint8_t>(bytes >> 8);
        const auto decode = [&](std::uint32_t instance, auto& pcm) {
            DecodeSideband sideband{};
            RunDecode(context, instance, packet, bytes + 2, pcm, sizeof(pcm), sideband);
            Require(sideband.result == 0 && sideband.inputConsumed == bytes + 2 && sideband.outputWritten == sizeof(pcm));
        };
        decode(floating, samples);
        std::int16_t narrow[frames * channels];
        std::int32_t wide[frames * channels];
        decode(s32, wide);
        for (int i = 0; i < frames * channels; ++i) {
            if (std::abs(samples[i]) > 1.0f) exceedsFullScale = true;
            const auto expected32 = std::clamp(std::llrint(samples[i] * 2147483648.0), -2147483648LL, 2147483647LL);
            Require(wide[i] == expected32);
        }
        opus_pcm_soft_clip(samples, frames, channels, memory);
        decode(s16, narrow);
        for (int i = 0; i < frames * channels; ++i) {
            const auto expected = std::clamp(std::lrint(samples[i] * 32768.0), -32768L, 32767L);
            if (narrow[i] != expected)
                throw std::runtime_error("AJM Opus s16 block " + std::to_string(block) + ", sample " + std::to_string(i) +
                                         ": expected " + std::to_string(expected) + ", got " + std::to_string(narrow[i]));
        }
    }
    Require(exceedsFullScale);
    opus_encoder_destroy(encoder);
    for (const auto instance : {s16, s32, floating}) Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestOpusPacketDuration(std::uint32_t context) {
    constexpr int frames = 960;
    constexpr int channels = 2;
    struct Part {
        int application;
        int bandwidth;
        int bitrate;
        int firstConfig;
        int lastConfig;
    };
    constexpr Part parts[] = {
        {OPUS_APPLICATION_VOIP, OPUS_BANDWIDTH_NARROWBAND, 16000, 0, 3},
        {OPUS_APPLICATION_VOIP, OPUS_BANDWIDTH_WIDEBAND, 20000, 8, 11},
        {OPUS_APPLICATION_VOIP, OPUS_BANDWIDTH_FULLBAND, 32000, 14, 15},
        {OPUS_APPLICATION_RESTRICTED_LOWDELAY, OPUS_BANDWIDTH_FULLBAND, 96000, 28, 31},
    };
    const auto instance = CreateOpus(context, 2);
    int error = OPUS_OK;
    const std::unique_ptr<OpusDecoder, decltype(&opus_decoder_destroy)> decoder(opus_decoder_create(48000, channels, &error), opus_decoder_destroy);
    Require(decoder && error == OPUS_OK);
    int at = 0;
    for (const auto& part : parts) {
        const std::unique_ptr<OpusEncoder, decltype(&opus_encoder_destroy)> encoder(opus_encoder_create(48000, channels, part.application, &error), opus_encoder_destroy);
        Require(encoder && error == OPUS_OK);
        Require(opus_encoder_ctl(encoder.get(), OPUS_SET_BITRATE(part.bitrate)) == OPUS_OK);
        Require(opus_encoder_ctl(encoder.get(), OPUS_SET_BANDWIDTH(part.bandwidth)) == OPUS_OK);
        Require(opus_encoder_ctl(encoder.get(), OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE)) == OPUS_OK);
        for (int block = 0; block < 4; ++block, at += frames) {
            std::array<float, frames * channels> samples{};
            for (int frame = 0; frame < frames; ++frame) {
                samples[frame * channels] = 0.4f * std::sin((at + frame) * 0.031f);
                samples[frame * channels + 1] = 0.25f * std::cos((at + frame) * 0.073f);
            }
            std::uint8_t packet[1277];
            const int bytes = opus_encode_float(encoder.get(), samples.data(), frames, packet + 2, sizeof(packet) - 2);
            Require(bytes > 0);
            const int config = packet[2] >> 3;
            if (config < part.firstConfig || config > part.lastConfig) throw std::runtime_error("AJM Opus packet duration: unexpected encoder configuration " + std::to_string(config));
            packet[0] = static_cast<std::uint8_t>(bytes);
            packet[1] = static_cast<std::uint8_t>(bytes >> 8);
            std::array<float, frames * channels> expected{};
            Require(opus_decode_float(decoder.get(), packet + 2, bytes, expected.data(), frames, 0) == frames);
            std::array<float, frames * channels> pcm{};
            DecodeSideband sideband{};
            RunDecode(context, instance, packet, bytes + 2, pcm.data(), sizeof(pcm), sideband);
            Require(sideband.result == 0 && sideband.inputConsumed == bytes + 2);
            if (sideband.outputWritten != static_cast<std::int32_t>(sizeof(pcm)))
                throw std::runtime_error("AJM Opus configuration " + std::to_string(config) + " block " + std::to_string(block) + ": expected " +
                                         std::to_string(sizeof(pcm)) + " bytes, got " + std::to_string(sideband.outputWritten));
            Require(sideband.totalDecodedSamples == static_cast<std::uint64_t>(at + frames));
            Require(pcm == expected);
        }
    }
    constexpr std::uint8_t overlong[] = {3, 0, 0x1f, 63, 0};
    std::array<std::uint8_t, 4> room{};
    DecodeSideband sideband{};
    RunDecode(context, instance, overlong, sizeof(overlong), room.data(), room.size(), sideband);
    if (sideband.result != 2 || sideband.inputConsumed != 0 || sideband.outputWritten != 0)
        throw std::runtime_error("AJM Opus overlong packet: result " + std::to_string(sideband.result) + ", consumed " + std::to_string(sideband.inputConsumed));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}
void TestInstanceHandleLifetime(std::uint32_t context) {
    const auto live = CreateOpus(context);
    const auto reference = CreateOpus(context);
    const std::size_t packetBytes = 2 + (OPUS_STEREO[0] | (std::size_t{OPUS_STEREO[1]} << 8u));
    std::vector<std::int16_t> pcm(128 * 2);
    std::vector<std::int16_t> expected(pcm.size());
    DecodeSideband decoded{};
    DecodeSideband baseline{};
    RunDecode(context, live, OPUS_STEREO, packetBytes, pcm.data(), pcm.size() * sizeof(std::int16_t), decoded);
    RunDecode(context, reference, OPUS_STEREO, packetBytes, expected.data(), expected.size() * sizeof(std::int16_t), baseline);
    Require(decoded.result == 0 && decoded.outputWritten == 128 * 2 * 2 && decoded.totalDecodedSamples == 960);
    Require(baseline.result == 0 && pcm == expected);
    for (std::size_t index = 0; index < 0x8000; ++index) {
        std::uint32_t temporary = 0;
        Require(sceAjmInstanceCreate(context, 24, 0, &temporary) == 0);
        if (temporary == live || temporary == reference) throw std::runtime_error("AJM creation replaced an existing live decoder handle");
        Require(temporary >> 14 == 24);
        Require(sceAjmInstanceDestroy(context, temporary) == 0);
    }
    std::vector<bool> occupied(0x4000);
    occupied[live & 0x3FFF] = true;
    occupied[reference & 0x3FFF] = true;
    std::vector<std::uint32_t> instances;
    instances.reserve(0x4000 - 2);
    for (std::size_t index = 0; index < 0x4000 - 2; ++index) {
        std::uint32_t instance = 0;
        Require(sceAjmInstanceCreate(context, 24, 0, &instance) == 0 && instance >> 14 == 24);
        Require(!occupied[instance & 0x3FFF]);
        occupied[instance & 0x3FFF] = true;
        instances.push_back(instance);
    }
    Require(std::all_of(occupied.begin(), occupied.end(), [](bool used) { return used; }));
    constexpr int outOfResources = static_cast<int>(0x80930007);
    std::uint32_t refused = 0xDEADBEEF;
    Require(sceAjmInstanceCreate(context, 24, 0, &refused) == outOfResources && refused == 0xDEADBEEF);
    std::uint32_t otherCodec = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &otherCodec) == 0 && otherCodec >> 14 == 1);
    const auto released = instances.back();
    Require(sceAjmInstanceDestroy(context, released) == 0);
    Require(sceAjmInstanceCreate(context, 24, 0, &instances.back()) == 0 && instances.back() == released);
    Require(sceAjmInstanceCreate(context, 24, 0, &refused) == outOfResources && refused == 0xDEADBEEF);
    pcm.assign(832 * 2, -12345);
    expected.assign(pcm.size(), -12345);
    RunDecode(context, live, OPUS_STEREO, 0, pcm.data(), pcm.size() * sizeof(std::int16_t), decoded);
    RunDecode(context, reference, OPUS_STEREO, 0, expected.data(), expected.size() * sizeof(std::int16_t), baseline);
    Require(decoded.result == 0 && decoded.inputConsumed == 0 && decoded.outputWritten == 832 * 2 * 2 && decoded.totalDecodedSamples == 960);
    Require(baseline.result == 0 && baseline.outputWritten == decoded.outputWritten && pcm == expected);
    const std::size_t nextPacketBytes = 2 + (OPUS_STEREO[packetBytes] | (std::size_t{OPUS_STEREO[packetBytes + 1]} << 8u));
    pcm.assign(960 * 2, -12345);
    expected.assign(pcm.size(), -12345);
    RunDecode(context, live, OPUS_STEREO + packetBytes, nextPacketBytes, pcm.data(), pcm.size() * sizeof(std::int16_t), decoded);
    RunDecode(context, reference, OPUS_STEREO + packetBytes, nextPacketBytes, expected.data(), expected.size() * sizeof(std::int16_t), baseline);
    Require(decoded.result == 0 && static_cast<std::size_t>(decoded.inputConsumed) == nextPacketBytes && decoded.outputWritten == 960 * 2 * 2 && decoded.totalDecodedSamples == 1920);
    Require(baseline.result == 0 && baseline.outputWritten == decoded.outputWritten && pcm == expected);
    for (const auto instance : instances) Require(sceAjmInstanceDestroy(context, instance) == 0);
    Require(sceAjmInstanceDestroy(context, otherCodec) == 0);
    Require(sceAjmInstanceDestroy(context, live) == 0);
    Require(sceAjmInstanceDestroy(context, reference) == 0);
}

ResampleInfo GetResampleInfo(std::uint32_t context, std::uint32_t instance) {
    ResampleInfo resample;
    std::memset(&resample, 0xAA, sizeof(resample));
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobGetResampleInfo(&info, instance, &resample) == 0);
    Submit(context, info);
    return resample;
}

void TestBuildersWithoutBuffers(std::uint32_t context) {
    const auto instance = CreateOpus(context);
    const std::uint32_t parameters[3] = {2, 48000, 0};
    const GaplessDecode gapless{2000, 100, 0};
    std::int64_t results[5] = {-1, -1, -1, -1, -1};
    ResampleInfo resample;
    std::memset(&resample, 0xAA, sizeof(resample));
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    std::size_t offset = 0;
    const auto built = [&](int status) {
        const bool grew = status == 0 && info.offset > offset;
        offset = info.offset;
        return grew;
    };
    Require(built(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), &results[0])));
    Require(built(sceAjmBatchJobClearContext(&info, instance, &results[1])));
    Require(built(sceAjmBatchJobSetGaplessDecode(&info, instance, &gapless, 1, &results[2])));
    Require(built(sceAjmBatchJobSetResampleParameters(&info, instance, 1.0f, 1, &results[3])));
    Require(built(sceAjmBatchJobSetResampleParametersEx(&info, instance, 1.0f, 0.0f, 1, &results[4])));
    Require(built(sceAjmBatchJobGetResampleInfo(&info, instance, &resample)));
    Submit(context, info);
    Require(std::all_of(std::begin(results), std::end(results), [](std::int64_t result) { return result == 0; }));
    Require(resample.result == 0 && resample.internalResult == 0 && resample.ratio == 1.0f && resample.samples == 0);

    std::int64_t runResult = -1;
    const auto nullListRefused = [&](std::size_t inputs, std::size_t outputs) {
        const auto before = info.offset;
        return sceAjmBatchJobRunSplit(&info, instance, 0, nullptr, inputs, nullptr, outputs, &runResult, sizeof(runResult)) == static_cast<int>(0x80930005) && info.offset == before;
    };
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(nullListRefused(1, 0) && nullListRefused(0, 1) && nullListRefused(2, 3));
    offset = 0;
    Require(built(sceAjmBatchJobRunSplit(&info, instance, 0, nullptr, 0, nullptr, 0, &runResult, sizeof(runResult))));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

struct ResampledStream {
    std::vector<std::int16_t> pcm;
    std::size_t jobs = 0;
    std::size_t shortJobs = 0;
    ResampleInfo afterFirstJob{};
    ResampleInfo atEnd{};
};

ResampledStream Stream(std::uint32_t context, std::uint32_t instance, const std::uint8_t* stream, std::size_t size, std::size_t channels, std::size_t frames, float ratio) {
    ResampledStream out;
    std::vector<std::int16_t> pcm(frames * channels);
    std::size_t offset = 0;
    for (int guard = 0; guard < 4096; ++guard) {
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        std::int64_t setResult[2] = {-1, -1};
        DecodeSideband sideband{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        if (ratio > 0) Require(sceAjmBatchJobSetResampleParameters(&info, instance, ratio, 1, setResult) == 0);
        Require(sceAjmBatchJobDecode(&info, instance, stream + offset, size - offset, pcm.data(), pcm.size() * sizeof(std::int16_t), &sideband) == 0);
        Submit(context, info);
        if (ratio > 0) Require(setResult[0] == 0);
        Require(sideband.result == 0 || sideband.result == 0x8 || sideband.result == 0x10 || sideband.result == 0x18 || (offset == size && sideband.outputWritten == 0));
        offset += static_cast<std::size_t>(sideband.inputConsumed);
        if (offset < size && static_cast<std::size_t>(sideband.outputWritten) < pcm.size() * sizeof(std::int16_t)) ++out.shortJobs;
        out.pcm.insert(out.pcm.end(), pcm.begin(), pcm.begin() + sideband.outputWritten / static_cast<std::int32_t>(sizeof(std::int16_t)));
        if (++out.jobs == 1) out.afterFirstJob = GetResampleInfo(context, instance);
        if (offset == size && sideband.outputWritten == 0) break;
    }
    Require(offset == size);
    out.atEnd = GetResampleInfo(context, instance);
    return out;
}

void RequireDecimated(const std::vector<std::int16_t>& reference, const std::vector<std::int16_t>& resampled, std::size_t channels, std::size_t step) {
    const std::size_t frames = reference.size() / channels;
    Require(resampled.size() / channels == (frames - 3) / step + 1);
    for (std::size_t frame = 0; frame < resampled.size() / channels; ++frame) {
        for (std::size_t channel = 0; channel < channels; ++channel) Require(resampled[frame * channels + channel] == reference[frame * step * channels + channel]);
    }
}

void RequireInterpolated(const std::vector<std::int16_t>& reference, const std::vector<std::int16_t>& resampled, std::size_t channels) {
    const std::size_t frames = reference.size() / channels;
    Require(resampled.size() / channels == 2 * frames - 4);
    const auto at = [&](std::ptrdiff_t frame, std::size_t channel) { return static_cast<double>(reference[static_cast<std::size_t>(std::max<std::ptrdiff_t>(frame, 0)) * channels + channel]); };
    for (std::size_t frame = 0; frame < resampled.size() / channels; ++frame) {
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const auto source = static_cast<std::ptrdiff_t>(frame / 2);
            const double midpoint = (-at(source - 1, channel) + 9.0 * at(source, channel) + 9.0 * at(source + 1, channel) - at(source + 2, channel)) / 16.0;
            if (frame % 2 == 0) Require(resampled[frame * channels + channel] == reference[frame / 2 * channels + channel]);
            else Require(std::fabs(resampled[frame * channels + channel] - midpoint) <= 1.5);
        }
    }
}

void ResampledMp3Job(std::uint32_t context, std::uint32_t instance, const std::uint8_t* input, std::size_t inputSize, std::vector<std::int16_t>& pcm, DecodeSideband& sideband, float ratio = 0.5f, std::size_t outputBytes = 0) {
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t setResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetResampleParameters(&info, instance, ratio, 1, setResult) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, input, inputSize, pcm.data(), outputBytes != 0 ? outputBytes : pcm.size() * sizeof(std::int16_t), &sideband) == 0);
    Submit(context, info);
    Require(setResult[0] == 0);
}

void TestMp3ChannelChangeAfterResamplerDrain(std::uint32_t context) {
    constexpr std::size_t frameSamples = 1152;
    constexpr std::size_t resampledFrames = 2 * frameSamples - 4;
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::int16_t> pcm(4 * frameSamples);
    DecodeSideband mono{};
    ResampledMp3Job(context, instance, MP3_MONO, 96, pcm, mono);
    Require(mono.result == 0 && mono.inputConsumed == 96 && mono.outputWritten == static_cast<std::int32_t>(resampledFrames * sizeof(std::int16_t)));
    Require(GetResampleInfo(context, instance).samples != 0);
    DecodeSideband stereo{};
    ResampledMp3Job(context, instance, MP3_STEREO, sizeof(MP3_STEREO), pcm, stereo);
    Require(stereo.result == 0 && stereo.inputConsumed == static_cast<std::int32_t>(sizeof(MP3_STEREO)) &&
            stereo.outputWritten == static_cast<std::int32_t>(resampledFrames * 2 * sizeof(std::int16_t)));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestMp3PassthroughAfterChannelChange(std::uint32_t context) {
    constexpr std::size_t frameSamples = 1152;
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &instance) == 0);
    std::vector<std::int16_t> pcm(4 * frameSamples, -12345);
    DecodeSideband mono{};
    ResampledMp3Job(context, instance, MP3_MONO, 96, pcm, mono);
    Require(mono.result == 0 && mono.inputConsumed == 96 && GetResampleInfo(context, instance).samples != 0);
    std::fill(pcm.begin(), pcm.end(), static_cast<std::int16_t>(-12345));
    DecodeSideband small{};
    ResampledMp3Job(context, instance, MP3_STEREO, sizeof(MP3_STEREO), pcm, small, 1.0f, 2 * sizeof(std::int16_t));
    Require(small.result == 0x10 && small.inputConsumed == 0 && small.outputWritten == 0 && pcm[0] == -12345);
    DecodeSideband stereo{};
    ResampledMp3Job(context, instance, MP3_STEREO, sizeof(MP3_STEREO), pcm, stereo, 1.0f);
    Require(stereo.result == 0 && stereo.inputConsumed == static_cast<std::int32_t>(sizeof(MP3_STEREO)) &&
            stereo.outputWritten == static_cast<std::int32_t>(frameSamples * 2 * sizeof(std::int16_t)) && pcm[2 * frameSamples] == -12345);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestResampleOpus(std::uint32_t context) {
    const std::uint32_t plain = CreateOpus(context);
    const auto reference = Stream(context, plain, OPUS_STEREO, sizeof(OPUS_STEREO), 2, 960, 0);
    Require(reference.pcm.size() / 2 >= 960 * 4);

    const std::uint32_t unity = CreateOpus(context);
    const auto passthrough = Stream(context, unity, OPUS_STEREO, sizeof(OPUS_STEREO), 2, 512, 1.0f);
    Require(passthrough.pcm == reference.pcm);
    Require(passthrough.afterFirstJob.result == 0 && passthrough.afterFirstJob.internalResult == 0 && passthrough.afterFirstJob.ratio == 1.0f && passthrough.afterFirstJob.samples == 960 - 512);
    for (const auto word : passthrough.afterFirstJob.reserved) Require(word == 0);
    Require(passthrough.atEnd.samples == 0);

    const std::uint32_t faster = CreateOpus(context);
    const auto decimated = Stream(context, faster, OPUS_STEREO, sizeof(OPUS_STEREO), 2, 512, 2.0f);
    RequireDecimated(reference.pcm, decimated.pcm, 2, 2);
    Require(decimated.afterFirstJob.ratio == 2.0f && decimated.afterFirstJob.samples == 2);
    Require(decimated.atEnd.result == 0 && decimated.atEnd.samples >= 0 && decimated.atEnd.samples <= 2);

    for (const float ratio : {0x1p32f, 0x1p63f, std::nextafter(0x1p64f, 0.0f), 0x1p64f, std::numeric_limits<float>::max()}) {
        const std::uint32_t extreme = CreateOpus(context);
        const auto skipped = Stream(context, extreme, OPUS_STEREO, sizeof(OPUS_STEREO), 2, 512, ratio);
        Require(skipped.pcm.size() == 2);
        Require(skipped.pcm[0] == reference.pcm[0] && skipped.pcm[1] == reference.pcm[1]);
        Require(skipped.atEnd.result == 0 && skipped.atEnd.samples == 0);
        Require(sceAjmInstanceDestroy(context, extreme) == 0);
    }

    const std::uint32_t slower = CreateOpus(context);
    const auto interpolated = Stream(context, slower, OPUS_STEREO, sizeof(OPUS_STEREO), 2, 512, 0.5f);
    RequireInterpolated(reference.pcm, interpolated.pcm, 2);
    Require(interpolated.shortJobs == 0 && passthrough.shortJobs == 0);
    Require(interpolated.afterFirstJob.ratio == 0.5f && interpolated.afterFirstJob.samples == 960 - 256);
    Require(interpolated.atEnd.samples >= 0 && interpolated.atEnd.samples <= 2);

    const std::uint32_t hades = CreateOpus(context);
    const auto pitched = Stream(context, hades, OPUS_STEREO, sizeof(OPUS_STEREO), 2, 512, 0.890899f);
    const double expected = static_cast<double>(reference.pcm.size() / 2 - 2) / 0.890899;
    Require(std::fabs(static_cast<double>(pitched.pcm.size() / 2) - expected) <= 2.0);

    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t result[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    for (const float bad : {0.0f, -1.0f, std::nanf(""), INFINITY}) Require(sceAjmBatchJobSetResampleParameters(&info, slower, bad, 1, result) == static_cast<int>(0x80930005));
    Require(info.offset == 0);

    const std::size_t firstPacket = 2 + (OPUS_STEREO[0] | (std::size_t{OPUS_STEREO[1]} << 8u));
    const auto clear = [&] {
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobClearContext(&info, slower, result) == 0);
        Submit(context, info);
        Require(result[0] == 0 && GetResampleInfo(context, slower).samples == 0);
    };
    clear();
    const auto before = Stream(context, slower, OPUS_STEREO, firstPacket, 2, 512, 0.5f);
    Require(before.pcm.size() / 2 == 2 * 960 - 4);
    clear();
    const auto after = Stream(context, slower, OPUS_STEREO, firstPacket, 2, 512, 0.5f);
    Require(after.pcm == before.pcm);

    const std::uint32_t switched = CreateOpus(context);
    const auto head = Stream(context, switched, OPUS_STEREO, 2 + (OPUS_STEREO[0] | (std::size_t{OPUS_STEREO[1]} << 8u)), 2, 512, 1.0f);
    Require(head.jobs >= 1 && head.pcm.size() == 960 * 2);
    const std::uint32_t resumed = CreateOpus(context);
    std::vector<std::int16_t> pcm(512 * 2);
    DecodeSideband first{};
    RunDecode(context, resumed, OPUS_STEREO, sizeof(OPUS_STEREO), pcm.data(), pcm.size() * sizeof(std::int16_t), first);
    Require(first.result == 0 && first.outputWritten == 512 * 2 * 2 && GetResampleInfo(context, resumed).samples == 960 - 512);
    ResampleInfo pending{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetResampleParameters(&info, resumed, 2.0f, 0, result) == 0);
    Require(sceAjmBatchJobGetResampleInfo(&info, resumed, &pending) == 0);
    Submit(context, info);
    Require(result[0] == 0 && pending.result == 0 && pending.ratio == 2.0f && pending.samples == 960 - 512);
    std::vector<std::int16_t> rest(pcm.begin(), pcm.end());
    const auto tail = Stream(context, resumed, OPUS_STEREO + first.inputConsumed, sizeof(OPUS_STEREO) - static_cast<std::size_t>(first.inputConsumed), 2, 512, 2.0f);
    const std::vector<std::int16_t> later(reference.pcm.begin() + 512 * 2, reference.pcm.end());
    RequireDecimated(later, tail.pcm, 2, 2);
    Require(std::equal(rest.begin(), rest.end(), reference.pcm.begin()));

    const auto unknown = GetResampleInfo(context, 0x3FFF);
    Require(unknown.result == 4);

    for (const std::uint32_t instance : {plain, unity, faster, slower, hades, switched, resumed}) Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestResampledRefusedDrainKeepsFrames(std::uint32_t context) {
    const std::uint32_t reference = CreateOpus(context);
    const auto expected = Stream(context, reference, OPUS_STEREO, sizeof(OPUS_STEREO), 2, 512, 0.5f);
    const std::uint32_t instance = CreateOpus(context);
    std::vector<std::int16_t> pcm(512 * 2);
    const std::size_t pcmBytes = pcm.size() * sizeof(std::int16_t);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t setResult[2] = {-1, -1};
    DecodeSideband first{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetResampleParameters(&info, instance, 0.5f, 1, setResult) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, OPUS_STEREO, sizeof(OPUS_STEREO), pcm.data(), pcmBytes, &first) == 0);
    Submit(context, info);
    Require(setResult[0] == 0 && first.result == 0 && first.outputWritten == 512 * 2 * 2);
    std::vector<std::int16_t> produced(pcm.begin(), pcm.end());
    const auto offset = static_cast<std::size_t>(first.inputConsumed);
    DecodeSideband refused{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetResampleParameters(&info, instance, 0.5f, 1, setResult) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, OPUS_STEREO + offset, sizeof(OPUS_STEREO) - offset, reinterpret_cast<void*>(std::uintptr_t{0x10}), pcmBytes, &refused) == 0);
    Require(BatchFailure(context, info) == "AJM job output buffer is unwritable");
    const auto rest = Stream(context, instance, OPUS_STEREO + offset, sizeof(OPUS_STEREO) - offset, 2, 512, 0.5f);
    produced.insert(produced.end(), rest.pcm.begin(), rest.pcm.end());
    Require(produced == expected.pcm);
    Require(sceAjmInstanceDestroy(context, reference) == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestResampledRefusedLaterBufferKeepsFrames(std::uint32_t context) {
    const std::uint32_t reference = CreateOpus(context);
    const auto expected = Stream(context, reference, OPUS_STEREO, sizeof(OPUS_STEREO), 2, 512, 0.5f);
    const std::uint32_t instance = CreateOpus(context);
    std::vector<std::int16_t> pcm(512 * 2);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t setResult[2] = {-1, -1};
    DecodeSideband first{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetResampleParameters(&info, instance, 0.5f, 1, setResult) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, OPUS_STEREO, sizeof(OPUS_STEREO), pcm.data(), pcm.size() * sizeof(std::int16_t), &first) == 0);
    Submit(context, info);
    Require(setResult[0] == 0 && first.result == 0 && first.outputWritten == 512 * 2 * 2);
    std::vector<std::int16_t> produced(pcm.begin(), pcm.end());
    const auto offset = static_cast<std::size_t>(first.inputConsumed);
    std::vector<std::int16_t> head(256 * 2);
    const AjmBuffer input{const_cast<std::uint8_t*>(OPUS_STEREO + offset), sizeof(OPUS_STEREO) - offset};
    const AjmBuffer outputs[2] = {{head.data(), head.size() * sizeof(std::int16_t)}, {reinterpret_cast<void*>(std::uintptr_t{0x10}), 256 * 2 * sizeof(std::int16_t)}};
    DecodeSideband refused{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetResampleParameters(&info, instance, 0.5f, 1, setResult) == 0);
    Require(sceAjmBatchJobDecodeSplit(&info, instance, &input, 1, outputs, 2, &refused) == 0);
    Require(BatchFailure(context, info) == "AJM job output buffer is unwritable");
    produced.insert(produced.end(), head.begin(), head.end());
    const auto rest = Stream(context, instance, OPUS_STEREO + offset, sizeof(OPUS_STEREO) - offset, 2, 512, 0.5f);
    produced.insert(produced.end(), rest.pcm.begin(), rest.pcm.end());
    Require(produced == expected.pcm);
    Require(sceAjmInstanceDestroy(context, reference) == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestResampleMp3(std::uint32_t context) {
    std::uint32_t plain = 0;
    std::uint32_t faster = 0;
    std::uint32_t slower = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &plain) == 0 && sceAjmInstanceCreate(context, 0, 0, &faster) == 0 && sceAjmInstanceCreate(context, 0, 0, &slower) == 0);
    const auto reference = Stream(context, plain, MP3_MONO, sizeof(MP3_MONO), 1, 1152, 0);
    Require(reference.pcm.size() == 1152 * 6);
    RequireDecimated(reference.pcm, Stream(context, faster, MP3_MONO, sizeof(MP3_MONO), 1, 512, 2.0f).pcm, 1, 2);
    const auto interpolated = Stream(context, slower, MP3_MONO, sizeof(MP3_MONO), 1, 512, 0.5f);
    RequireInterpolated(reference.pcm, interpolated.pcm, 1);
    Require(interpolated.shortJobs == 0);
    for (const std::uint32_t instance : {plain, faster, slower}) Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestResampleParametersEx(std::uint32_t context) {
    std::uint32_t plain = 0;
    std::uint32_t extended = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &plain) == 0 && sceAjmInstanceCreate(context, 0, 0, &extended) == 0);
    std::vector<std::int16_t> plainPcm(512);
    std::vector<std::int16_t> extendedPcm(512);
    for (const bool ex : {false, true}) {
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        std::int64_t setResult[2] = {-1, -1};
        DecodeSideband sideband{};
        auto& pcm = ex ? extendedPcm : plainPcm;
        const auto instance = ex ? extended : plain;
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        if (ex) Require(sceAjmBatchJobSetResampleParametersEx(&info, instance, 2.0f, 0.0f, 1, setResult) == 0);
        else Require(sceAjmBatchJobSetResampleParameters(&info, instance, 2.0f, 1, setResult) == 0);
        Require(sceAjmBatchJobDecode(&info, instance, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcm.size() * sizeof(std::int16_t), &sideband) == 0);
        Submit(context, info);
        Require(setResult[0] == 0 && sideband.result == 0);
    }
    Require(extendedPcm == plainPcm);
    Require(GetResampleInfo(context, extended).ratio == 2.0f && GetResampleInfo(context, extended).samples == GetResampleInfo(context, plain).samples);

    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    std::int64_t result[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    for (const float bad : {0.0f, -1.0f, std::nanf(""), INFINITY}) Require(sceAjmBatchJobSetResampleParametersEx(&info, extended, bad, 0.0f, 1, result) == static_cast<int>(0x80930005));
    for (const float bad : {std::nanf(""), INFINITY, -INFINITY}) Require(sceAjmBatchJobSetResampleParametersEx(&info, extended, 1.0f, bad, 1, result) == static_cast<int>(0x80930005));

    std::uint32_t ramped = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &ramped) == 0);
    std::vector<std::int16_t> rampedPcm(512);
    {
        std::vector<std::uint8_t> rampBatch(4096);
        AjmBatchInfo rampInfo{};
        std::int64_t setResult[2] = {-1, -1};
        DecodeSideband sideband{};
        Require(sceAjmBatchInitialize(rampBatch.data(), rampBatch.size(), &rampInfo) == 0);
        Require(sceAjmBatchJobSetResampleParametersEx(&rampInfo, ramped, 1.0f, 0.001f, 1, setResult) == 0);
        Require(sceAjmBatchJobDecode(&rampInfo, ramped, MP3_MONO, sizeof(MP3_MONO), rampedPcm.data(), rampedPcm.size() * sizeof(std::int16_t), &sideband) == 0);
        Submit(context, rampInfo);
        Require(setResult[0] == 0 && sideband.result == 0 && sideband.outputWritten == 512 * 2);
    }
    const auto resampleInfo = GetResampleInfo(context, ramped);
    Require(std::abs(resampleInfo.ratio - 1.512f) < 0.001f && rampedPcm != plainPcm);
    Require(sceAjmInstanceDestroy(context, plain) == 0 && sceAjmInstanceDestroy(context, extended) == 0 && sceAjmInstanceDestroy(context, ramped) == 0);
}

const std::uint8_t AT9_MONO_SILENT_SUPERFRAME[] = {
    0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x80, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

void TestResampleAt9(std::uint32_t context) {
    const auto create = [&] {
        std::uint32_t instance = 0;
        Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
        const std::uint8_t config[8] = {0xFE, 0x70, 0x1F, 0xF0};
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        std::int32_t result[2] = {-1, -1};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobInitialize(&info, instance, config, sizeof(config), result) == 0);
        Submit(context, info);
        Require(result[0] == 0);
        return instance;
    };
    std::vector<std::uint8_t> stream(1024 * 3, 0);
    for (std::size_t superframe = 0; superframe < 3; ++superframe) std::memcpy(stream.data() + superframe * 1024, AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    const std::uint32_t plain = create();
    const std::uint32_t faster = create();
    const std::uint32_t slower = create();
    const auto reference = Stream(context, plain, stream.data(), stream.size(), 1, 256, 0);
    Require(reference.pcm.size() == 3 * 4 * 256);
    const auto decimated = Stream(context, faster, stream.data(), stream.size(), 1, 512, 2.0f);
    RequireDecimated(reference.pcm, decimated.pcm, 1, 2);
    Require(decimated.atEnd.samples == 2);
    const auto interpolated = Stream(context, slower, stream.data(), stream.size(), 1, 256, 0.5f);
    RequireInterpolated(reference.pcm, interpolated.pcm, 1);
    Require(interpolated.shortJobs == 0 && interpolated.afterFirstJob.samples == 256 - 256 / 2 && interpolated.atEnd.samples == 2);
    for (const std::uint32_t instance : {plain, faster, slower}) Require(sceAjmInstanceDestroy(context, instance) == 0);
}

struct At9Run {
    DecodeSideband stream;
    std::uint32_t frames;
    std::uint32_t reserved;
};

At9Run RunAt9Job(std::uint32_t context, std::uint32_t instance, std::uint64_t flags, const std::uint8_t* input, std::size_t inputSize, std::size_t pcmSamples = 1024) {
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    constexpr std::uint64_t sidebandStream = 1ull << 47;
    std::vector<std::uint8_t> batch(4096);
    std::vector<std::int16_t> pcm(pcmSamples);
    At9Run decoded{{-1, -1, 0, 0, 0}, 0, 0};
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    const std::size_t sidebandSize = (flags & runMultipleFrames) != 0 ? sizeof(decoded) : sizeof(decoded.stream);
    Require(sceAjmBatchJobRun(&info, instance, sidebandStream | flags, input, inputSize, pcm.data(), pcm.size() * sizeof(std::int16_t), &decoded, sidebandSize) == 0);
    Submit(context, info);
    Require(decoded.stream.result == 0 || decoded.stream.result == 0x8 || decoded.stream.result == 0x18);
    return decoded;
}

void TestAt9GaplessSegments(std::uint32_t context) {
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    std::vector<std::uint8_t> stream(2048, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::memcpy(stream.data() + 1024, AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    const auto start = [&](std::uint32_t total) {
        std::uint32_t instance = 0;
        Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
        const At9Control control{{total, 0, 0}, {0xFE, 0x70, 0x1F, 0xF0}, 0};
        std::int32_t result[2] = {-1, -1};
        RunControl(context, instance, CONTROL_START, &control, sizeof(control), result);
        Require(result[0] == 0);
        return instance;
    };
    const auto seek = [&](std::uint32_t instance, std::uint32_t total, int reset) {
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        const GaplessDecode gapless{total, 0, 0};
        std::int32_t result[2] = {-1, -1};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobSetGaplessDecode(&info, instance, &gapless, reset, result) == 0);
        Submit(context, info);
        Require(result[0] == 0);
    };

    std::uint32_t instance = start(512);
    const auto first = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(first.stream.outputWritten == 512 * 2 && first.stream.totalDecodedSamples == 512);
    Require(first.stream.inputConsumed == 1024 && first.frames == 4);
    const auto second = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(second.stream.outputWritten == 0 && second.stream.totalDecodedSamples == 512);
    Require(second.stream.inputConsumed == 1024 && second.frames == 4);
    seek(instance, 512, 0);
    const auto unchanged = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(unchanged.stream.outputWritten == 0 && unchanged.stream.totalDecodedSamples == 512 && unchanged.stream.inputConsumed == 1024);
    seek(instance, 512, 1);
    const auto restarted = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(restarted.stream.outputWritten == 512 * 2 && restarted.stream.totalDecodedSamples == 512 && restarted.stream.inputConsumed == 1024);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    instance = start(300);
    const auto inside = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(inside.stream.outputWritten == 300 * 2 && inside.stream.totalDecodedSamples == 300);
    Require(inside.stream.inputConsumed == 1024 && inside.frames == 4);
    const auto after = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(after.stream.outputWritten == 0 && after.stream.totalDecodedSamples == 300 && after.stream.inputConsumed == 1024);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    instance = start(1500);
    const auto across = RunAt9Job(context, instance, runMultipleFrames, stream.data(), stream.size(), 2048);
    Require(across.stream.outputWritten == 1500 * 2 && across.stream.totalDecodedSamples == 1500);
    Require(across.stream.inputConsumed == 2048 && across.frames == 8);
    const auto beyond = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(beyond.stream.outputWritten == 0 && beyond.stream.totalDecodedSamples == 1500 && beyond.stream.inputConsumed == 1024);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    instance = start(1100);
    const auto whole = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(whole.stream.outputWritten == 1024 * 2 && whole.stream.totalDecodedSamples == 1024);
    const auto tail = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(tail.stream.outputWritten == 76 * 2 && tail.stream.totalDecodedSamples == 1100 && tail.stream.inputConsumed == 1024);
    const auto none = RunAt9Job(context, instance, runMultipleFrames, stream.data(), 1024);
    Require(none.stream.outputWritten == 0 && none.stream.totalDecodedSamples == 1100 && none.stream.inputConsumed == 1024);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestAt9GaplessFitsTrimmedOutput(std::uint32_t context) {
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    constexpr std::uint64_t sidebandStream = 1ull << 47;
    constexpr std::int16_t untouched = -12345;
    std::vector<std::uint8_t> stream(1024, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    const auto start = [&](std::uint32_t total, std::uint16_t skip) {
        std::uint32_t instance = 0;
        Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
        const At9Control control{{total, skip, 0}, {0xFE, 0x70, 0x1F, 0xF0}, 0};
        std::int32_t result[2] = {-1, -1};
        RunControl(context, instance, CONTROL_START, &control, sizeof(control), result);
        Require(result[0] == 0);
        return instance;
    };
    const auto run = [&](std::uint32_t instance, std::size_t offset, std::size_t capacity) {
        std::vector<std::uint8_t> batch(4096);
        std::vector<std::int16_t> pcm(capacity + 1, untouched);
        At9Run decoded{{-1, -1, 0, 0, 0}, 0, 0};
        AjmBatchInfo info{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobRun(&info, instance, sidebandStream | runMultipleFrames, stream.data() + offset, stream.size() - offset, pcm.data(), capacity * sizeof(pcm[0]), &decoded, sizeof(decoded)) == 0);
        Submit(context, info);
        Require(pcm[capacity] == untouched);
        return decoded;
    };

    std::uint32_t instance = start(300, 0);
    const auto exact = run(instance, 0, 300);
    if (exact.stream.outputWritten != 300 * 2) throw std::runtime_error("ATRAC9 gapless total of 300 samples wrote " + std::to_string(exact.stream.outputWritten) + " of 600 bytes, result " + std::to_string(exact.stream.result));
    Require(exact.stream.result == 0x8 && exact.stream.inputConsumed == 1024 && exact.stream.totalDecodedSamples == 300 && exact.frames == 4);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    instance = start(300, 0);
    const auto shortOutput = run(instance, 0, 299);
    Require(shortOutput.stream.result == 0x10 && shortOutput.stream.outputWritten == 256 * 2 && shortOutput.stream.totalDecodedSamples == 256 && shortOutput.frames == 1);
    const auto rest = run(instance, static_cast<std::size_t>(shortOutput.stream.inputConsumed), 44);
    Require(rest.stream.result == 0x8 && rest.stream.outputWritten == 44 * 2 && rest.stream.totalDecodedSamples == 300 && rest.frames == 3);
    Require(shortOutput.stream.inputConsumed + rest.stream.inputConsumed == 1024);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    constexpr std::uint16_t skip = 3 * 256 + 100;
    instance = start(0, skip);
    const auto skipped = run(instance, 0, 1024 - skip);
    Require(skipped.stream.result == 0x18 && skipped.stream.inputConsumed == 1024 && skipped.stream.outputWritten == (1024 - skip) * 2 && skipped.stream.totalDecodedSamples == 1024 - skip && skipped.frames == 4);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}
void TestAt9GaplessResetRestartsTotal(std::uint32_t context) {
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    std::vector<std::uint8_t> stream(1024, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    const At9Control start{{0, 0, 0}, {0xFE, 0x70, 0x1F, 0xF0}, 0};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_START, &start, sizeof(start), result);
    Require(result[0] == 0);
    const auto first = RunAt9Job(context, instance, runMultipleFrames, stream.data(), stream.size());
    Require(first.stream.outputWritten == 1024 * 2 && first.stream.totalDecodedSamples == 1024);

    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    const GaplessDecode seek{512, 0, 0};
    std::int32_t setResult[2] = {-1, -1};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetGaplessDecode(&info, instance, &seek, 1, setResult) == 0);
    Submit(context, info);
    Require(setResult[0] == 0);
    const auto second = RunAt9Job(context, instance, runMultipleFrames, stream.data(), stream.size());
    Require(second.stream.outputWritten == 512 * 2 && second.stream.totalDecodedSamples == 512);

    const GaplessDecode longer{1024, 0, 0};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobSetGaplessDecode(&info, instance, &longer, 0, setResult) == 0);
    Submit(context, info);
    Require(setResult[0] == 0);
    const auto third = RunAt9Job(context, instance, runMultipleFrames, stream.data(), stream.size());
    Require(third.stream.totalDecodedSamples == 512 + static_cast<std::uint64_t>(third.stream.outputWritten) / 2);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestAt9RunDecodesWholeInput(std::uint32_t context) {
    std::vector<std::uint8_t> stream(1024, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    const At9Control start{{0, 0, 0}, {0xFE, 0x70, 0x1F, 0xF0}, 0};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_START, &start, sizeof(start), result);
    Require(result[0] == 0);
    const auto run = RunAt9Job(context, instance, 0, stream.data(), stream.size());
    Require(run.stream.result == 0x18 && static_cast<std::size_t>(run.stream.inputConsumed) == stream.size() && run.stream.outputWritten == 1024 * 2);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

std::vector<std::uint8_t> At9File(std::uint32_t total, std::uint32_t encoderDelay) {
    std::vector<std::uint8_t> file;
    const auto text = [&](const char* tag) { file.insert(file.end(), tag, tag + 4); };
    const auto word = [&](std::uint32_t value) { for (unsigned shift = 0; shift < 32; shift += 8) file.push_back(static_cast<std::uint8_t>(value >> shift)); };
    text("RIFF"); word(4 + 8 + 52 + 8 + 12 + 8 + 1024); text("WAVE");
    text("fmt "); word(52);
    word(0x0001FFFE); word(48000); word(12000); word(256); word(0x01000022); word(0x4);
    const std::uint8_t guid[16] = {0xD2, 0x42, 0xE1, 0x47, 0xBA, 0x36, 0x8D, 0x4D, 0x88, 0xFC, 0x61, 0x65, 0x4F, 0x8C, 0x83, 0x6C};
    file.insert(file.end(), guid, guid + sizeof(guid));
    word(1); word(0xF01F70FE); word(0);
    text("fact"); word(12); word(total); word(encoderDelay + 7); word(encoderDelay);
    text("data"); word(1024);
    file.resize(file.size() + 1024, 0);
    std::memcpy(file.data() + file.size() - 1024, AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    return file;
}

void TestAt9InitializeFromRiff(std::uint32_t context) {
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    constexpr std::uint64_t parseRiffHeader = 1ull << 32;
    const auto run = [&](std::uint32_t instance, const std::uint8_t* input, std::size_t inputSize, std::size_t room = 4096) {
        std::vector<std::uint8_t> batch(4096);
        std::vector<std::int16_t> pcm(room);
        DecodeSideband sideband{-1, -1, 0, 0, 0};
        AjmBatchInfo info{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobRun(&info, instance, (1ull << 47) | runMultipleFrames, input, inputSize, pcm.data(), pcm.size() * sizeof(std::int16_t), &sideband, sizeof(sideband)) == 0);
        Submit(context, info);
        return sideband;
    };
    const auto file = At9File(700, 100);
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, parseRiffHeader | 0x41, &instance) == 0);
    Require(run(instance, file.data() + file.size() - 1024, 1024).result == 1);
    const auto first = run(instance, file.data(), file.size());
    Require((first.result & 0x7) == 0 && static_cast<std::size_t>(first.inputConsumed) == file.size());
    Require(first.outputWritten == 700 * 2 && first.totalDecodedSamples == 700);
    const auto next = At9File(0, 0);
    const auto second = run(instance, next.data(), next.size());
    Require((second.result & 0x7) == 0 && second.outputWritten == 1024 * 2 && second.totalDecodedSamples == 1024);
    const auto raw = run(instance, next.data() + next.size() - 1024, 1024);
    Require((raw.result & 0x7) == 0 && raw.outputWritten == 1024 * 2 && raw.totalDecodedSamples == 2048);
    auto invalid = next;
    std::fill_n(invalid.begin() + 64, 4, std::uint8_t{0});
    const auto kept = run(instance, invalid.data(), invalid.size());
    Require((kept.result & 0x7) == 0 && kept.outputWritten == 1024 * 2 && kept.totalDecodedSamples == 3072);
    const auto resumed = run(instance, next.data() + next.size() - 1024, 1024);
    Require((resumed.result & 0x7) == 0 && resumed.outputWritten == 1024 * 2 && resumed.totalDecodedSamples == 4096);
    auto unsupported = next;
    unsupported[65] = 0x0C;
    const auto refused = run(instance, unsupported.data(), unsupported.size());
    Require((refused.result & 0x7) == 0 && refused.outputWritten == 1024 * 2 && refused.totalDecodedSamples == 5120);
    const auto continued = run(instance, next.data() + next.size() - 1024, 1024);
    Require((continued.result & 0x7) == 0 && continued.outputWritten == 1024 * 2 && continued.totalDecodedSamples == 6144);
    auto joined = file;
    joined.insert(joined.end(), next.begin(), next.end());
    const auto both = run(instance, joined.data(), joined.size());
    Require((both.result & 0x7) == 0 && static_cast<std::size_t>(both.inputConsumed) == joined.size() && both.outputWritten == (700 + 1024) * 2 && both.totalDecodedSamples == 1024);
    joined = file;
    joined.insert(joined.end(), file.begin(), file.end() - 1024);
    const auto headerOnly = run(instance, joined.data(), joined.size());
    Require(headerOnly.result == 0x8 && static_cast<std::size_t>(headerOnly.inputConsumed) == joined.size() && headerOnly.outputWritten == 700 * 2);
    auto smaller = At9File(0, 0);
    smaller[66] = 0x0F;
    smaller.resize(smaller.size() - 512);
    smaller[smaller.size() - 515] = 0x02;
    joined = file;
    joined.insert(joined.end(), smaller.begin(), smaller.end());
    const auto changed = run(instance, joined.data(), joined.size());
    Require((changed.result & 0x7) == 0 && static_cast<std::size_t>(changed.inputConsumed) == joined.size() && changed.outputWritten == (700 + 1024) * 2 && changed.totalDecodedSamples == 1024);
    auto slower = At9File(0, 0);
    slower[65] = 0x60;
    joined = file;
    joined.insert(joined.end(), slower.begin(), slower.end());
    const auto stopped = run(instance, joined.data(), joined.size());
    Require((stopped.result & 0x7) == 0 && static_cast<std::size_t>(stopped.inputConsumed) == file.size() && stopped.outputWritten == 700 * 2 && stopped.totalDecodedSamples == 700);
    const auto restarted = run(instance, joined.data() + file.size(), slower.size());
    Require((restarted.result & 0x7) == 0 && static_cast<std::size_t>(restarted.inputConsumed) == slower.size() && restarted.outputWritten == 1024 * 2 && restarted.totalDecodedSamples == 1024);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    auto withoutFact = next;
    withoutFact.erase(withoutFact.begin() + 72, withoutFact.begin() + 92);
    Require(sceAjmInstanceCreate(context, 1, parseRiffHeader | 0x41, &instance) == 0);
    const auto limit = [&] {
        const GaplessDecode gapless{700, 100, 0};
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        std::int32_t result[2] = {-1, -1};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobSetGaplessDecode(&info, instance, &gapless, 1, result) == 0);
        Submit(context, info);
        Require(result[0] == 0);
    };
    limit();
    Require(run(instance, withoutFact.data(), withoutFact.size()).outputWritten == 700 * 2);
    Require(run(instance, withoutFact.data(), withoutFact.size()).outputWritten == 0);
    limit();
    Require(run(instance, withoutFact.data(), withoutFact.size()).outputWritten == 700 * 2);
    Require(run(instance, file.data(), file.size()).outputWritten == 700 * 2);
    Require(run(instance, withoutFact.data(), withoutFact.size()).outputWritten == 1024 * 2);
    Require(run(instance, file.data(), file.size()).outputWritten == 700 * 2);
    const GaplessDecode rejected{600, 50, 0};
    std::int32_t controlResult[2] = {-1, -1};
    RunControl(context, instance, SIDEBAND_GAPLESS_DECODE, &rejected, sizeof(rejected), controlResult);
    Require(controlResult[0] == 4);
    Require(run(instance, withoutFact.data(), withoutFact.size()).outputWritten == 1024 * 2);
    limit();
    Require(run(instance, withoutFact.data(), withoutFact.size()).outputWritten == 700 * 2);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    const auto resampled = [&](bool together, std::size_t room, const std::vector<std::uint8_t>& following) {
        std::uint32_t target = 0;
        Require(sceAjmInstanceCreate(context, 1, parseRiffHeader | 0x41, &target) == 0);
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        std::int32_t result[2] = {-1, -1};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobSetResampleParameters(&info, target, 0.5f, 1, result) == 0);
        Submit(context, info);
        Require(result[0] == 0);
        std::vector<std::vector<std::uint8_t>> inputs{file, following};
        if (together) {
            inputs[0].insert(inputs[0].end(), following.begin(), following.end());
            inputs.pop_back();
        }
        std::size_t written = 0;
        for (const auto& input : inputs) {
            std::size_t offset = 0;
            for (int job = 0; offset < input.size(); ++job) {
                Require(job < 128);
                const auto part = run(target, input.data() + offset, input.size() - offset, job % 2 == 0 ? room : 0);
                Require((part.result & 0x7) == 0);
                offset += static_cast<std::size_t>(part.inputConsumed);
                written += static_cast<std::size_t>(part.outputWritten);
            }
        }
        for (;;) {
            const auto rest = run(target, nullptr, 0, room);
            if (rest.outputWritten == 0) break;
            written += static_cast<std::size_t>(rest.outputWritten);
        }
        Require(sceAjmInstanceDestroy(context, target) == 0);
        return written;
    };
    for (const std::size_t room : {4096u, 340u}) {
        for (const bool together : {false, true}) {
            Require(resampled(together, room, next) == 3444 * sizeof(std::int16_t));
            Require(resampled(together, room, slower) == (1396 + 2044) * sizeof(std::int16_t));
        }
    }

    Require(sceAjmInstanceCreate(context, 1, 0x41, &instance) == 0);
    Require(run(instance, file.data(), file.size()).result == 1);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestStrError() {
    const char* const expected[] = {
        "context does not exist", "instance does not exist", "batch does not exist", "invalid parameter",
        "not enough memory", "not enough resources", "codec is not supported",
        "codec is already registered in the context", "codec is not registered in the context",
        "wrong revision in the flags", "flag is not supported", "busy", "priority is invalid", "in progress",
        "operation cannot be performed at the moment", "malformed batch", "error at job creation",
        "invalid opcode", "priority violation", "buffer is too big", "invalid address", "batch was cancelled",
        "specified memory area is already registered", "specified memory area is not registered",
    };
    static_assert(sizeof(expected) / sizeof(expected[0]) == 24);
    for (std::uint32_t i = 0; i < 24; ++i) {
        const int code = static_cast<int>(0x80930002u + i);
        const char* text = sceAjmStrError(code);
        Require(text != nullptr && std::strcmp(text, expected[i]) == 0);
        Require(sceAjmStrError(code) == text);
    }
    const char* ok = sceAjmStrError(0);
    Require(ok != nullptr && std::strcmp(ok, "ok") == 0);
    for (std::uint32_t code : {0x80930000u, 0x80930001u, 0x8093001au, 0x8093001bu, 0x8092ffffu, 1u, 0xffffffffu, 0x80020001u, 0x8a6e0001u, 0x7fffffffu}) {
        const char* text = sceAjmStrError(static_cast<int>(code));
        Require(text != nullptr && std::strcmp(text, "(unknown)") == 0);
    }
}

void TestAt9FlagRules(std::uint32_t context) {
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    constexpr std::uint64_t sidebandStream = 1ull << 47;
    std::vector<std::uint8_t> stream(2048, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::memcpy(stream.data() + 1024, AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    const At9Control start{{0, 0, 0}, {0xFE, 0x70, 0x1F, 0xF0}, 0};
    const auto run = [&](std::size_t inputSize, std::size_t roomSamples, At9Run& decoded) {
        std::uint32_t instance = 0;
        Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
        std::int32_t result[2] = {-1, -1};
        RunControl(context, instance, CONTROL_START, &start, sizeof(start), result);
        Require(result[0] == 0);
        std::vector<std::uint8_t> batch(4096);
        std::vector<std::int16_t> pcm(roomSamples + 1);
        AjmBatchInfo info{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobRun(&info, instance, sidebandStream | runMultipleFrames, stream.data(), inputSize, pcm.data(), roomSamples * sizeof(std::int16_t), &decoded, sizeof(decoded)) == 0);
        Submit(context, info);
        Require(sceAjmInstanceDestroy(context, instance) == 0);
    };
    At9Run inputRanOut{{-1, -1, 0, 0, 0}, 0, 0};
    run(1024, 2048, inputRanOut);
    Require(inputRanOut.stream.result == 0x8 && inputRanOut.stream.inputConsumed == 1024 && inputRanOut.stream.outputWritten == 1024 * 2 && inputRanOut.frames == 4);
    At9Run roomRanOut{{-1, -1, 0, 0, 0}, 0, 0};
    run(2048, 1024, roomRanOut);
    Require(roomRanOut.stream.result == 0x10 && roomRanOut.stream.inputConsumed == 1024 && roomRanOut.stream.outputWritten == 1024 * 2 && roomRanOut.frames == 4);
    At9Run halfRoom{{-1, -1, 0, 0, 0}, 0, 0};
    run(1024, 512, halfRoom);
    Require(halfRoom.stream.result == 0x10 && halfRoom.stream.inputConsumed > 0 && halfRoom.stream.inputConsumed < 1024 && halfRoom.stream.outputWritten == 512 * 2 && halfRoom.frames == 2);
    At9Run noRoom{{-1, -1, 0, 0, 0}, 0, 0};
    run(1024, 0, noRoom);
    Require(noRoom.stream.result == 0x10 && noRoom.stream.inputConsumed == 0 && noRoom.stream.outputWritten == 0 && noRoom.frames == 0);
    At9Run both{{-1, -1, 0, 0, 0}, 0, 0};
    run(1024, 1024, both);
    Require(both.stream.result == 0x18 && both.stream.inputConsumed == 1024 && both.stream.outputWritten == 1024 * 2 && both.frames == 4);
}

int StartBuffer(std::uint32_t context, const void* batch, std::size_t size) {
    std::uint32_t id = 0;
    AjmBatchError error{};
    const int started = sceAjmBatchStartBuffer(context, static_cast<const std::uint8_t*>(batch), static_cast<std::uint32_t>(size), 0, &error, &id);
    if (started == 0) Require(sceAjmBatchWait(context, id, 0, &error) == 0);
    return started;
}

void TestAt9GaplessRunStatus(std::uint32_t context) {
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    constexpr std::uint64_t sidebandStream = 1ull << 47;
    std::array<std::uint8_t, 384> stream{};
    for (std::size_t offset = 0; offset < stream.size(); offset += 96) {
        stream[offset] = offset == 0 ? 0 : 0x80;
        stream[offset + 1] = 0x01;
        stream[offset + 2] = 0x45;
        stream[offset + 4] = 0x22;
        stream[offset + 5] = 0x11;
        stream[offset + 6] = 0xA0;
        stream[offset + 51] = 0x20;
    }
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    const At9Control start{{1100, 0, 0}, {0xFE, 0x74, 0x0B, 0xF0}, 0};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_START, &start, sizeof(start), result);
    Require(result[0] == 0);
    const auto partial = RunAt9Job(context, instance, runMultipleFrames, stream.data(), stream.size() - 1, 8192);
    Require(partial.stream.result == 0x8 && partial.stream.inputConsumed == 0 && partial.stream.outputWritten == 0 && partial.frames == 0);
    const auto run = [&](std::int32_t written, std::uint64_t total) {
        const auto decoded = RunAt9Job(context, instance, runMultipleFrames, stream.data(), stream.size(), 8192);
        Require(decoded.stream.inputConsumed == 384 && decoded.frames == 4);
        Require(decoded.stream.outputWritten == written && decoded.stream.totalDecodedSamples == total);
        Require(decoded.stream.result == 0 && decoded.stream.internalResult == 0);
    };
    run(4096, 1024);
    run(304, 1100);
    run(0, 1100);

    std::array<std::uint8_t, 128> batch{};
    std::array<std::int16_t, 8192> pcm{};
    At9Run legacy{};
    result[0] = -1;
    void* at = sceAjmBatchJobControlBufferRa(batch.data(), instance, 1 | CONTROL_START, &start, sizeof(start), result, sizeof(result), &context);
    Require(at == batch.data() + 64);
    at = sceAjmBatchJobRunBufferRa(at, instance, 1 | sidebandStream | runMultipleFrames, stream.data(), stream.size(), pcm.data(), sizeof(pcm), &legacy, sizeof(legacy), nullptr);
    Require(at == batch.data() + batch.size());
    Require(StartBuffer(context, batch.data(), batch.size()) == 0 && result[0] == 0);
    Require(legacy.stream.result == 0x8 && legacy.stream.inputConsumed == 384 && legacy.stream.outputWritten == 4096 && legacy.frames == 4);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

std::uint32_t BatchWord(const std::vector<std::uint8_t>& batch, std::size_t offset) {
    std::uint32_t word = 0;
    std::memcpy(&word, batch.data() + offset, sizeof(word));
    return word;
}

void TestConsoleBufferJobs(std::uint32_t context) {
    constexpr std::uint64_t version = 1;
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    constexpr std::uint64_t sidebandStream = 1ull << 47;
    std::vector<std::uint8_t> stream(2048, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::memcpy(stream.data() + 1024, AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    const At9Control start{{0, 0, 0}, {0xFE, 0x70, 0x1F, 0xF0}, 0};
    std::int32_t result[2] = {-1, -1};
    std::vector<std::int16_t> pcm(2048, 0x55);
    At9Run single{{-1, -1, 0, 0, 0}, 0, 0};
    At9Run split{{-1, -1, 0, 0, 0}, 0, 0};
    const AjmBuffer inputs[2] = {{stream.data() + 1024, 300}, {stream.data() + 1324, 724}};
    const AjmBuffer outputs[2] = {{pcm.data() + 1024, 600 * 2}, {pcm.data() + 1624, 424 * 2}};
    std::vector<std::uint8_t> batch(4096, 0xCD);

    void* at = sceAjmBatchJobControlBufferRa(batch.data(), instance, version | CONTROL_START, &start, sizeof(start), result, sizeof(result), &context);
    Require(at == batch.data() + 64);
    Require(BatchWord(batch, 0) == (0xCC000000u | (instance << 6)) && BatchWord(batch, 4) == 56);
    Require(BatchWord(batch, 8) == 0xCDCDCDC6 && BatchWord(batch, 24) == 0xCDCDCDC2 && BatchWord(batch, 28) == sizeof(start));
    Require(BatchWord(batch, 40) == (0xCC000003u | (0x2000u << 6)) && BatchWord(batch, 44) == 0x6001 && BatchWord(batch, 48) == 0xCDCDCDD2);
    at = sceAjmBatchJobRunBufferRa(at, instance, version | sidebandStream | runMultipleFrames, stream.data(), 1024, pcm.data(), 1024 * 2, &single, sizeof(single), nullptr);
    Require(at == batch.data() + 128);
    Require(BatchWord(batch, 68) == 56 && BatchWord(batch, 72) == 0xCDCDCDC1 && BatchWord(batch, 88) == (0xCC000004u | (0x8000u << 6)) && BatchWord(batch, 96) == 0xCDCDCDD1 && BatchWord(batch, 112) == 0xCDCDCDD2);
    at = sceAjmBatchJobRunSplitBufferRa(at, instance, version | sidebandStream | runMultipleFrames, inputs, 2, outputs, 2, &split, sizeof(split), nullptr);
    Require(at == batch.data() + 224 && BatchWord(batch, 132) == 88);
    Require(StartBuffer(context, batch.data(), static_cast<std::uint8_t*>(at) - batch.data()) == 0);

    Require(result[0] == 0 && result[1] == 0);
    constexpr std::int32_t exactFit = 0x18;
    Require(single.stream.result == exactFit && single.stream.inputConsumed == 1024 && single.stream.outputWritten == 1024 * 2 && single.frames == 4 && single.stream.totalDecodedSamples == 1024);
    Require(split.stream.result == exactFit && split.stream.inputConsumed == 1024 && split.stream.outputWritten == 1024 * 2 && split.frames == 4 && split.stream.totalDecodedSamples == 2048);
    Require(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t sample) { return sample == 0; }));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

class ConsoleBatch {
public:
    void Word(std::uint32_t word) { words.push_back(word); }
    void Chunk(std::uint32_t kind, std::uint32_t payload, std::uint32_t word) {
        Word(kind | (payload << 6));
        Word(word);
    }
    void Buffer(std::uint32_t kind, const void* address, std::size_t size) {
        Chunk(kind, 0, static_cast<std::uint32_t>(size));
        const auto value = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(address));
        Word(static_cast<std::uint32_t>(value));
        Word(static_cast<std::uint32_t>(value >> 32));
    }
    const std::uint32_t* Data() const { return words.data(); }
    std::size_t Bytes() const { return words.size() * sizeof(std::uint32_t); }

private:
    std::vector<std::uint32_t> words;
};

void TestConsoleHandWrittenJobs(std::uint32_t context) {
    std::vector<std::uint8_t> stream(1024, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    std::int32_t result[2] = {-1, -1};
    std::int32_t statistics[6] = {-1, -1, -1, -1, -1, -1};
    std::vector<std::int16_t> pcm(1024, 0x55);
    At9Run decoded{{-1, -1, 0, 0, 0}, 0, 0};
    const std::uint8_t initialize[8] = {0xFE, 0x70, 0x1F, 0xF0, 0, 0, 0, 0};
    std::uint32_t inlined[2];
    std::memcpy(inlined, initialize, sizeof(initialize));

    ConsoleBatch batch;
    batch.Chunk(7, 0, sizeof(initialize));
    batch.Word(inlined[0]);
    batch.Word(inlined[1]);
    batch.Chunk(0, instance, 40);
    batch.Buffer(2, nullptr, sizeof(initialize));
    batch.Chunk(3, 0, 0x6001);
    batch.Buffer(18, result, sizeof(result));
    batch.Chunk(0, instance, 56);
    batch.Buffer(1, stream.data(), stream.size());
    batch.Chunk(4, 0x8000, 0x1001);
    batch.Buffer(17, pcm.data(), pcm.size() * sizeof(std::int16_t));
    batch.Buffer(18, &decoded, sizeof(decoded));
    batch.Chunk(0, 0x80000, 24);
    batch.Chunk(3, 0, 0x8007);
    batch.Buffer(18, statistics, sizeof(statistics));
    std::vector<std::uint32_t> words(batch.Data(), batch.Data() + batch.Bytes() / sizeof(std::uint32_t));
    const auto inlineAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data() + 2));
    words[8] = static_cast<std::uint32_t>(inlineAddress);
    words[9] = static_cast<std::uint32_t>(inlineAddress >> 32);
    Require(StartBuffer(context, words.data(), words.size() * sizeof(std::uint32_t)) == 0);
    Require(result[0] == 0 && result[1] == 0 && statistics[0] == 0 && statistics[1] == 0);
    Require(decoded.stream.result == 0x18 && decoded.stream.inputConsumed == 1024 && decoded.stream.outputWritten == 1024 * 2 && decoded.frames == 4);
    Require(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t sample) { return sample == 0; }));

    const ControlFormatInput formatInput{{1, 2, 3, 20, 5, 6}, {2000, 100, 0}, {0xFE, 0x72, 0x1F, 0xF0}, 0};
    ControlFormatOutput formatOutput{};
    std::memset(&formatOutput, 0xCD, sizeof(formatOutput));
    ConsoleBatch formatBatch;
    formatBatch.Chunk(0, instance, 40);
    formatBatch.Buffer(2, &formatInput, sizeof(formatInput));
    formatBatch.Chunk(3, 0x6000, 0x6001);
    formatBatch.Buffer(18, &formatOutput, sizeof(formatOutput));
    Require(StartBuffer(context, formatBatch.Data(), formatBatch.Bytes()) == 0);
    Require(formatOutput.result == 0 && formatOutput.format.numChannels == 2 && formatOutput.format.sampleRate == 48000 && formatOutput.format.bitrate == 1024 * 8 * 48000 / (4 * 256));
    Require(formatOutput.gapless.totalSamples == 2000 && formatOutput.gapless.skipSamples == 100 && formatOutput.gapless.skippedSamples == 0);

    constexpr int malformedBatch = static_cast<int>(0x80930011);
    Require(StartBuffer(context, words.data(), 12) == malformedBatch);
    ConsoleBatch flagless;
    flagless.Chunk(0, instance, 16);
    flagless.Buffer(18, result, sizeof(result));
    Require(StartBuffer(context, flagless.Data(), flagless.Bytes()) == malformedBatch);
    ConsoleBatch overrun;
    overrun.Chunk(0, instance, 32);
    overrun.Chunk(3, 0, 0x2001);
    overrun.Buffer(18, result, sizeof(result));
    Require(StartBuffer(context, overrun.Data(), overrun.Bytes()) == malformedBatch);
    ConsoleBatch unknown;
    unknown.Chunk(0, instance, 16);
    unknown.Chunk(3, 0, 0x2001);
    unknown.Chunk(5, 0, 0);
    bool unknownThrows = false;
    try {
        static_cast<void>(StartBuffer(context, unknown.Data(), unknown.Bytes()));
    } catch (const std::runtime_error&) {
        unknownThrows = true;
    }
    Require(unknownThrows);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

using InlineBuffer = void* (APS5_VABI*)(void*, const void*, std::size_t, const void**);

void* ResolveExport(const char* library, const char* name) {
#ifdef _WIN32
    const HMODULE module = LoadLibraryA(library);
    Require(module != nullptr);
    auto* symbol = reinterpret_cast<void*>(GetProcAddress(module, name));
#else
    void* module = dlopen(library, RTLD_NOW);
    Require(module != nullptr);
    auto* symbol = dlsym(module, name);
#endif
    if (!symbol) {
        std::fprintf(stderr, "%s is not exported by %s\n", name, library ? library : "libSceAjm.native.prx");
        std::abort();
    }
    return symbol;
}

void TestInlineBufferLayout(InlineBuffer inlineBuffer) {
    std::uint8_t data[13];
    for (std::size_t index = 0; index < sizeof(data); ++index) data[index] = static_cast<std::uint8_t>(index + 1);
    std::vector<std::uint8_t> batch(64, 0xCD);
    const void* address = nullptr;
    Require(inlineBuffer(batch.data(), data, sizeof(data), &address) == batch.data() + 24);
    Require(BatchWord(batch, 0) == 0xCDCDCDC7 && BatchWord(batch, 4) == 16 && address == batch.data() + 8);
    Require(std::memcmp(batch.data() + 8, data, sizeof(data)) == 0);
    Require(std::all_of(batch.begin() + 21, batch.end(), [](std::uint8_t byte) { return byte == 0xCD; }));
    Require(inlineBuffer(batch.data() + 24, nullptr, 0, &address) == batch.data() + 32);
    Require(BatchWord(batch, 24) == 0xCDCDCDC7 && BatchWord(batch, 28) == 0 && address == batch.data() + 32);
}

void TestInlineBufferRejectsOversize(InlineBuffer inlineBuffer) {
    std::vector<std::uint8_t> batch(64, 0xCD);
    const auto before = batch;
    const void* address = nullptr;
    for (const std::size_t size : {std::size_t{0x100000008}, std::numeric_limits<std::size_t>::max() - 3}) {
        bool thrown = false;
        try {
            inlineBuffer(batch.data(), batch.data(), size, &address);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        Require(thrown);
        Require(batch == before && address == nullptr);
    }
}

void TestConsoleInlineBuffer(std::uint32_t context, const char* ajmiLibrary) {
#ifdef _WIN32
    const char* nativeLibrary = "libSceAjm.native.prx";
#else
    const char* nativeLibrary = nullptr;
#endif
    const InlineBuffer inlineBuffer = reinterpret_cast<InlineBuffer>(ResolveExport(nativeLibrary, "sceAjmBatchJobInlineBuffer"));
    TestInlineBufferLayout(inlineBuffer);
    const auto ajmiInlineBuffer = reinterpret_cast<InlineBuffer>(ResolveExport(ajmiLibrary, "sceAjmBatchJobInlineBuffer_nid_disambig1"));
    TestInlineBufferLayout(ajmiInlineBuffer);
    TestInlineBufferRejectsOversize(ajmiInlineBuffer);
    const void* address = nullptr;

    std::vector<std::uint8_t> stream(1024, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    const std::uint8_t initialize[8] = {0xFE, 0x70, 0x1F, 0xF0, 0, 0, 0, 0};
    std::int32_t result[2] = {-1, -1};
    std::vector<std::int16_t> pcm(1024, 0x55);
    At9Run decoded{{-1, -1, 0, 0, 0}, 0, 0};
    std::vector<std::uint8_t> jobs(4096, 0xCD);
    void* at = inlineBuffer(jobs.data(), initialize, sizeof(initialize), &address);
    at = sceAjmBatchJobControlBufferRa(at, instance, 0x6001, address, sizeof(initialize), result, sizeof(result), nullptr);
    at = sceAjmBatchJobRunBufferRa(at, instance, 0x800000001001, stream.data(), stream.size(), pcm.data(), pcm.size() * sizeof(std::int16_t), &decoded, sizeof(decoded), nullptr);
    Require(StartBuffer(context, jobs.data(), static_cast<std::uint8_t*>(at) - jobs.data()) == 0);
    Require(result[0] == 0 && result[1] == 0);
    Require(decoded.stream.result == 0x18 && decoded.stream.inputConsumed == 1024 && decoded.stream.outputWritten == 1024 * 2 && decoded.frames == 4);
    Require(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t sample) { return sample == 0; }));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

using RunBufferRa = void* (APS5_VABI*)(void*, std::uint32_t, std::uint64_t, const void*, std::size_t, void*, std::size_t, void*, std::size_t, void*);

std::uint64_t BatchPointer(const std::vector<std::uint8_t>& batch, std::size_t offset) {
    std::uint64_t value = 0;
    std::memcpy(&value, batch.data() + offset, sizeof(value));
    return value;
}

void TestRunBufferRaLayout(RunBufferRa runBufferRa) {
    std::uint8_t input[0x40];
    std::uint8_t output[0x80];
    std::uint8_t sideband[0x20];
    std::uint8_t returnAddress[1];
    const auto address = [](const void* pointer) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)); };

    std::vector<std::uint8_t> batch(0x60, 0xCC);
    Require(runBufferRa(batch.data(), 0x12345, 0x0000000300000002, input, sizeof(input), output, sizeof(output), sideband, sizeof(sideband), returnAddress) == batch.data() + 0x50);
    Require(BatchWord(batch, 0x00) == 0xCC48D140 && BatchWord(batch, 0x04) == 0x48);
    Require(BatchWord(batch, 0x08) == 0xCCCCCCC6 && BatchWord(batch, 0x0C) == 0 && BatchPointer(batch, 0x10) == address(returnAddress));
    Require(BatchWord(batch, 0x18) == 0xCCCCCCC1 && BatchWord(batch, 0x1C) == 0x40 && BatchPointer(batch, 0x20) == address(input));
    Require(BatchWord(batch, 0x28) == 0xCC000004 && BatchWord(batch, 0x2C) == 2);
    Require(BatchWord(batch, 0x30) == 0xCCCCCCD1 && BatchWord(batch, 0x34) == 0x80 && BatchPointer(batch, 0x38) == address(output));
    Require(BatchWord(batch, 0x40) == 0xCCCCCCD2 && BatchWord(batch, 0x44) == 0x20 && BatchPointer(batch, 0x48) == address(sideband));
    Require(std::all_of(batch.begin() + 0x50, batch.end(), [](std::uint8_t byte) { return byte == 0xCC; }));

    std::fill(batch.begin(), batch.end(), 0xCC);
    Require(runBufferRa(batch.data(), 0x12345, 0x0000000300000002, input, sizeof(input), output, sizeof(output), sideband, sizeof(sideband), nullptr) == batch.data() + 0x40);
    Require(BatchWord(batch, 0x00) == 0xCC48D140 && BatchWord(batch, 0x04) == 0x38);
    Require(BatchWord(batch, 0x08) == 0xCCCCCCC1 && BatchWord(batch, 0x0C) == 0x40 && BatchPointer(batch, 0x10) == address(input));
    Require(BatchWord(batch, 0x18) == 0xCC000004 && BatchWord(batch, 0x1C) == 2);
    Require(BatchWord(batch, 0x20) == 0xCCCCCCD1 && BatchWord(batch, 0x30) == 0xCCCCCCD2);

    const std::pair<std::uint64_t, std::uint64_t> masked[] = {
        {0xFFFFFFFFFFFFFFFF, 0xCC38000400001FFF},
        {0x0000800000001001, 0xCC20000400001001},
        {0x0000200000000000, 0xCC08000400000000},
        {0x0000400000000000, 0xCC10000400000000},
        {0xFFFF1FFFFFFFE000, 0xCC00000400000000},
    };
    for (const auto& [flags, words] : masked) {
        std::fill(batch.begin(), batch.end(), 0xCC);
        Require(runBufferRa(batch.data(), 0xABCDEF, flags, input, sizeof(input), output, sizeof(output), sideband, sizeof(sideband), nullptr) == batch.data() + 0x40);
        Require(BatchWord(batch, 0x00) == 0xCEF37BC0);
        Require(BatchWord(batch, 0x18) == static_cast<std::uint32_t>(words >> 32) && BatchWord(batch, 0x1C) == static_cast<std::uint32_t>(words));
    }
}

using ControlBufferRa = void* (APS5_VABI*)(void*, std::uint32_t, std::uint64_t, const void*, std::size_t, void*, std::size_t, void*);
using RunSplitBufferRa = void* (APS5_VABI*)(void*, std::uint32_t, std::uint64_t, const AjmBuffer*, std::size_t, const AjmBuffer*, std::size_t, void*, std::size_t, void*);

void TestControlBufferRaLayout(ControlBufferRa controlBufferRa) {
    std::uint8_t sidebandInput[0x30];
    std::uint8_t sidebandOutput[0x20];
    std::uint8_t returnAddress[1];
    const auto address = [](const void* pointer) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)); };

    std::vector<std::uint8_t> batch(0x50, 0xCC);
    Require(controlBufferRa(batch.data(), 0x12345, 0xFFFFFFFFFFFFFFFF, sidebandInput, sizeof(sidebandInput), sidebandOutput, sizeof(sidebandOutput), returnAddress) == batch.data() + 0x40);
    Require(BatchWord(batch, 0x00) == 0xCC48D140 && BatchWord(batch, 0x04) == 0x38);
    Require(BatchWord(batch, 0x08) == 0xCCCCCCC6 && BatchWord(batch, 0x0C) == 0 && BatchPointer(batch, 0x10) == address(returnAddress));
    Require(BatchWord(batch, 0x18) == 0xCCCCCCC2 && BatchWord(batch, 0x1C) == 0x30 && BatchPointer(batch, 0x20) == address(sidebandInput));
    Require(BatchWord(batch, 0x28) == 0xCC180003 && BatchWord(batch, 0x2C) == 0xE7FF);
    Require(BatchWord(batch, 0x30) == 0xCCCCCCD2 && BatchWord(batch, 0x34) == 0x20 && BatchPointer(batch, 0x38) == address(sidebandOutput));
    Require(std::all_of(batch.begin() + 0x40, batch.end(), [](std::uint8_t byte) { return byte == 0xCC; }));

    std::fill(batch.begin(), batch.end(), 0xCC);
    Require(controlBufferRa(batch.data(), 0x12345, 0xFFFFFFFFFFFFFFFF, sidebandInput, sizeof(sidebandInput), sidebandOutput, sizeof(sidebandOutput), nullptr) == batch.data() + 0x30);
    Require(BatchWord(batch, 0x00) == 0xCC48D140 && BatchWord(batch, 0x04) == 0x28 && BatchWord(batch, 0x08) == 0xCCCCCCC2 && BatchWord(batch, 0x18) == 0xCC180003 && BatchWord(batch, 0x20) == 0xCCCCCCD2);

    const std::pair<std::uint64_t, std::uint64_t> masked[] = {
        {0x000060000000E7FF, 0xCC1800030000E7FF},
        {0x0000800000001001, 0xCC00000300000001},
        {0x8000000000000000, 0xCC00000300000000},
        {0x0000000000000000, 0xCC00000300000000},
    };
    for (const auto& [flags, words] : masked) {
        std::fill(batch.begin(), batch.end(), 0xCC);
        Require(controlBufferRa(batch.data(), 0x12345, flags, sidebandInput, sizeof(sidebandInput), sidebandOutput, sizeof(sidebandOutput), returnAddress) == batch.data() + 0x40);
        Require(BatchWord(batch, 0x28) == static_cast<std::uint32_t>(words >> 32) && BatchWord(batch, 0x2C) == static_cast<std::uint32_t>(words));
    }
}

void TestRunSplitBufferRaLayout(RunSplitBufferRa runSplitBufferRa) {
    std::uint8_t first[0x40];
    std::uint8_t second[0x60];
    std::uint8_t third[0x80];
    std::uint8_t fourth[0xA0];
    std::uint8_t sideband[0x20];
    std::uint8_t returnAddress[1];
    const AjmBuffer inputs[2] = {{first, sizeof(first)}, {second, sizeof(second)}};
    const AjmBuffer outputs[2] = {{third, sizeof(third)}, {fourth, sizeof(fourth)}};
    const auto address = [](const void* pointer) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)); };

    std::vector<std::uint8_t> batch(0x80, 0xCC);
    Require(runSplitBufferRa(batch.data(), 0x12345, 0xFFFFFFFFFFFFFFFF, inputs, 2, outputs, 2, sideband, sizeof(sideband), returnAddress) == batch.data() + 0x70);
    Require(BatchWord(batch, 0x00) == 0xCC48D140 && BatchWord(batch, 0x04) == 0x68);
    Require(BatchWord(batch, 0x08) == 0xCCCCCCC6 && BatchWord(batch, 0x0C) == 0 && BatchPointer(batch, 0x10) == address(returnAddress));
    Require(BatchWord(batch, 0x18) == 0xCCCCCCC1 && BatchWord(batch, 0x1C) == 0x40 && BatchPointer(batch, 0x20) == address(first));
    Require(BatchWord(batch, 0x28) == 0xCCCCCCC1 && BatchWord(batch, 0x2C) == 0x60 && BatchPointer(batch, 0x30) == address(second));
    Require(BatchWord(batch, 0x38) == 0xCC380004 && BatchWord(batch, 0x3C) == 0x1FFF);
    Require(BatchWord(batch, 0x40) == 0xCCCCCCD1 && BatchWord(batch, 0x44) == 0x80 && BatchPointer(batch, 0x48) == address(third));
    Require(BatchWord(batch, 0x50) == 0xCCCCCCD1 && BatchWord(batch, 0x54) == 0xA0 && BatchPointer(batch, 0x58) == address(fourth));
    Require(BatchWord(batch, 0x60) == 0xCCCCCCD2 && BatchWord(batch, 0x64) == 0x20 && BatchPointer(batch, 0x68) == address(sideband));
    Require(std::all_of(batch.begin() + 0x70, batch.end(), [](std::uint8_t byte) { return byte == 0xCC; }));

    std::fill(batch.begin(), batch.end(), 0xCC);
    Require(runSplitBufferRa(batch.data(), 0x12345, 0xFFFFFFFFFFFFFFFF, inputs, 2, outputs, 2, sideband, sizeof(sideband), nullptr) == batch.data() + 0x60);
    Require(BatchWord(batch, 0x04) == 0x58 && BatchWord(batch, 0x08) == 0xCCCCCCC1 && BatchWord(batch, 0x28) == 0xCC380004);

    std::fill(batch.begin(), batch.end(), 0xCC);
    Require(runSplitBufferRa(batch.data(), 0x12345, 0xFFFFFFFFFFFFFFFF, nullptr, 0, nullptr, 0, sideband, sizeof(sideband), returnAddress) == batch.data() + 0x30);
    Require(BatchWord(batch, 0x04) == 0x28 && BatchWord(batch, 0x08) == 0xCCCCCCC6 && BatchWord(batch, 0x18) == 0xCC380004 && BatchWord(batch, 0x20) == 0xCCCCCCD2);
    std::fill(batch.begin(), batch.end(), 0xCC);
    Require(runSplitBufferRa(batch.data(), 0x12345, 0xFFFFFFFFFFFFFFFF, nullptr, 0, nullptr, 0, sideband, sizeof(sideband), nullptr) == batch.data() + 0x20);
    Require(BatchWord(batch, 0x04) == 0x18 && BatchWord(batch, 0x08) == 0xCC380004 && BatchWord(batch, 0x10) == 0xCCCCCCD2);

    const std::pair<std::uint64_t, std::uint64_t> masked[] = {
        {0x000060000000E7FF, 0xCC180004000007FF},
        {0x0000800000001001, 0xCC20000400001001},
        {0x8000000000000000, 0xCC00000400000000},
        {0x0000000000000000, 0xCC00000400000000},
    };
    for (const auto& [flags, words] : masked) {
        std::fill(batch.begin(), batch.end(), 0xCC);
        Require(runSplitBufferRa(batch.data(), 0x12345, flags, inputs, 2, outputs, 2, sideband, sizeof(sideband), returnAddress) == batch.data() + 0x70);
        Require(BatchWord(batch, 0x38) == static_cast<std::uint32_t>(words >> 32) && BatchWord(batch, 0x3C) == static_cast<std::uint32_t>(words));
    }
}

void TestConsoleRunBufferRa(const char* ajmiLibrary) {
    TestRunBufferRaLayout(sceAjmBatchJobRunBufferRa);
    TestRunBufferRaLayout(reinterpret_cast<RunBufferRa>(ResolveExport(ajmiLibrary, "sceAjmBatchJobRunBufferRa_nid_disambig1")));
    TestControlBufferRaLayout(sceAjmBatchJobControlBufferRa);
    TestControlBufferRaLayout(reinterpret_cast<ControlBufferRa>(ResolveExport(ajmiLibrary, "sceAjmBatchJobControlBufferRa_nid_disambig1")));
    TestRunSplitBufferRaLayout(sceAjmBatchJobRunSplitBufferRa);
    TestRunSplitBufferRaLayout(reinterpret_cast<RunSplitBufferRa>(ResolveExport(ajmiLibrary, "sceAjmBatchJobRunSplitBufferRa_nid_disambig1")));
}

void TestBuildersRejectUnmapped(InlineBuffer inlineBuffer, RunBufferRa runBufferRa, ControlBufferRa controlBufferRa, RunSplitBufferRa runSplitBufferRa) {
    auto* const unmapped = reinterpret_cast<void*>(0x10);
    const auto* const unmappedList = static_cast<const AjmBuffer*>(unmapped);
    std::uint8_t data[13]{};
    std::uint8_t sideband[0x20]{};
    const AjmBuffer buffers[1] = {{data, sizeof(data)}};
    std::vector<std::uint8_t> batch(0x80, 0xCC);
    const auto pristine = batch;
    const void* address = nullptr;
    const auto rejects = [&](auto&& build, bool untouched) {
        std::fill(batch.begin(), batch.end(), 0xCC);
        address = nullptr;
        errno = 71;
        bool thrown = false;
        try {
            build();
        } catch (const std::runtime_error&) {
            thrown = true;
        }
        Require(thrown && errno == 71 && address == nullptr);
        if (untouched) Require(batch == pristine);
    };
    rejects([&] { inlineBuffer(unmapped, data, sizeof(data), &address); }, true);
    rejects([&] { inlineBuffer(batch.data(), unmapped, sizeof(data), &address); }, false);
    rejects([&] { inlineBuffer(batch.data(), data, sizeof(data), static_cast<const void**>(unmapped)); }, false);
    rejects([&] { runBufferRa(unmapped, 1, 0, data, sizeof(data), data, sizeof(data), sideband, sizeof(sideband), nullptr); }, true);
    rejects([&] { controlBufferRa(unmapped, 1, 0, data, sizeof(data), sideband, sizeof(sideband), nullptr); }, true);
    rejects([&] { runSplitBufferRa(unmapped, 1, 0, buffers, 1, buffers, 1, sideband, sizeof(sideband), nullptr); }, true);
    rejects([&] { runSplitBufferRa(batch.data(), 1, 0, unmappedList, 1, buffers, 1, sideband, sizeof(sideband), nullptr); }, true);
    rejects([&] { runSplitBufferRa(batch.data(), 1, 0, buffers, 1, unmappedList, 1, sideband, sizeof(sideband), nullptr); }, true);
}

void TestConsoleBuildersRejectUnmapped(const char* ajmiLibrary) {
#ifdef _WIN32
    const char* nativeLibrary = "libSceAjm.native.prx";
#else
    const char* nativeLibrary = nullptr;
#endif
    TestBuildersRejectUnmapped(reinterpret_cast<InlineBuffer>(ResolveExport(nativeLibrary, "sceAjmBatchJobInlineBuffer")), sceAjmBatchJobRunBufferRa,
        sceAjmBatchJobControlBufferRa, sceAjmBatchJobRunSplitBufferRa);
    TestBuildersRejectUnmapped(reinterpret_cast<InlineBuffer>(ResolveExport(ajmiLibrary, "sceAjmBatchJobInlineBuffer_nid_disambig1")),
        reinterpret_cast<RunBufferRa>(ResolveExport(ajmiLibrary, "sceAjmBatchJobRunBufferRa_nid_disambig1")),
        reinterpret_cast<ControlBufferRa>(ResolveExport(ajmiLibrary, "sceAjmBatchJobControlBufferRa_nid_disambig1")),
        reinterpret_cast<RunSplitBufferRa>(ResolveExport(ajmiLibrary, "sceAjmBatchJobRunSplitBufferRa_nid_disambig1")));
}

int StartBufferRefused(std::uint32_t context, const void* batch, std::size_t size, AjmBatchError& error) {
    std::uint32_t id = 0;
    error = AjmBatchError{};
    return sceAjmBatchStartBuffer(context, static_cast<const std::uint8_t*>(batch), static_cast<std::uint32_t>(size), 0, &error, &id);
}

void TestConsoleBufferEdges(std::uint32_t context) {
    constexpr int malformedBatch = static_cast<int>(0x80930011);
    constexpr int invalidAddress = static_cast<int>(0x80930016);
    std::vector<std::uint8_t> stream(1024, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    const std::uint8_t initialize[8] = {0xFE, 0x70, 0x1F, 0xF0, 0, 0, 0, 0};
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    std::vector<std::int16_t> pcm(1024, 0x55);
    std::int32_t result[2] = {-1, -1};
    const auto control = [&](ConsoleBatch& batch) {
        result[0] = result[1] = -1;
        batch.Chunk(0, instance, 40);
        batch.Buffer(2, initialize, sizeof(initialize));
        batch.Chunk(3, 0, 0x6001);
        batch.Buffer(18, result, sizeof(result));
    };

    At9Run dropped{{-1, -1, 0, 0, 0}, 0, 0};
    ConsoleBatch zeroSizes;
    control(zeroSizes);
    zeroSizes.Chunk(0, instance, 104);
    zeroSizes.Buffer(1, stream.data(), 0);
    zeroSizes.Buffer(1, stream.data(), stream.size());
    zeroSizes.Chunk(4, 0x8000, 0x1001);
    zeroSizes.Buffer(17, pcm.data(), 0);
    zeroSizes.Buffer(17, pcm.data(), pcm.size() * sizeof(std::int16_t));
    zeroSizes.Buffer(17, nullptr, 0);
    zeroSizes.Buffer(18, &dropped, sizeof(dropped));
    Require(StartBuffer(context, zeroSizes.Data(), zeroSizes.Bytes()) == 0);
    Require(result[0] == 0 && dropped.stream.result == 0x18 && dropped.stream.inputConsumed == 1024 && dropped.stream.outputWritten == 1024 * 2 && dropped.frames == 4);
    Require(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t sample) { return sample == 0; }));

    At9Run noRoom{{-1, -1, 0, 0, 0}, 0, 0};
    std::fill(pcm.begin(), pcm.end(), std::int16_t{0x55});
    ConsoleBatch zeroRoom;
    control(zeroRoom);
    zeroRoom.Chunk(0, instance, 56);
    zeroRoom.Buffer(1, stream.data(), stream.size());
    zeroRoom.Chunk(4, 0x8000, 0x1001);
    zeroRoom.Buffer(17, pcm.data(), 0);
    zeroRoom.Buffer(18, &noRoom, sizeof(noRoom));
    Require(StartBuffer(context, zeroRoom.Data(), zeroRoom.Bytes()) == 0);
    Require(result[0] == 0 && noRoom.stream.result == 0x10 && noRoom.stream.inputConsumed == 0 && noRoom.stream.outputWritten == 0 && noRoom.frames == 0);
    Require(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t sample) { return sample == 0x55; }));

    const void* returnAddress = &stream;
    for (const bool nullInput : {true, false}) {
        At9Run untouched{{-1, -1, 0, 0, 0}, 0, 0};
        ConsoleBatch refused;
        control(refused);
        refused.Chunk(0, instance, 72);
        refused.Buffer(6, returnAddress, 0);
        refused.Buffer(1, nullInput ? nullptr : stream.data(), stream.size());
        refused.Chunk(4, 0x8000, 0x1001);
        refused.Buffer(17, nullInput ? pcm.data() : nullptr, pcm.size() * sizeof(std::int16_t));
        refused.Buffer(18, &untouched, sizeof(untouched));
        AjmBatchError error{};
        Require(StartBufferRefused(context, refused.Data(), refused.Bytes(), error) == malformedBatch);
        Require(error.error_code == invalidAddress && error.job_addr == reinterpret_cast<const std::uint8_t*>(refused.Data()) + 48);
        Require(error.cmd_offset == (nullInput ? 24u : 48u) && error.job_ra == returnAddress);
        Require(result[0] == -1 && untouched.stream.result == -1);
    }
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestConsoleEmptyBatch(std::uint32_t context) {
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    constexpr int invalidBatch = static_cast<int>(0x80930004);
    std::uint32_t id = 0;
    AjmBatchError error{};
    Require(sceAjmBatchStartBuffer(context, nullptr, 0, 0, &error, &id) == invalidParameter);
    Require(sceAjmBatchStartBuffer(context, nullptr, 16, 0, &error, &id) == invalidParameter);
    const std::uint64_t words[2] = {0, 0};
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(words), 0, 0, &error, nullptr) == invalidParameter);
    error.error_code = -1;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(words), 0, 0, &error, &id) == 0);
    Require(error.error_code == 0 && id != 0 && sceAjmBatchWait(context, id, 0, &error) == 0);
    Require(sceAjmBatchWait(context, id, 0, &error) == invalidBatch);
}

void TestBatchGuestPointers(std::uint32_t context) {
    constexpr int invalidBatch = static_cast<int>(0x80930004);
    constexpr int invalidParameter = static_cast<int>(0x80930005);
#ifdef _WIN32
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const std::size_t pageSize = system.dwPageSize;
    auto* pages = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD oldProtection = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &oldProtection) != 0);
#else
    const long hostPageSize = sysconf(_SC_PAGESIZE);
    Require(hostPageSize > 0);
    const std::size_t pageSize = static_cast<std::size_t>(hostPageSize);
    auto* pages = static_cast<std::uint8_t*>(mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif

    std::vector<std::uint8_t> storage(64);
    AjmBatchInfo info{};
    std::uint8_t statistics[24];
    std::memset(statistics, 0xA5, sizeof(statistics));
    const auto statisticsUntouched = [&] {
        return std::all_of(statistics, statistics + sizeof(statistics), [](std::uint8_t byte) { return byte == 0xA5; });
    };
    Require(sceAjmBatchInitialize(storage.data(), storage.size(), &info) == 0);
    Require(sceAjmBatchJobGetStatistics(&info, 1.0f, statistics) == 0);

    std::uint32_t batchId = 0xdeadbeefu;
    AjmBatchError error{};
    error.error_code = -1;
    errno = 71;
    Require(sceAjmBatchStart(context, reinterpret_cast<const AjmBatchInfo*>(0x10), SCE_AJM_PRIORITY_MIN, &error, &batchId) == invalidParameter);
    Require(errno == 71 && batchId == 0xdeadbeefu && error.error_code == -1 && statisticsUntouched());

    auto* straddlingInfo = reinterpret_cast<AjmBatchInfo*>(pages + pageSize - sizeof(AjmBatchInfo) / 2);
    std::memcpy(straddlingInfo, &info, sizeof(AjmBatchInfo) / 2);
    errno = 71;
    Require(sceAjmBatchStart(context, straddlingInfo, SCE_AJM_PRIORITY_MIN, &error, &batchId) == invalidParameter);
    Require(errno == 71 && batchId == 0xdeadbeefu && statisticsUntouched());

    AjmBatchInfo badBuffer{reinterpret_cast<void*>(0x10), 64, 64};
    errno = 71;
    Require(sceAjmBatchStart(context, &badBuffer, SCE_AJM_PRIORITY_MIN, &error, &batchId) == invalidParameter);
    Require(errno == 71 && batchId == 0xdeadbeefu && statisticsUntouched());

    AjmBatchInfo wrappingBuffer{reinterpret_cast<void*>(UINTPTR_MAX - 3), 64, 64};
    errno = 71;
    Require(sceAjmBatchStart(context, &wrappingBuffer, SCE_AJM_PRIORITY_MIN, &error, &batchId) == invalidParameter);
    Require(errno == 71 && batchId == 0xdeadbeefu && statisticsUntouched());

    errno = 71;
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, reinterpret_cast<AjmBatchError*>(0x10), &batchId) == invalidParameter);
    Require(errno == 71 && batchId == 0xdeadbeefu && statisticsUntouched());

    errno = 71;
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, reinterpret_cast<std::uint32_t*>(0x10)) == invalidParameter);
    Require(errno == 71 && statisticsUntouched());

    auto* straddlingBatchId = reinterpret_cast<std::uint32_t*>(pages + pageSize - 2);
    errno = 71;
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, straddlingBatchId) == invalidParameter);
    Require(errno == 71 && statisticsUntouched());

    error.error_code = -1;
    Require(sceAjmBatchStart(context, &info, SCE_AJM_PRIORITY_MIN, &error, &batchId) == 0);
    Require(error.error_code == 0 && batchId != 0xdeadbeefu && !statisticsUntouched());

    alignas(std::uint32_t) std::uint8_t overlapSideband[24];
    std::memset(overlapSideband, 0xA5, sizeof(overlapSideband));
    std::vector<std::uint8_t> overlapStorage(64);
    AjmBatchInfo overlapInfo{};
    Require(sceAjmBatchInitialize(overlapStorage.data(), overlapStorage.size(), &overlapInfo) == 0);
    Require(sceAjmBatchJobGetStatistics(&overlapInfo, 1.0f, overlapSideband) == 0);
    auto* overlappingBatchId = reinterpret_cast<std::uint32_t*>(overlapSideband);
    *overlappingBatchId = 0xdeadbeefu;
    Require(sceAjmBatchStart(context, &overlapInfo, SCE_AJM_PRIORITY_MIN, &error, overlappingBatchId) == 0);
    Require(*overlappingBatchId != 0 && *overlappingBatchId != 0xdeadbeefu);
    Require(sceAjmBatchWait(context, *overlappingBatchId, 0, &error) == 0);

    errno = 71;
    Require(sceAjmBatchWait(context, batchId, 0, reinterpret_cast<AjmBatchError*>(0x10)) == invalidParameter);
    Require(errno == 71);
    error.error_code = -1;
    Require(sceAjmBatchWait(context, batchId, 0, &error) == 0);
    Require(error.error_code == 0);
    Require(sceAjmBatchWait(context, batchId, 0, reinterpret_cast<AjmBatchError*>(0x10)) == invalidBatch);

    std::uint32_t consoleId = 0xdeadbeefu;
    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(0x10), 8, 0, &error, &consoleId) == invalidParameter);
    Require(errno == 71 && consoleId == 0xdeadbeefu);

    const auto* wrappingBatch = reinterpret_cast<const std::uint8_t*>(UINTPTR_MAX - 3);
    errno = 71;
    Require(sceAjmBatchStartBuffer(context, wrappingBatch, 8, 0, &error, &consoleId) == invalidParameter);
    Require(errno == 71 && consoleId == 0xdeadbeefu);

    errno = 71;
    Require(sceAjmBatchStartBuffer(context, wrappingBatch, 4, 0, &error, &consoleId) == invalidParameter);
    Require(errno == 71 && consoleId == 0xdeadbeefu);

    error.error_code = -1;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(UINTPTR_MAX), 0, 0, &error, &consoleId) == 0);
    Require(error.error_code == 0 && consoleId != 0xdeadbeefu);
    Require(sceAjmBatchWait(context, consoleId, 0, &error) == 0);
    consoleId = 0xdeadbeefu;

    std::uint32_t* straddlingBatch = reinterpret_cast<std::uint32_t*>(pages + pageSize - 8);
    straddlingBatch[0] = 0;
    straddlingBatch[1] = 16;
    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(straddlingBatch), 24, 0, &error, &consoleId) == invalidParameter);
    Require(errno == 71 && consoleId == 0xdeadbeefu);

    std::uint32_t* oversizedJob = reinterpret_cast<std::uint32_t*>(pages + pageSize - 64);
    oversizedJob[0] = 0;
    oversizedJob[1] = 0x7ffffff0u;
    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(oversizedJob), 0x7ffffff8u, 0, &error, &consoleId) == invalidParameter);
    Require(errno == 71 && consoleId == 0xdeadbeefu);

    const std::uint64_t validEmpty[2] = {0, 0};
    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(validEmpty), 4, 0, reinterpret_cast<AjmBatchError*>(0x10), &consoleId) == invalidParameter);
    Require(errno == 71 && consoleId == 0xdeadbeefu);

    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(validEmpty), 0, 0, reinterpret_cast<AjmBatchError*>(0x10), &consoleId) == invalidParameter);
    Require(errno == 71 && consoleId == 0xdeadbeefu);

    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(validEmpty), 0, 0, &error, reinterpret_cast<std::uint32_t*>(0x10)) == invalidParameter);
    Require(errno == 71);

    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    const std::uint8_t initialize[8] = {0xFE, 0x70, 0x1F, 0xF0, 0, 0, 0, 0};
    std::int32_t controlResult[2] = {-1, -1};
    ConsoleBatch consoleJob;
    consoleJob.Chunk(0, instance, 40);
    consoleJob.Buffer(2, initialize, sizeof(initialize));
    consoleJob.Chunk(3, 0, 0x6001);
    consoleJob.Buffer(18, controlResult, sizeof(controlResult));

    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(consoleJob.Data()), static_cast<std::uint32_t>(consoleJob.Bytes()), 0, reinterpret_cast<AjmBatchError*>(0x10), &consoleId) == invalidParameter);
    Require(errno == 71 && consoleId == 0xdeadbeefu && controlResult[0] == -1 && controlResult[1] == -1);

    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(consoleJob.Data()), static_cast<std::uint32_t>(consoleJob.Bytes()), 0, &error, reinterpret_cast<std::uint32_t*>(0x10)) == invalidParameter);
    Require(errno == 71 && controlResult[0] == -1 && controlResult[1] == -1);

    errno = 71;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(consoleJob.Data()), static_cast<std::uint32_t>(consoleJob.Bytes()), 0, &error, straddlingBatchId) == invalidParameter);
    Require(errno == 71 && controlResult[0] == -1 && controlResult[1] == -1);

    const std::uint32_t emptyJobChunk[2] = {0, 0};
    error = AjmBatchError{};
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(emptyJobChunk), sizeof(emptyJobChunk), 0, &error, &consoleId) == static_cast<int>(0x80930011));
    Require(error.error_code == static_cast<int>(0x80930011) && error.job_addr == emptyJobChunk && error.cmd_offset == 8u && consoleId == 0xdeadbeefu);

    error.error_code = -1;
    Require(sceAjmBatchStartBuffer(context, reinterpret_cast<const std::uint8_t*>(consoleJob.Data()), static_cast<std::uint32_t>(consoleJob.Bytes()), 0, &error, &consoleId) == 0);
    Require(error.error_code == 0 && consoleId != 0xdeadbeefu && controlResult[0] == 0 && controlResult[1] == 0);
    Require(sceAjmBatchWait(context, consoleId, 0, &error) == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);

#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, 2 * pageSize) == 0);
#endif
}

void TestConsoleSingleFrameRun(std::uint32_t context) {
    constexpr std::uint64_t version = 1;
    constexpr std::uint64_t sidebandStream = 1ull << 47;
    std::vector<std::uint8_t> stream(1024, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    const At9Control start{{0, 0, 0}, {0xFE, 0x70, 0x1F, 0xF0}, 0};
    std::int32_t result[2] = {-1, -1};
    std::vector<std::int16_t> pcm(1024, 0x55);
    DecodeSideband single{-1, -1, 0, 0, 0};
    std::vector<std::uint8_t> batch(4096, 0xCD);
    void* at = sceAjmBatchJobControlBufferRa(batch.data(), instance, version | CONTROL_START, &start, sizeof(start), result, sizeof(result), nullptr);
    at = sceAjmBatchJobRunBufferRa(at, instance, version | sidebandStream, stream.data(), stream.size(), pcm.data(), pcm.size() * sizeof(std::int16_t), &single, sizeof(single), nullptr);
    Require(StartBuffer(context, batch.data(), static_cast<std::uint8_t*>(at) - batch.data()) == 0);
    Require(result[0] == 0 && single.result == 0 && single.inputConsumed > 0 && single.inputConsumed < 1024);
    Require(single.outputWritten == 256 * 2 && single.totalDecodedSamples == 256);
    Require(std::all_of(pcm.begin(), pcm.begin() + 256, [](std::int16_t sample) { return sample == 0; }));
    Require(std::all_of(pcm.begin() + 256, pcm.end(), [](std::int16_t sample) { return sample == 0x55; }));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestControlResample(std::uint32_t context) {
    constexpr std::uint64_t controlResample = 1ull << 15;
    constexpr std::uint64_t version = 1;
    struct ResampleControl {
        float ratio;
        std::uint32_t flags;
    };
    struct OpusResampleControl {
        GaplessDecode gapless;
        ResampleControl resample;
        std::uint32_t channels;
        std::uint32_t sampleRate;
        std::uint32_t family;
    };
    static_assert(sizeof(ResampleControl) == 8 && sizeof(OpusResampleControl) == 28);

    std::uint32_t builder = 0;
    std::uint32_t control = 0;
    Require(sceAjmInstanceCreate(context, 0, 0, &builder) == 0 && sceAjmInstanceCreate(context, 0, 0, &control) == 0);
    std::vector<std::int16_t> expected(512);
    std::vector<std::int16_t> pcm(512);
    {
        std::vector<std::uint8_t> batch(4096);
        AjmBatchInfo info{};
        std::int64_t setResult[2] = {-1, -1};
        DecodeSideband sideband{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobSetResampleParameters(&info, builder, 2.0f, 0, setResult) == 0);
        Require(sceAjmBatchJobDecode(&info, builder, MP3_MONO, sizeof(MP3_MONO), expected.data(), expected.size() * sizeof(std::int16_t), &sideband) == 0);
        Submit(context, info);
        Require(setResult[0] == 0 && sideband.result == 0);
    }
    const ResampleControl faster{2.0f, 0};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, control, controlResample, &faster, sizeof(faster), result);
    Require(result[0] == 0 && result[1] == 0);
    Require(GetResampleInfo(context, control).ratio == 2.0f);
    DecodeSideband decoded{};
    RunDecode(context, control, MP3_MONO, sizeof(MP3_MONO), pcm.data(), pcm.size() * sizeof(std::int16_t), decoded);
    Require(decoded.result == 0 && pcm == expected);
    Require(GetResampleInfo(context, control).samples == GetResampleInfo(context, builder).samples);

    for (const float bad : {0.0f, -1.0f, std::nanf(""), INFINITY}) {
        const ResampleControl refused{bad, 0};
        result[0] = -1;
        RunControl(context, control, controlResample, &refused, sizeof(refused), result);
        Require(result[0] == 4 && GetResampleInfo(context, control).ratio == 2.0f);
    }

    std::uint32_t opus = 0;
    Require(sceAjmInstanceCreate(context, 24, 0, &opus) == 0);
    const OpusResampleControl start{{0, 0, 0}, {0.5f, 0}, 2, 48000, 0};
    result[0] = -1;
    RunControl(context, opus, CONTROL_START | controlResample, &start, sizeof(start), result);
    Require(result[0] == 0);
    const auto opusInfo = GetResampleInfo(context, opus);
    Require(opusInfo.result == 0 && opusInfo.ratio == 0.5f && opusInfo.samples == 0);
    std::vector<std::int16_t> stereo(512 * 2);
    RunDecode(context, opus, OPUS_STEREO, sizeof(OPUS_STEREO), stereo.data(), stereo.size() * sizeof(std::int16_t), decoded);
    Require(decoded.outputWritten == 512 * 2 * 2 && GetResampleInfo(context, opus).samples == 960 - 256);

    const ResampleControl slower{0.25f, 0};
    std::int32_t consoleResult[2] = {-1, -1};
    std::vector<std::uint8_t> batch(4096, 0xCD);
    void* at = sceAjmBatchJobControlBufferRa(batch.data(), builder, version | controlResample, &slower, sizeof(slower), consoleResult, sizeof(consoleResult), nullptr);
    Require(StartBuffer(context, batch.data(), static_cast<std::uint8_t*>(at) - batch.data()) == 0);
    Require(consoleResult[0] == 0 && consoleResult[1] == 0 && GetResampleInfo(context, builder).ratio == 0.25f);

    for (const std::uint32_t instance : {builder, control, opus}) Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestConsoleStaleHeaderBits(std::uint32_t context) {
    std::vector<std::uint8_t> stream(1024, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    std::int32_t result[2] = {-1, -1};
    std::vector<std::int16_t> pcm(1024, 0x55);
    At9Run decoded{{-1, -1, 0, 0, 0}, 0, 0};
    const std::uint8_t initialize[8] = {0xFE, 0x70, 0x1F, 0xF0, 0, 0, 0, 0};

    ConsoleBatch batch;
    batch.Chunk(0x8C000030u, instance, 56);
    batch.Buffer(0xFFFFFFF6u, &context, 0);
    batch.Buffer(0xFFFFFFE2u, initialize, sizeof(initialize));
    batch.Chunk(0x04000033u, 0, 0x6001);
    batch.Buffer(0xFFFFFFF2u, result, sizeof(result));
    batch.Chunk(0x8C000020u, instance, 72);
    batch.Buffer(0xFFFFFFF6u, &context, 0);
    batch.Buffer(0xFFFFFFE1u, stream.data(), stream.size());
    batch.Chunk(0x04000034u, 0x8000, 0x1001);
    batch.Buffer(0xFFFFFFF1u, pcm.data(), pcm.size() * sizeof(std::int16_t));
    batch.Buffer(0xFFFFFFF2u, &decoded, sizeof(decoded));
    Require(StartBuffer(context, batch.Data(), batch.Bytes()) == 0);
    Require(result[0] == 0 && result[1] == 0);
    Require(decoded.stream.result == 0x18 && decoded.stream.inputConsumed == 1024 && decoded.stream.outputWritten == 1024 * 2 && decoded.frames == 4);
    Require(std::all_of(pcm.begin(), pcm.end(), [](std::int16_t sample) { return sample == 0; }));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestOpusGaplessReset(std::uint32_t context, std::size_t outputFrames, float ratio) {
    const auto instance = CreateOpus(context);
    const auto reference = CreateOpus(context);
    std::vector<std::uint8_t> batch(4096);
    std::vector<std::int16_t> pcm(outputFrames * 2 + 4, -12345);
    std::vector<std::int16_t> expected(960 * 2);
    const std::uint32_t totalSamples = ratio > 0 ? 860 : 500;
    const GaplessDecode gapless{totalSamples, 100, 0};
    const GaplessDecode unlimited{0, 100, 0};
    AjmBatchInfo info{};
    if (ratio > 0) {
        std::int32_t result[2][2] = {{-1, -1}, {-1, -1}};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobSetResampleParameters(&info, instance, ratio, 1, result[0]) == 0);
        Require(sceAjmBatchJobSetResampleParameters(&info, reference, ratio, 1, result[1]) == 0);
        Submit(context, info);
        Require(result[0][0] == 0 && result[1][0] == 0);
    }
    std::size_t offset = 0;
    for (int segment = 0; segment < 3; ++segment) {
        std::int32_t result[2][2] = {{-1, -1}, {-1, -1}};
        GaplessSideband state{-1, -1, 0, 0, 0xffff};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobSetGaplessDecode(&info, instance, &gapless, 1, result[0]) == 0);
        Require(sceAjmBatchJobSetGaplessDecode(&info, reference, &unlimited, 1, result[1]) == 0);
        Require(sceAjmBatchJobGetGaplessDecode(&info, instance, &state) == 0);
        Submit(context, info);
        Require(result[0][0] == 0 && result[1][0] == 0);
        Require(state.result == 0 && state.totalSamples == totalSamples && state.skipSamples == 100 && state.skippedSamples == 0);
        const std::size_t packetBytes = 2 + (OPUS_STEREO[offset] | (std::size_t{OPUS_STEREO[offset + 1]} << 8u));
        DecodeSideband baseline{};
        RunDecode(context, reference, OPUS_STEREO + offset, packetBytes, expected.data(), expected.size() * sizeof(std::int16_t), baseline);
        Require(baseline.result == 0 && static_cast<std::size_t>(baseline.inputConsumed) == packetBytes);
        Require(baseline.totalDecodedSamples == 860);
        const std::size_t expectedBytes = ratio > 0 ? static_cast<std::size_t>(baseline.outputWritten) : totalSamples * 2 * sizeof(std::int16_t);
        Require(expectedBytes > 0);
        std::size_t produced = 0;
        for (int drain = 0; produced < expectedBytes && drain < 16; ++drain) {
            std::fill(pcm.begin(), pcm.end(), -12345);
            DecodeSideband decoded{};
            RunDecode(context, instance, OPUS_STEREO + offset, drain == 0 ? packetBytes : 0, pcm.data(), outputFrames * 2 * sizeof(std::int16_t), decoded);
            if (decoded.outputWritten <= 0) throw std::runtime_error("Opus gapless segment " + std::to_string(segment) + " wrote " + std::to_string(decoded.outputWritten) + " bytes with " + std::to_string(expectedBytes - produced) + " still expected");
            Require(decoded.result == 0 && static_cast<std::size_t>(decoded.inputConsumed) == (drain == 0 ? packetBytes : 0));
            Require(decoded.totalDecodedSamples == totalSamples);
            const auto samples = static_cast<std::size_t>(decoded.outputWritten) / sizeof(std::int16_t);
            Require(samples <= outputFrames * 2 && produced + static_cast<std::size_t>(decoded.outputWritten) <= expectedBytes);
            Require(std::equal(pcm.begin(), pcm.begin() + samples, expected.begin() + produced / sizeof(std::int16_t)));
            Require(std::all_of(pcm.begin() + samples, pcm.end(), [](auto sample) { return sample == -12345; }));
            produced += static_cast<std::size_t>(decoded.outputWritten);
        }
        Require(produced == expectedBytes);
        if (ratio == 0) {
            Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
            Require(sceAjmBatchJobSetGaplessDecode(&info, instance, &gapless, 0, result[0]) == 0);
            Require(sceAjmBatchJobGetGaplessDecode(&info, instance, &state) == 0);
            Submit(context, info);
            Require(result[0][0] == 0 && state.result == 0 && state.skippedSamples == 100);
            std::fill(pcm.begin(), pcm.end(), -12345);
            DecodeSideband decoded{};
            RunDecode(context, instance, OPUS_STEREO + offset, packetBytes, pcm.data(), outputFrames * 2 * sizeof(std::int16_t), decoded);
            RunDecode(context, reference, OPUS_STEREO + offset, packetBytes, expected.data(), expected.size() * sizeof(std::int16_t), baseline);
            Require(decoded.result == 0 && static_cast<std::size_t>(decoded.inputConsumed) == packetBytes && decoded.outputWritten == 0);
            Require(decoded.totalDecodedSamples == totalSamples);
            Require(std::all_of(pcm.begin(), pcm.end(), [](auto sample) { return sample == -12345; }));
        }
        offset = (offset + packetBytes) % sizeof(OPUS_STEREO);
    }
    Require(sceAjmInstanceDestroy(context, instance) == 0);
    Require(sceAjmInstanceDestroy(context, reference) == 0);
}

struct PcmResults {
    std::int64_t initialize[2] = {-1, -1};
    std::int64_t resample[2] = {-1, -1};
    DecodeSideband decode{};
};

AjmBatchInfo PcmJobs(std::vector<std::uint8_t>& batch, std::uint32_t instance, const std::uint32_t* parameters, float ratio, const std::vector<std::int16_t>& input, std::vector<std::int16_t>& output, PcmResults& results) {
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    if (parameters) Require(sceAjmBatchJobInitialize(&info, instance, parameters, 3 * sizeof(std::uint32_t), results.initialize) == 0);
    if (ratio > 0) Require(sceAjmBatchJobSetResampleParameters(&info, instance, ratio, 1, results.resample) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, input.data(), input.size() * sizeof(std::int16_t), output.data(), output.size() * sizeof(std::int16_t), &results.decode) == 0);
    return info;
}

void TestOpusPendingOutput(std::uint32_t context) {
    const std::size_t packetBytes = 2 + (OPUS_STEREO[0] | (std::size_t{OPUS_STEREO[1]} << 8u));
    const auto* next = OPUS_STEREO + packetBytes;
    const auto reference = CreateOpus(context);
    std::array<std::int16_t, 960 * 2> expected{};
    DecodeSideband whole{};
    RunDecode(context, reference, OPUS_STEREO, packetBytes + 1, expected.data(), sizeof(expected), whole);
    Require(whole.result == 0 && static_cast<std::size_t>(whole.inputConsumed) == packetBytes && whole.outputWritten == sizeof(expected));
    Require(sceAjmInstanceDestroy(context, reference) == 0);

    const auto instance = CreateOpus(context);
    std::array<std::int16_t, 960 * 2> pcm{};
    pcm.fill(12345);
    constexpr std::size_t halfBytes = sizeof(pcm) / 2;
    DecodeSideband first{};
    RunDecode(context, instance, OPUS_STEREO, packetBytes + 1, pcm.data(), halfBytes, first);
    Require(first.result == 0 && first.inputConsumed == whole.inputConsumed && first.outputWritten == halfBytes);
    Require(first.totalDecodedSamples == 960);

    auto* tail = pcm.data() + pcm.size() / 2;
    DecodeSideband empty{};
    RunDecode(context, instance, next, 0, tail, sizeof(*tail), empty);
    Require(empty.result == 0x8 && empty.inputConsumed == 0 && empty.outputWritten == 0);
    DecodeSideband blocked{};
    RunDecode(context, instance, next, sizeof(OPUS_STEREO) - packetBytes, tail, sizeof(*tail), blocked);
    Require(blocked.result == 0x10 && blocked.inputConsumed == 0 && blocked.outputWritten == 0);
    Require(blocked.totalDecodedSamples == 960 && *tail == 12345);

    DecodeSideband drain{};
    RunDecode(context, instance, next, 1, tail, halfBytes, drain);
    Require(drain.result == 0 && drain.inputConsumed == 0 && drain.outputWritten == halfBytes);
    Require(drain.totalDecodedSamples == 960 && pcm == expected);
    DecodeSideband partial{};
    RunDecode(context, instance, next, 1, pcm.data(), sizeof(pcm), partial);
    Require(partial.result == 0x8 && partial.inputConsumed == 0 && partial.outputWritten == 0);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestOpusRefusedDrainKeepsPending(std::uint32_t context) {
    const std::uint32_t instance = CreateOpus(context);
    std::vector<std::int16_t> small(512 * 2);
    const std::size_t smallBytes = small.size() * sizeof(std::int16_t);
    const std::size_t packetBytes = 2 + (OPUS_STEREO[0] | (std::size_t{OPUS_STEREO[1]} << 8u));
    DecodeSideband first{};
    RunDecode(context, instance, OPUS_STEREO, packetBytes, small.data(), smallBytes, first);
    Require(first.result == 0 && static_cast<std::size_t>(first.inputConsumed) == packetBytes && first.outputWritten == 512 * 2 * 2);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    DecodeSideband refused{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, OPUS_STEREO + packetBytes, 0, reinterpret_cast<void*>(std::uintptr_t{0x10}), smallBytes, &refused) == 0);
    Require(BatchFailure(context, info) == "AJM job output buffer is unwritable");
    DecodeSideband rest{};
    RunDecode(context, instance, OPUS_STEREO + packetBytes, 0, small.data(), smallBytes, rest);
    Require(rest.result == 0 && rest.inputConsumed == 0 && rest.outputWritten == (960 - 512) * 2 * 2);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestPcmRefusedOutputKeepsInstance(std::uint32_t context) {
    const std::uint32_t parameters[3] = {0, 2, 44100};
    constexpr float ratio = 0.91875f;
    const std::vector<std::int16_t> input(235 * 2, 100);
    std::vector<std::uint8_t> batch(4096);
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 23, 0x1002, &instance) == 0);
    PcmResults refused;
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), refused.initialize) == 0);
    Require(sceAjmBatchJobSetResampleParameters(&info, instance, ratio, 1, refused.resample) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, input.data(), input.size() * sizeof(std::int16_t), reinterpret_cast<void*>(std::uintptr_t{0x10}), 300 * 2 * sizeof(std::int16_t), &refused.decode) == 0);
    Require(BatchFailure(context, info) == "AJM job output buffer is unwritable");
    std::vector<std::int16_t> output(300 * 2);
    PcmResults next;
    Submit(context, PcmJobs(batch, instance, nullptr, ratio, input, output, next));
    Require(next.resample[0] == 0 && next.decode.result == 0 && next.decode.outputWritten == 1024 && next.decode.totalDecodedSamples == 235);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestOpusRefusedLaterBufferKeepsUnwritten(std::uint32_t context) {
    const std::uint32_t instance = CreateOpus(context);
    std::vector<std::int16_t> small(512 * 2);
    const std::size_t smallBytes = small.size() * sizeof(std::int16_t);
    const std::size_t packetBytes = 2 + (OPUS_STEREO[0] | (std::size_t{OPUS_STEREO[1]} << 8u));
    DecodeSideband first{};
    RunDecode(context, instance, OPUS_STEREO, packetBytes, small.data(), smallBytes, first);
    Require(first.result == 0 && first.outputWritten == 512 * 2 * 2);
    std::vector<std::int16_t> head(200 * 2);
    const AjmBuffer input{const_cast<std::uint8_t*>(OPUS_STEREO + packetBytes), 0};
    const AjmBuffer outputs[2] = {{head.data(), head.size() * sizeof(std::int16_t)}, {reinterpret_cast<void*>(std::uintptr_t{0x10}), 248 * 2 * sizeof(std::int16_t)}};
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo info{};
    DecodeSideband refused{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobDecodeSplit(&info, instance, &input, 1, outputs, 2, &refused) == 0);
    Require(BatchFailure(context, info) == "AJM job output buffer is unwritable");
    DecodeSideband rest{};
    RunDecode(context, instance, OPUS_STEREO + packetBytes, 0, small.data(), smallBytes, rest);
    Require(rest.result == 0 && rest.inputConsumed == 0 && rest.outputWritten == (960 - 512 - 200) * 2 * 2);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

template <typename Sample, typename Convert>
void TestPcmOverlap(std::uint32_t context, std::uint32_t encoding, Convert convert) {
    const std::uint32_t parameters[3] = {0, 2, 48000};
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 23, 0x1002 | (encoding << 7), &instance) == 0);
    std::vector<std::uint8_t> batch(4096);
    std::vector<std::int16_t> input(65536);
    for (int i = 0; i < 65536; ++i) input[i] = static_cast<std::int16_t>(i - 32768);
    const auto inputBytes = input.size() * sizeof(std::int16_t);
    const auto outputBytes = input.size() * sizeof(Sample);
    std::vector<Sample> output(input.size() + 3, 123);
    PcmResults results;
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), results.initialize) == 0);
    Require(sceAjmBatchJobDecode(&info, instance, input.data(), inputBytes, output.data(), outputBytes - 2 * sizeof(Sample), &results.decode) == 0);
    Require(Refused(context, info));
    Require(std::all_of(output.begin(), output.end(), [](auto value) { return value == 123; }));

    std::memcpy(output.data(), input.data(), inputBytes);
    const AjmBuffer source{output.data(), inputBytes};
    const AjmBuffer destinations[2] = {{output.data() + 2, outputBytes / 2}, {output.data() + 2 + input.size() / 2, outputBytes / 2}};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), results.initialize) == 0);
    Require(sceAjmBatchJobDecodeSplit(&info, instance, &source, 1, destinations, 2, &results.decode) == 0);
    Submit(context, info);
    Require(results.decode.result == 0 && results.decode.inputConsumed == inputBytes && results.decode.outputWritten == outputBytes);
    Require(results.decode.totalDecodedSamples == input.size() / 2);
    for (std::size_t i = 0; i < input.size(); ++i) Require(output[i + 2] == convert(input[i]));
    Require(output.back() == 123);
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestPcmResample(std::uint32_t context) {
    constexpr std::uint64_t flags = 0x1002;
    constexpr std::int16_t untouched = 0x7FFF;
    const std::uint32_t parameters[3] = {0, 2, 44100};
    constexpr std::size_t inputFrames = 235;
    constexpr float ratio = 0.91875f;
    std::vector<std::int16_t> input(inputFrames * 2);
    for (std::size_t frame = 0; frame < inputFrames; ++frame) {
        input[frame * 2] = static_cast<std::int16_t>(frame * 100);
        input[frame * 2 + 1] = static_cast<std::int16_t>((static_cast<int>(frame * 7919 % 2001) - 1000) * 20);
    }
    const auto at = [&](std::ptrdiff_t frame, std::size_t channel) {
        const auto clamped = std::clamp<std::ptrdiff_t>(frame, 0, static_cast<std::ptrdiff_t>(inputFrames) - 1);
        return static_cast<double>(input[static_cast<std::size_t>(clamped) * 2 + channel]);
    };
    std::vector<std::uint8_t> batch(4096);

    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 23, flags, &instance) == 0);
    for (int block = 0; block < 2; ++block) {
        std::vector<std::int16_t> output(300 * 2, untouched);
        PcmResults results;
        Submit(context, PcmJobs(batch, instance, parameters, ratio, input, output, results));
        Require(results.initialize[0] == 0 && results.resample[0] == 0 && results.decode.result == 0);
        Require(results.decode.inputConsumed == 940 && results.decode.outputWritten == 1024 && results.decode.totalDecodedSamples == 235);
        for (std::size_t frame = 0; frame < 256; ++frame) {
            const double position = static_cast<double>(frame) * static_cast<double>(ratio);
            const auto index = static_cast<std::ptrdiff_t>(position);
            const double t = position - static_cast<double>(index);
            for (std::size_t channel = 0; channel < 2; ++channel) {
                const double p0 = at(index - 1, channel), p1 = at(index, channel), p2 = at(index + 1, channel), p3 = at(index + 2, channel);
                const double expected = std::clamp(p1 + 0.5 * t * (p2 - p0 + t * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3 + t * (3.0 * (p1 - p2) + p3 - p0))), -32768.0, 32767.0);
                Require(std::fabs(output[frame * 2 + channel] - expected) <= 1.0);
            }
        }
        Require(std::all_of(output.begin() + 256 * 2, output.end(), [&](std::int16_t value) { return value == untouched; }));
    }
    {
        std::vector<std::int16_t> output(256 * 2);
        PcmResults results;
        Require(Refused(context, PcmJobs(batch, instance, nullptr, ratio, input, output, results)));
    }
    {
        std::vector<std::int16_t> output(255 * 2);
        PcmResults results;
        Require(Refused(context, PcmJobs(batch, instance, parameters, ratio, input, output, results)));
    }
    {
        const GaplessDecode gapless{100, 0, 0};
        std::int32_t gaplessResult[2] = {-1, -1};
        std::vector<std::int16_t> output(256 * 2);
        PcmResults results;
        AjmBatchInfo info{};
        Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
        Require(sceAjmBatchJobInitialize(&info, instance, parameters, sizeof(parameters), results.initialize) == 0);
        Require(sceAjmBatchJobSetGaplessDecode(&info, instance, &gapless, 1, gaplessResult) == 0);
        Require(sceAjmBatchJobDecode(&info, instance, input.data(), input.size() * sizeof(std::int16_t), output.data(), output.size() * sizeof(std::int16_t), &results.decode) == 0);
        Require(Refused(context, info));
    }
    Require(sceAjmInstanceDestroy(context, instance) == 0);

    std::uint32_t plain = 0;
    Require(sceAjmInstanceCreate(context, 23, flags, &plain) == 0);
    for (int run = 0; run < 2; ++run) {
        std::vector<std::int16_t> output(input.size() + 4, untouched);
        PcmResults results;
        Submit(context, PcmJobs(batch, plain, run == 0 ? parameters : nullptr, 0, input, output, results));
        Require(results.decode.result == 0 && results.decode.inputConsumed == 940 && results.decode.outputWritten == 940);
        Require(results.decode.totalDecodedSamples == 235u * static_cast<std::uint64_t>(run + 1));
        Require(std::equal(input.begin(), input.end(), output.begin()) && output[input.size()] == untouched);
    }
    Require(sceAjmInstanceDestroy(context, plain) == 0);

    std::uint32_t invalid = 0;
    Require(sceAjmInstanceCreate(context, 23, flags, &invalid) == 0);
    {
        const std::uint32_t noChannels[3] = {0, 0, 44100};
        std::vector<std::int16_t> output(256 * 2);
        PcmResults results;
        Submit(context, PcmJobs(batch, invalid, noChannels, 0, input, output, results));
        Require(results.initialize[0] == 4 && results.decode.result == 1);
    }
    {
        const std::uint32_t otherFormat[3] = {1, 2, 44100};
        std::vector<std::int16_t> output(256 * 2);
        PcmResults results;
        Require(Refused(context, PcmJobs(batch, invalid, otherFormat, 0, input, output, results)));
    }
    Require(sceAjmInstanceDestroy(context, invalid) == 0);
}

void TestRunSidebandStopsAtOversizedField(std::uint32_t context) {
    constexpr std::uint64_t runMultipleFrames = 1ull << 12;
    constexpr std::uint64_t sidebandStream = 1ull << 47;
    std::vector<std::uint8_t> stream(1024, 0);
    std::memcpy(stream.data(), AT9_MONO_SILENT_SUPERFRAME, sizeof(AT9_MONO_SILENT_SUPERFRAME));
    std::uint32_t instance = 0;
    Require(sceAjmInstanceCreate(context, 1, 0, &instance) == 0);
    const At9Control start{{512, 0, 0}, {0xFE, 0x70, 0x1F, 0xF0}, 0};
    std::int32_t result[2] = {-1, -1};
    RunControl(context, instance, CONTROL_START, &start, sizeof(start), result);
    Require(result[0] == 0);

    std::vector<std::uint8_t> batch(4096);
    std::vector<std::int16_t> pcm(1024);
    std::uint8_t sideband[32];
    std::memset(sideband, 0xCD, sizeof(sideband));
    AjmBatchInfo info{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &info) == 0);
    Require(sceAjmBatchJobRun(&info, instance, sidebandStream | runMultipleFrames, stream.data(), stream.size(), pcm.data(), pcm.size() * sizeof(std::int16_t), sideband, 16) == 0);
    Submit(context, info);
    Require(std::all_of(sideband + 8, sideband + sizeof(sideband), [](std::uint8_t byte) { return byte == 0xCD; }));
    Require(sceAjmInstanceDestroy(context, instance) == 0);
}

void TestInlineBufferNullAddress(const char* ajmiLibrary) {
#ifdef _WIN32
    const char* nativeLibrary = "libSceAjm.native.prx";
#else
    const char* nativeLibrary = nullptr;
#endif
    const InlineBuffer nativeInline = reinterpret_cast<InlineBuffer>(ResolveExport(nativeLibrary, "sceAjmBatchJobInlineBuffer"));
    const InlineBuffer ajmiInline = reinterpret_cast<InlineBuffer>(ResolveExport(ajmiLibrary, "sceAjmBatchJobInlineBuffer_nid_disambig1"));
    for (const InlineBuffer inlineBuffer : {nativeInline, ajmiInline}) {
        std::uint8_t data[13];
        std::memset(data, 0x5A, sizeof(data));
        std::vector<std::uint8_t> batch(64, 0xCD);
        Require(inlineBuffer(batch.data(), data, sizeof(data), nullptr) == batch.data() + 24);
        Require(BatchWord(batch, 0) == 0xCDCDCDC7 && BatchWord(batch, 4) == 16);
        Require(std::memcmp(batch.data() + 8, data, sizeof(data)) == 0);
    }
}

}

struct At9ConsoleWord {
    std::uint32_t word;
    bool accepted;
    std::uint32_t expected[5];
};

void TestAt9ParseConfigConsoleWords() {
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    const At9ConsoleWord words[] = {
        {0xfe500ff0u, true, {1, 32000, 256, 1024, 512}},
        {0xfe000ff0u, true, {1, 11025, 64, 256, 512}},
        {0xfe100ff0u, true, {1, 12000, 64, 256, 512}},
        {0xfe200ff0u, true, {1, 16000, 128, 512, 512}},
        {0xfe300ff0u, true, {1, 22050, 128, 512, 512}},
        {0xfe400ff0u, true, {1, 24000, 128, 512, 512}},
        {0xfe600ff0u, true, {1, 44100, 256, 1024, 512}},
        {0xfe700ff0u, true, {1, 48000, 256, 1024, 512}},
        {0xfe800ff0u, false, {}},
        {0xfe900ff0u, false, {}},
        {0xfea00ff0u, false, {}},
        {0xfeb00ff0u, false, {}},
        {0xfec00ff0u, false, {}},
        {0xfed00ff0u, false, {}},
        {0xfee00ff0u, false, {}},
        {0xfef00ff0u, false, {}},
        {0xfe520ff0u, true, {2, 32000, 256, 1024, 512}},
        {0xfe540ff0u, true, {2, 32000, 256, 1024, 512}},
        {0xfe560ff0u, true, {6, 32000, 256, 1024, 512}},
        {0xfe580ff0u, true, {8, 32000, 256, 1024, 512}},
        {0xfe5a0ff0u, true, {4, 32000, 256, 1024, 512}},
        {0xfe5c0ff0u, false, {}},
        {0xfe5e0ff0u, false, {}},
        {0xfe500010u, true, {1, 32000, 256, 1024, 4}},
        {0xfe5007f0u, true, {1, 32000, 256, 1024, 256}},
        {0xfe500fd0u, true, {1, 32000, 256, 1024, 508}},
        {0xfe5017f0u, true, {1, 32000, 256, 1024, 768}},
        {0xfe501ff0u, true, {1, 32000, 256, 1024, 1024}},
        {0xfe503ff0u, true, {1, 32000, 256, 1024, 2048}},
        {0xfe507ff0u, true, {1, 32000, 256, 1024, 4096}},
        {0xfe50fff0u, true, {1, 32000, 256, 1024, 8192}},
        {0xfe500fe0u, true, {1, 32000, 256, 256, 128}},
        {0xfe500fe8u, false, {}},
        {0xfe500ff8u, false, {}},
        {0xfe510ff0u, false, {}},
        {0xfe500ff7u, false, {}},
        {0x00500ff0u, false, {}},
        {0xff500ff0u, false, {}},
        {0xfe521ff0u, true, {2, 32000, 256, 1024, 1024}},
        {0xfe541ff0u, true, {2, 32000, 256, 1024, 1024}},
        {0xfe563ff0u, true, {6, 32000, 256, 1024, 2048}},
        {0xfe821fe0u, false, {}},
        {0xfe821fe8u, false, {}},
        {0xfe821ff8u, false, {}},
        {0xfeb63fe8u, false, {}},
        {0xfe8e1fe0u, false, {}},
        {0xfef21fe0u, false, {}},
        {0x00000000u, false, {}},
        {0xffffffffu, false, {}},
    };
    for (const auto& entry : words) {
        const std::uint8_t config[4] = {static_cast<std::uint8_t>(entry.word >> 24), static_cast<std::uint8_t>(entry.word >> 16), static_cast<std::uint8_t>(entry.word >> 8), static_cast<std::uint8_t>(entry.word)};
        AjmDecAt9ConfigDataInfo info{};
        std::memset(&info, 0xAA, sizeof(info));
        const int result = sceAjmDecAt9ParseConfigData(config, &info);
        if (!entry.accepted) {
            Require(result == invalidParameter);
            continue;
        }
        Require(result == 0);
        Require(info.channels == entry.expected[0] && info.sample_rate == entry.expected[1] && info.frame_samples_per_channel == entry.expected[2]);
        Require(info.superframe_samples_per_channel == entry.expected[3] && info.superframe_size == entry.expected[4]);
    }
}

int main(int argc, char** argv) {
    Require(argc == 2);
    constexpr int invalidParameter = static_cast<int>(0x80930005);
    std::uint32_t context = 0;
    Require(sceAjmInitialize(0, nullptr) == invalidParameter);
    Require(sceAjmInitialize(0, &context) == 0 && context != 0);
    Require(sceAjmModuleRegister(context, 0, 1) == invalidParameter);
    Require(sceAjmModuleRegister(context, 0, -1) == invalidParameter);
    Require(sceAjmModuleRegister(context, 0, 0) == 0);
    Require(sceAjmModuleUnregister(context, 0) == 0);
    for (const std::uint32_t codec : {0u, 1u, 2u, 23u, 24u}) Require(sceAjmModuleRegister(context, codec, 0) == 0);

    const std::uint8_t stereo48k[4] = {0xFE, 0x72, 0x1F, 0xF0};
    AjmDecAt9ConfigDataInfo info{};
    Require(sceAjmDecAt9ParseConfigData(stereo48k, &info) == 0);
    Require(info.channels == 2 && info.sample_rate == 48000 && info.frame_samples_per_channel == 256);
    Require(info.superframe_samples_per_channel == 1024 && info.superframe_size == 1024);
    const std::uint8_t badHeader[4] = {0xFD, 0x72, 0x1F, 0xF0};
    Require(sceAjmDecAt9ParseConfigData(badHeader, &info) == invalidParameter);
    Require(sceAjmDecAt9ParseConfigData(nullptr, &info) == invalidParameter);
    errno = 71;
    Require(sceAjmDecAt9ParseConfigData(reinterpret_cast<const void*>(0x10), &info) == invalidParameter);
    Require(errno == 71);
    errno = 71;
    Require(sceAjmDecAt9ParseConfigData(stereo48k, reinterpret_cast<AjmDecAt9ConfigDataInfo*>(0x10)) == invalidParameter);
    Require(errno == 71);
    std::vector<std::uint8_t> batch(4096);
    AjmBatchInfo batchInfo{};
    Require(sceAjmBatchInitialize(batch.data(), batch.size(), &batchInfo) == 0);
    std::int64_t runResult = -1;
    Require(sceAjmBatchJobRunSplit(&batchInfo, 0, 0, nullptr, 1, nullptr, 0, &runResult, sizeof(runResult)) == invalidParameter && batchInfo.offset == 0);
    TestMp3ParseFrame();
    TestMp3ParseFrameConsoleTags();
    TestMp3ParseOfl();
    TestMp3MetadataBounds();
    TestMp3(context);
    TestMp3PartialHeader(context);
    TestMp3MultipleFramesCopyOnce(context);
    TestOpus(context);
    TestOpus(context, 1);
    TestOpusWholeInput(context);
    TestOpusMonoFamily255(context);
    TestOpusMultistreamFamily255(context, OPUS_STEREO, 3);
    constexpr std::uint8_t monoCodedSilence[] = {7, 0, 0x08, 0x0b, 0xe4, 0xb9, 0xa0, 0xbc, 0x84};
    TestOpusMultistreamFamily255(context, monoCodedSilence, 1);
    TestOpusFamilyZeroChannels(context);
    TestOpusSurround(context, 3, 0);
    for (std::size_t stream = 0; stream < 2; ++stream) {
        TestOpusSurround(context, 4, stream);
        TestOpusSurround(context, 5, stream);
        TestOpusSurround(context, 6, stream);
    }
    for (std::size_t stream = 0; stream < 3; ++stream) {
        TestOpusSurround(context, 7, stream);
        TestOpusSurround(context, 8, stream);
    }
    TestOpusInputBeyondStatedData(context, false);
    TestOpusInputBeyondStatedData(context, true);
    TestOpusPacketPastReadableInput(context);
    TestOpusDecodeSingle(context);
    TestOpusIntegerOutput(context);
    TestOpusPacketDuration(context);
    TestDecodeSingle(context);
    TestDecodeSplit(context);
    TestMp3DecodePacketsWithinOutput(context);
    TestMp3ChannelChangeAfterResamplerDrain(context);
    TestMp3PassthroughAfterChannelChange(context);
    TestGaplessDecode(context);
    TestMp3InitializeRestartsStream(context);
    TestCodecInfo(context);
    TestDtsEncoderJobGuard(context);
    TestGetInfo(context);
    TestGetStatistics(context);
    TestBatchBounds(context);
    TestJobBuffersUnmapped(context);
    TestBatchJobCountRange(context);
    TestBatchJobRunSplitChecks();
    TestBatchStartPriority(context);
    TestBatchWaitRelease(context);
    TestInstanceHandleLifetime(context);
    TestBatchCancel(context);
    TestInstanceContextOwnership(context);
    TestBatchContextOwnership(context);
    TestControlAt9(context);
    TestMultichannelAt9(context);
    TestAt9DecodeSingle(context);
    TestAt9ParseConfigConsoleWords();
    TestControlMp3(context);
    TestControlOpus(context);
    TestControlSidebandLayout(context);
    TestControlGaplessUpdate(context);
    TestControlPcmInitialize(context);
    TestOpusGaplessReset(context, 960, 0);
    TestOpusGaplessReset(context, 128, 0);
    TestOpusGaplessReset(context, 960, 2.0f);
    std::vector<std::int16_t> delayedAac;
    TestM4aacAdts(context, delayedAac);
    TestM4aacNondelay(context, delayedAac);
    TestM4aacInitialize(context);
    TestResampleOpus(context);
    TestResampledRefusedDrainKeepsFrames(context);
    TestResampledRefusedLaterBufferKeepsFrames(context);
    TestResampleMp3(context);
    TestResampleParametersEx(context);
    TestBuildersWithoutBuffers(context);
    TestResampleAt9(context);
    TestAt9GaplessRunStatus(context);
    TestAt9GaplessSegments(context);
    TestAt9GaplessFitsTrimmedOutput(context);
    TestAt9GaplessResetRestartsTotal(context);
    TestAt9RunDecodesWholeInput(context);
    TestAt9InitializeFromRiff(context);
    TestStrError();
    TestAt9FlagRules(context);
    TestPcmOverlap<std::int16_t>(context, 0, [](std::int16_t value) { return value; });
    TestPcmOverlap<std::int32_t>(context, 1, [](std::int16_t value) { return value * 65536; });
    TestPcmOverlap<float>(context, 2, [](std::int16_t value) { return value / 32768.0f; });
    TestPcmResample(context);
    TestPcmRefusedOutputKeepsInstance(context);
    TestOpusPendingOutput(context);
    TestOpusRefusedDrainKeepsPending(context);
    TestOpusRefusedLaterBufferKeepsUnwritten(context);
    TestConsoleBufferJobs(context);
    TestConsoleHandWrittenJobs(context);
    TestConsoleInlineBuffer(context, argv[1]);
    TestConsoleRunBufferRa(argv[1]);
    TestConsoleBuildersRejectUnmapped(argv[1]);
    TestConsoleBufferEdges(context);
    TestConsoleEmptyBatch(context);
    TestBatchGuestPointers(context);
    TestConsoleSingleFrameRun(context);
    TestControlResample(context);
    TestConsoleStaleHeaderBits(context);
    TestRunSidebandStopsAtOversizedField(context);
    TestInlineBufferNullAddress(argv[1]);
    Require(sceAjmDecWVorbisCreateHeaderPacket(nullptr) == static_cast<int>(0x8A6E0001));
    Require(sceAjmFinalize(context) == 0);
    TestModuleRegistration();
}
