#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t InputWords = 8;
constexpr std::uint32_t OutputWords = 4;
alignas(256) std::array<std::uint32_t, Threads * InputWords> Input{};
alignas(256) std::array<std::uint32_t, Threads * OutputWords> Output{};

alignas(256) constexpr std::array<std::uint32_t, 15> Code{
    0x34020085u, 0xe0381000u, 0x80000401u, 0xe0341010u, 0x80000801u, 0xbf8c3f70u, 0xd56e6a0au, 0x04220d04u,
    0xd501000cu, 0x01a90280u, 0x7e1a0280u, 0x34040084u, 0xe0781000u, 0x80010a02u, 0xbf810000u,
};
alignas(256) std::array<std::uint32_t, 16> RuntimeCode{};

constexpr std::uint64_t Triples[Threads][3] = {
    {0x0750000000000000ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x0740000000000000ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x8740000000000000ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x0000000000000001ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x800fffffffffffffull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x0010000000000000ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x0750000000000001ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x87533c55e718ebc5ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x080fffffffffffffull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x880fffffffffffffull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x0810000000000000ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x3ff0000000000000ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x7fefffffffffffffull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x7ff0000000000000ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x8000000000000000ull, 0x7fd0000000000000ull, 0x7000000000000000ull},
    {0x07533c55e718ebc5ull, 0xffe0000000000001ull, 0xdb80000000000001ull},
    {0x0740000000000000ull, 0x7fe0000000000000ull, 0x4fe0000000000000ull},
    {0x0740000000000000ull, 0x7fe0000000000000ull, 0x4ff0000000000000ull},
    {0x7fe0000000000000ull, 0x7000000000000000ull, 0x3000000000000000ull},
    {0xffefffffffffffffull, 0x7000000000000000ull, 0x3000000000000000ull},
    {0x7f80000000000001ull, 0x3ff0000000000000ull, 0x0030000000000000ull},
    {0xfa106059ee5c0cd1ull, 0xd2afffffffffffffull, 0x8dc0000000000000ull},
    {0x0000000000000003ull, 0x3ff0000000000000ull, 0x0030000000000000ull},
    {0x4000000000000000ull, 0x0008000000000000ull, 0x0020000000000000ull},
    {0x7f2a77e8b269294cull, 0x8000000000000001ull, 0x800fffffffffffffull},
    {0x4000000000000000ull, 0x0010000000000000ull, 0x7000000000000000ull},
    {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull},
    {0x0760000000000001ull, 0xffe0000000000001ull, 0xdb80000000000001ull},
    {0x00208f32e1dec305ull, 0xffd0000000000000ull, 0xdc7bfe087abc3ac6ull},
    {0x8010000000000001ull, 0x7fdfffffffffffffull, 0xd90fffffffffffffull},
    {0x8800000000000001ull, 0x7fdfffffffffffffull, 0xff60000000000001ull},
    {0x7cc457666348a7f0ull, 0xffcfffffffffffffull, 0x8360000000000000ull}
};

constexpr std::array<std::uint32_t, 4> Denormals{0x00u, 0x40u, 0x80u, 0xc0u};

constexpr std::uint64_t Expected[4][4][Threads] = {
    {
        {
            0x0000000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x0000000000000000ull,
            0x8000000000000000ull, 0x7ff0000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull,
            0x0000000000000000ull, 0x8000000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull,
            0x0740000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
            0x7ff0000000000000ull, 0xfff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull,
            0xfff8000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000000000000000ull,
            0x7ff0000000000000ull, 0xfff0000000000000ull, 0x8000000000000000ull, 0x7ff0000000000000ull
        },
        {
            0x0000000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff0000000000000ull,
            0xfff0000000000000ull, 0x7ff0000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull,
            0x0000000000000000ull, 0x8000000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull,
            0x0740000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
            0x7ff0000000000000ull, 0xfff0000000000000ull, 0x04e8000000000000ull, 0x4800000000000000ull,
            0x7ff0000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000000000000000ull,
            0x7ff0000000000000ull, 0xfff0000000000000ull, 0x8000000000000000ull, 0x7ff0000000000000ull
        },
        {
            0x0000010000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x0000000000000000ull,
            0x8000000000000000ull, 0x7ff0000000000000ull, 0x0000010000000000ull, 0x80000133c55e718full,
            0x0010000000000000ull, 0x8010000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x00000133c55e718full,
            0x0740000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
            0x7ff0000000000000ull, 0xfff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull,
            0xfff8000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000020000000000ull,
            0x7ff0000000000000ull, 0xfff0000000000000ull, 0x8008000000000000ull, 0x7ff0000000000000ull
        },
        {
            0x0000010000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff0000000000000ull,
            0xfff0000000000000ull, 0x7ff0000000000000ull, 0x0000010000000000ull, 0x80000133c55e718full,
            0x0010000000000000ull, 0x8010000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x00000133c55e718full,
            0x0740000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
            0x7ff0000000000000ull, 0xfff0000000000000ull, 0x04e8000000000000ull, 0x4800000000000000ull,
            0x7ff0000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000020000000000ull,
            0x7ff0000000000000ull, 0xfff0000000000000ull, 0x8008000000000000ull, 0x7ff0000000000000ull
        }
    },
    {
        {
            0x0000000000000000ull, 0x7ff0000000000000ull, 0xffefffffffffffffull, 0x0000000000000000ull,
            0x8000000000000000ull, 0x7ff0000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull,
            0x0000000000000000ull, 0x8000000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull,
            0x0740000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0xffefffffffffffffull,
            0x7ff0000000000000ull, 0xffefffffffffffffull, 0x0000000000000000ull, 0xfff8000000000000ull,
            0xfff8000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000000000000000ull,
            0x7ff0000000000000ull, 0xffefffffffffffffull, 0x8000000000000000ull, 0x7ff0000000000000ull
        },
        {
            0x0000000000000000ull, 0x7ff0000000000000ull, 0xffefffffffffffffull, 0x7ff0000000000000ull,
            0xffefffffffffffffull, 0x7ff0000000000000ull, 0x0000000000000000ull, 0x8000000000000000ull,
            0x0000000000000000ull, 0x8000000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull,
            0x0740000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0xffefffffffffffffull,
            0x7ff0000000000000ull, 0xffefffffffffffffull, 0x04e8000000000000ull, 0x4800000000000000ull,
            0x7ff0000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000000000000000ull,
            0x7ff0000000000000ull, 0xffefffffffffffffull, 0x8000000000000000ull, 0x7ff0000000000000ull
        },
        {
            0x0000010000000000ull, 0x7ff0000000000000ull, 0xffefffffffffffffull, 0x0000000000000000ull,
            0x8000000000000000ull, 0x7ff0000000000000ull, 0x0000010000000001ull, 0x80000133c55e718eull,
            0x0010000000000000ull, 0x800fffffffffffffull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x00000133c55e718full,
            0x0740000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0xffefffffffffffffull,
            0x7ff0000000000000ull, 0xffefffffffffffffull, 0x0000000000000000ull, 0xfff8000000000000ull,
            0xfff8000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000020000000001ull,
            0x7ff0000000000000ull, 0xffefffffffffffffull, 0x8008000000000000ull, 0x7ff0000000000000ull
        },
        {
            0x0000010000000000ull, 0x7ff0000000000000ull, 0xffefffffffffffffull, 0x7ff0000000000000ull,
            0xffefffffffffffffull, 0x7ff0000000000000ull, 0x0000010000000001ull, 0x80000133c55e718eull,
            0x0010000000000000ull, 0x800fffffffffffffull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x00000133c55e718full,
            0x0740000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0xffefffffffffffffull,
            0x7ff0000000000000ull, 0xffefffffffffffffull, 0x04e8000000000000ull, 0x4800000000000000ull,
            0x7ff0000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000020000000001ull,
            0x7ff0000000000000ull, 0xffefffffffffffffull, 0x8008000000000000ull, 0x7ff0000000000000ull
        }
    },
    {
        {
            0x0000000000000000ull, 0x7fefffffffffffffull, 0xfff0000000000000ull, 0x0000000000000000ull,
            0x8000000000000000ull, 0x7fefffffffffffffull, 0x0000000000000000ull, 0x8000000000000000ull,
            0x0000000000000000ull, 0x8000000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull,
            0x0740000000000000ull, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xfff0000000000000ull,
            0x7fefffffffffffffull, 0xfff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull,
            0xfff8000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000000000000000ull,
            0x7fefffffffffffffull, 0xfff0000000000000ull, 0x8000000000000000ull, 0x7fefffffffffffffull
        },
        {
            0x0000000000000000ull, 0x7fefffffffffffffull, 0xfff0000000000000ull, 0x7fefffffffffffffull,
            0xfff0000000000000ull, 0x7fefffffffffffffull, 0x0000000000000000ull, 0x8000000000000000ull,
            0x0000000000000000ull, 0x8000000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull,
            0x0740000000000000ull, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xfff0000000000000ull,
            0x7fefffffffffffffull, 0xfff0000000000000ull, 0x04e8000000000000ull, 0x4800000000000000ull,
            0x7fefffffffffffffull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000000000000000ull,
            0x7fefffffffffffffull, 0xfff0000000000000ull, 0x8000000000000000ull, 0x7fefffffffffffffull
        },
        {
            0x0000010000000000ull, 0x7fefffffffffffffull, 0xfff0000000000000ull, 0x0000000000000000ull,
            0x8000000000000000ull, 0x7fefffffffffffffull, 0x0000010000000000ull, 0x80000133c55e718full,
            0x000fffffffffffffull, 0x8010000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x00000133c55e718eull,
            0x0740000000000000ull, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xfff0000000000000ull,
            0x7fefffffffffffffull, 0xfff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull,
            0xfff8000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000020000000000ull,
            0x7fefffffffffffffull, 0xfff0000000000000ull, 0x8008000000000001ull, 0x7fefffffffffffffull
        },
        {
            0x0000010000000000ull, 0x7fefffffffffffffull, 0xfff0000000000000ull, 0x7fefffffffffffffull,
            0xfff0000000000000ull, 0x7fefffffffffffffull, 0x0000010000000000ull, 0x80000133c55e718full,
            0x000fffffffffffffull, 0x8010000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x00000133c55e718eull,
            0x0740000000000000ull, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xfff0000000000000ull,
            0x7fefffffffffffffull, 0xfff0000000000000ull, 0x04e8000000000000ull, 0x4800000000000000ull,
            0x7fefffffffffffffull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000020000000000ull,
            0x7fefffffffffffffull, 0xfff0000000000000ull, 0x8008000000000001ull, 0x7fefffffffffffffull
        }
    },
    {
        {
            0x0000000000000000ull, 0x7fefffffffffffffull, 0xffefffffffffffffull, 0x0000000000000000ull,
            0x8000000000000000ull, 0x7fefffffffffffffull, 0x0000000000000000ull, 0x8000000000000000ull,
            0x0000000000000000ull, 0x8000000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull,
            0x0740000000000000ull, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xffefffffffffffffull,
            0x7fefffffffffffffull, 0xffefffffffffffffull, 0x0000000000000000ull, 0xfff8000000000000ull,
            0xfff8000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000000000000000ull,
            0x7fefffffffffffffull, 0xffefffffffffffffull, 0x8000000000000000ull, 0x7fefffffffffffffull
        },
        {
            0x0000000000000000ull, 0x7fefffffffffffffull, 0xffefffffffffffffull, 0x7fefffffffffffffull,
            0xffefffffffffffffull, 0x7fefffffffffffffull, 0x0000000000000000ull, 0x8000000000000000ull,
            0x0000000000000000ull, 0x8000000000000000ull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull,
            0x0740000000000000ull, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xffefffffffffffffull,
            0x7fefffffffffffffull, 0xffefffffffffffffull, 0x04e8000000000000ull, 0x4800000000000000ull,
            0x7fefffffffffffffull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000000000000000ull,
            0x7fefffffffffffffull, 0xffefffffffffffffull, 0x8000000000000000ull, 0x7fefffffffffffffull
        },
        {
            0x0000010000000000ull, 0x7fefffffffffffffull, 0xffefffffffffffffull, 0x0000000000000000ull,
            0x8000000000000000ull, 0x7fefffffffffffffull, 0x0000010000000000ull, 0x80000133c55e718eull,
            0x000fffffffffffffull, 0x800fffffffffffffull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x00000133c55e718eull,
            0x0740000000000000ull, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xffefffffffffffffull,
            0x7fefffffffffffffull, 0xffefffffffffffffull, 0x0000000000000000ull, 0xfff8000000000000ull,
            0xfff8000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000020000000000ull,
            0x7fefffffffffffffull, 0xffefffffffffffffull, 0x8008000000000000ull, 0x7fefffffffffffffull
        },
        {
            0x0000010000000000ull, 0x7fefffffffffffffull, 0xffefffffffffffffull, 0x7fefffffffffffffull,
            0xffefffffffffffffull, 0x7fefffffffffffffull, 0x0000010000000000ull, 0x80000133c55e718eull,
            0x000fffffffffffffull, 0x800fffffffffffffull, 0x0010000000000000ull, 0x37f0000000000000ull,
            0x77efffffffffffffull, 0x7ff0000000000000ull, 0x8000000000000000ull, 0x00000133c55e718eull,
            0x0740000000000000ull, 0x7fefffffffffffffull, 0x7fefffffffffffffull, 0xffefffffffffffffull,
            0x7fefffffffffffffull, 0xffefffffffffffffull, 0x04e8000000000000ull, 0x4800000000000000ull,
            0x7fefffffffffffffull, 0x4000000000000000ull, 0xfff8000000000000ull, 0x0000020000000000ull,
            0x7fefffffffffffffull, 0xffefffffffffffffull, 0x8008000000000000ull, 0x7fefffffffffffffull
        }
    }
};

constexpr std::uint32_t ExpectedVcc[4][Threads] = {
    {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 1u},
    {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 1u},
    {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 1u},
    {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 1u}
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%016llx", static_cast<unsigned long long>(value));
    return text;
}

std::span<const std::uint32_t> SetRoundMode(std::uint32_t field) {
    RuntimeCode[0] = 0xbfa40000u | field;
    std::copy(Code.begin(), Code.end(), RuntimeCode.begin() + 1);
    return RuntimeCode;
}

void Run(AgcDriver::VulkanDevice& device, bool preserve, ShaderRecompiler::ShaderFloatMode floatMode, std::span<const std::uint32_t> code) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t operand = 0; operand < 3u; ++operand) {
            Input[tid * InputWords + operand * 2u] = static_cast<std::uint32_t>(Triples[tid][operand]);
            Input[tid * InputWords + operand * 2u + 1u] = static_cast<std::uint32_t>(Triples[tid][operand] >> 32u);
        }
    }
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.target.float64DenormPreserve = request.target.float64DenormPreserve && preserve;
    request.context.floatMode = floatMode;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

std::uint32_t Check(std::uint32_t rounding, std::uint32_t denormal, const std::string& mode, bool exact) {
    std::uint32_t skipped = 0;
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint64_t actual = Output[tid * OutputWords] | static_cast<std::uint64_t>(Output[tid * OutputWords + 1u]) << 32u;
        const std::uint32_t vcc = Output[tid * OutputWords + 2u];
        const std::uint64_t expected = Expected[rounding][denormal][tid];
        const std::string operands = Hex(Triples[tid][0]) + ", " + Hex(Triples[tid][1]) + ", " + Hex(Triples[tid][2]);
        Require(vcc == ExpectedVcc[denormal][tid], "v_div_scale_f64 VCC " + mode + " of " + operands + " is " + std::to_string(vcc) + ", expected " + std::to_string(ExpectedVcc[denormal][tid]));
        if (actual == expected) continue;
        const std::string message = "v_div_scale_f64 " + mode + " of " + operands + " is " + Hex(actual) + ", expected " + Hex(expected);
        const bool flushedToZero = (Triples[tid][0] & 0x7fffffffffffffffull) == 0x080fffffffffffffull && (expected & 0x7fffffffffffffffull) == 0x0010000000000000ull && actual == (expected & 0x8000000000000000ull);
        const bool denormalRow = IsF64Denormal(Triples[tid][0]) || IsF64Denormal(Triples[tid][1]) || IsF64Denormal(Triples[tid][2]) || IsF64Denormal(expected) || flushedToZero;
        Require(!exact && denormalRow, message);
        std::printf("skipped %s, the device has no DenormPreserve 64\n", message.c_str());
        ++skipped;
    }
    return skipped;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!TargetHasCapability(device->Target(), spv::CapabilityFloat64)) {
            std::puts("skipped, the device has no shaderFloat64");
            return VulkanTestSkipped;
        }
        std::uint32_t checked = 0u;
        std::uint32_t skipped = 0u;
        for (const bool preserve : {true, false}) {
            if (!preserve && !device->Target().float64DenormPreserve) continue;
            const std::string target = preserve ? "" : " without DenormPreserve 64";
            for (std::uint32_t rounding = 0u; rounding < 4u; ++rounding) {
                if (!preserve && rounding == 0u) continue;
                const bool exact = rounding != 0u || device->Target().float64DenormPreserve;
                for (std::uint32_t denormal = 0u; denormal < Denormals.size(); ++denormal) {
                    for (const bool ieee : {false, true}) {
                        const std::uint32_t field = rounding << 2u;
                        const std::string flags = std::string(ieee ? ", IEEE=1" : ", IEEE=0") + target;
                        Run(*device, preserve, ShaderRecompiler::ShaderFloatMode{0x30u | Denormals[denormal] | field, false, ieee, false}, Code);
                        skipped += Check(rounding, denormal, "FLOAT_MODE " + Hex(0x30u | Denormals[denormal] | field) + flags, exact);
                        ++checked;
                        if (rounding == 0u) continue;
                        Run(*device, preserve, ShaderRecompiler::ShaderFloatMode{0x30u | Denormals[denormal], false, ieee, false}, SetRoundMode(field));
                        skipped += Check(rounding, denormal, "s_round_mode " + Hex(field) + " after FLOAT_MODE " + Hex(0x30u | Denormals[denormal]) + flags, exact);
                        ++checked;
                    }
                }
            }
        }
        if (skipped != 0u) {
            std::printf("skipped, %u results depend on f64 denormals the device does not keep\n", skipped);
            return VulkanTestSkipped;
        }
        std::printf("v_div_scale_f64 third-value tests passed (%u runs)\n", checked);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
