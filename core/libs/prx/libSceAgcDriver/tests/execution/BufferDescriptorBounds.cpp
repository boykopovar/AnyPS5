#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

enum class Op { LoadDword, LoadDwordx4, LoadFormatX, LoadFormatXyzw, StoreDwordx4, StoreFormatXyzw };

struct LoadRow {
    Op op;
    std::uint32_t word1;
    std::uint32_t records;
    std::uint32_t word3;
    std::uint32_t packed;
    std::array<std::uint32_t, 4> expected;
    std::uint32_t pastRange;
};

struct StoreRow {
    Op op;
    std::uint32_t word3;
    std::uint32_t records;
    std::uint32_t landed;
    std::uint32_t pastRange;
};

constexpr std::array<LoadRow, 193> LoadRows{{
    {Op::LoadFormatX, 0x00000000u, 6u, 0x3103efacu, 0x00000000u, {0u}, 0x0u},
    {Op::LoadFormatX, 0x00000000u, 8u, 0x3103efacu, 0x00000000u, {0x80ff7f00u}, 0x0u},
    {Op::LoadFormatX, 0x00000000u, 8u, 0x3103efacu, 0x00000004u, {0u}, 0x0u},
    {Op::LoadFormatX, 0x00000000u, 12u, 0x3103efacu, 0x00000004u, {0x81017f80u}, 0x0u},
    {Op::LoadFormatX, 0x00000000u, 6u, 0x3103efa9u, 0x00000000u, {1u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x01014facu, 0x0000300cu, {0x3f3e3d3cu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x01014facu, 0x00003010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x01014facu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x01014facu, 0x0400200cu, {0x33323130u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x01014facu, 0x0400300cu, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 4u, 0x01014facu, 0x40000000u, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 4u, 0x01014facu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x11014facu, 0x0000300cu, {0x3f3e3d3cu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x11014facu, 0x00003010u, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 4u, 0x11014facu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x11014facu, 0x0400200cu, {0x33323130u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x11014facu, 0x0400300cu, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 4u, 0x11014facu, 0x40000000u, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 4u, 0x11014facu, 0x00000014u, {0xffff0000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x21014facu, 0x0000300cu, {0x3f3e3d3cu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x21014facu, 0x00003010u, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 4u, 0x21014facu, 0x00004000u, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 4u, 0x21014facu, 0x0400200cu, {0x33323130u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x21014facu, 0x0400300cu, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 4u, 0x21014facu, 0x40000000u, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 4u, 0x21014facu, 0x00000014u, {0xffff0000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 16u, 0x31014facu, 0x0000300cu, {0x3f3e3d3cu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x31014facu, 0x00003010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x31014facu, 0x00004000u, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00100000u, 20u, 0x31014facu, 0x0400200cu, {0x33323130u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x31014facu, 0x0400300cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x31014facu, 0x40000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00100000u, 4u, 0x31014facu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x01014facu, 0x00000010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x01014facu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x01014facu, 0x0400000cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x01014facu, 0x0800000cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x01014facu, 0x00001000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 0u, 0x01014facu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x11014facu, 0x00000010u, {0x7fff8000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x11014facu, 0x00000014u, {0xffff0000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00000000u, 20u, 0x11014facu, 0x0400000cu, {0x7fff8000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x11014facu, 0x0800000cu, {0xffff0000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00000000u, 20u, 0x11014facu, 0x00000000u, {0x80ff7f00u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x11014facu, 0x00014000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 0u, 0x11014facu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x21014facu, 0x00000010u, {0x7fff8000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x21014facu, 0x00000014u, {0xffff0000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00000000u, 20u, 0x21014facu, 0x0400000cu, {0x7fff8000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x21014facu, 0x0800000cu, {0xffff0000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDword, 0x00000000u, 20u, 0x21014facu, 0x00001000u, {0x80ff7f00u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 0u, 0x21014facu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x31014facu, 0x00000010u, {0x7fff8000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x31014facu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x31014facu, 0x0400000cu, {0x7fff8000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 18u, 0x31014facu, 0x0000000cu, {0x80010001u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 18u, 0x31014facu, 0x0400000cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 20u, 0x31014facu, 0x00001000u, {0x80ff7f00u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x00000000u, 0u, 0x31014facu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x01014facu, 0x00003000u, {0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x01014facu, 0x00003010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x01014facu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x01014facu, 0x04002000u, {0x00000000u, 0x55555555u, 0xaaaaaaaau, 0x33323130u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x01014facu, 0x0400300cu, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x01014facu, 0x40000000u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x01014facu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x11014facu, 0x0000300cu, {0x3f3e3d3cu, 0x43424140u, 0x47464544u, 0x4b4a4948u}, 0xeu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x11014facu, 0x00003010u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x11014facu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x11014facu, 0x0400200cu, {0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x11014facu, 0x0400300cu, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x11014facu, 0x40000000u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x11014facu, 0x00000014u, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x21014facu, 0x0000300cu, {0x3f3e3d3cu, 0x43424140u, 0x47464544u, 0x4b4a4948u}, 0xeu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x21014facu, 0x00003010u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x21014facu, 0x00004000u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x21014facu, 0x0400200cu, {0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x21014facu, 0x0400300cu, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x21014facu, 0x40000000u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x21014facu, 0x00000014u, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 16u, 0x31014facu, 0x00003000u, {0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x31014facu, 0x00003010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x31014facu, 0x00004000u, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x1u},
    {Op::LoadDwordx4, 0x00100000u, 20u, 0x31014facu, 0x04002000u, {0x00000000u, 0x55555555u, 0xaaaaaaaau, 0x33323130u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x31014facu, 0x0400300cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x31014facu, 0x40000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00100000u, 4u, 0x31014facu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x01014facu, 0x00000010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x01014facu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x01014facu, 0x0400000cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x01014facu, 0x0800000cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x01014facu, 0x00001000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 0u, 0x01014facu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x11014facu, 0x00000010u, {0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u}, 0xeu},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x11014facu, 0x00000014u, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0xfu},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x11014facu, 0x0400000cu, {0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u}, 0xeu},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x11014facu, 0x0800000cu, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0xfu},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x11014facu, 0x00000000u, {0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x11014facu, 0x00014000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 0u, 0x11014facu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x21014facu, 0x00000010u, {0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u}, 0xeu},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x21014facu, 0x00000014u, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0xfu},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x21014facu, 0x0400000cu, {0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u}, 0xeu},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x21014facu, 0x0800000cu, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0xfu},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x21014facu, 0x00001000u, {0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 0u, 0x21014facu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x31014facu, 0x00000004u, {0x81017f80u, 0x7e00fc00u, 0x80010001u, 0x7fff8000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x31014facu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x31014facu, 0x04000000u, {0x81017f80u, 0x7e00fc00u, 0x80010001u, 0x7fff8000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x31014facu, 0x04000004u, {0x7e00fc00u, 0x80010001u, 0x7fff8000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 20u, 0x31014facu, 0x00001000u, {0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u}, 0x0u},
    {Op::LoadDwordx4, 0x00000000u, 0u, 0x31014facu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x0104dfacu, 0x00003000u, {0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x0104dfacu, 0x00003010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x0104dfacu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x0104dfacu, 0x0000300cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x0104dfacu, 0x04002000u, {0x00000000u, 0x55555555u, 0xaaaaaaaau, 0x33323130u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x0104dfacu, 0x0400300cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x0104dfacu, 0x40000000u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x0104dfacu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x1104dfacu, 0x0000300cu, {0x3f3e3d3cu, 0x43424140u, 0x47464544u, 0x4b4a4948u}, 0xeu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x1104dfacu, 0x00003010u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x1104dfacu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x1104dfacu, 0x0400200cu, {0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x1104dfacu, 0x0400300cu, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x1104dfacu, 0x40000000u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x1104dfacu, 0x00000014u, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x2104dfacu, 0x0000300cu, {0x3f3e3d3cu, 0x43424140u, 0x47464544u, 0x4b4a4948u}, 0xeu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x2104dfacu, 0x00003010u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x2104dfacu, 0x00004000u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x2104dfacu, 0x0400200cu, {0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x2104dfacu, 0x0400300cu, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x2104dfacu, 0x40000000u, {0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x2104dfacu, 0x00000014u, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 16u, 0x3104dfacu, 0x00003000u, {0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x3104dfacu, 0x00003010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x3104dfacu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 20u, 0x3104dfacu, 0x04002000u, {0x00000000u, 0x55555555u, 0xaaaaaaaau, 0x33323130u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x3104dfacu, 0x0400300cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x3104dfacu, 0x40000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00100000u, 4u, 0x3104dfacu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x0104dfacu, 0x00000010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x0104dfacu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x0104dfacu, 0x0400000cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x0104dfacu, 0x0800000cu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x0104dfacu, 0x00001000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 0u, 0x0104dfacu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x1104dfacu, 0x00000010u, {0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u}, 0xeu},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x1104dfacu, 0x00000014u, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x1104dfacu, 0x0400000cu, {0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u}, 0xeu},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x1104dfacu, 0x0800000cu, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x1104dfacu, 0x00000000u, {0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x1104dfacu, 0x00014000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 0u, 0x1104dfacu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x2104dfacu, 0x00000010u, {0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u}, 0xeu},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x2104dfacu, 0x00000014u, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x2104dfacu, 0x0400000cu, {0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u}, 0xeu},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x2104dfacu, 0x0800000cu, {0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu}, 0xfu},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x2104dfacu, 0x00001000u, {0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 0u, 0x2104dfacu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x3104dfacu, 0x00000004u, {0x81017f80u, 0x7e00fc00u, 0x80010001u, 0x7fff8000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x3104dfacu, 0x00000010u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x3104dfacu, 0x00000014u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x3104dfacu, 0x04000000u, {0x81017f80u, 0x7e00fc00u, 0x80010001u, 0x7fff8000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x3104dfacu, 0x04000004u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 20u, 0x3104dfacu, 0x00001000u, {0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u}, 0x0u},
    {Op::LoadFormatXyzw, 0x00000000u, 0u, 0x3104dfacu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11014facu, 0x00001000u, {0x81017f80u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11014facu, 0x00007004u, {0x3f3e3d3cu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11014facu, 0x00008000u, {0x43424140u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11014facu, 0x00009004u, {0x67666564u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11214facu, 0x00001000u, {0x81017f80u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11214facu, 0x00007004u, {0x5f5e5d5cu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11214facu, 0x00008000u, {0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11214facu, 0x00009004u, {0x67666564u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11414facu, 0x00001000u, {0x81017f80u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11414facu, 0x00007004u, {0x9f9e9d9cu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11414facu, 0x00008000u, {0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11414facu, 0x00009004u, {0xa7a6a5a4u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11614facu, 0x00001000u, {0x81017f80u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11614facu, 0x00007004u, {0xa5000047u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11614facu, 0x00008000u, {0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11614facu, 0x00009004u, {0xa5000049u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x01014facu, 0x00001008u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 4u, 0x01014facu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11014facu, 0x00001008u, {0x47464544u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 4u, 0x11014facu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x21014facu, 0x00001008u, {0x47464544u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 4u, 0x21014facu, 0x00004000u, {0x7fff8000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x31014facu, 0x00001008u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 4u, 0x31014facu, 0x00004000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x40080000u, 64u, 0x11014facu, 0x00009004u, {0x4f4e4d4cu, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x11014facu, 0x04009000u, {0x4b4a4948u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
}};
constexpr std::array<LoadRow, 8> RawSoffsetRows{{
    {Op::LoadDword, 0x80080000u, 64u, 0x31014facu, 0x0403b000u, {0xa5000074u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 64u, 0x31014facu, 0x0403c000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x80080000u, 64u, 0x31014facu, 0x0403b000u, {0xa5000074u, 0xa5000075u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 4u, 0x31014facu, 0x04000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDword, 0x80080000u, 4u, 0x31014facu, 0x08000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x80080000u, 64u, 0x31014facu, 0x0403c000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x80080000u, 4u, 0x31014facu, 0x04000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
    {Op::LoadDwordx4, 0x80080000u, 4u, 0x31014facu, 0x08000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0x0u},
}};
constexpr std::array<StoreRow, 40> StoreRows{{
    {Op::StoreDwordx4, 0x0104dfacu, 0u, 0x0u, 0x0u},
    {Op::StoreDwordx4, 0x0104dfacu, 4u, 0x0u, 0x0u},
    {Op::StoreDwordx4, 0x0104dfacu, 8u, 0x0u, 0x0u},
    {Op::StoreDwordx4, 0x0104dfacu, 14u, 0x0u, 0x0u},
    {Op::StoreDwordx4, 0x0104dfacu, 16u, 0x0u, 0x0u},
    {Op::StoreDwordx4, 0x1104dfacu, 0u, 0x0u, 0x0u},
    {Op::StoreDwordx4, 0x1104dfacu, 4u, 0xfu, 0xeu},
    {Op::StoreDwordx4, 0x1104dfacu, 8u, 0xfu, 0xcu},
    {Op::StoreDwordx4, 0x1104dfacu, 14u, 0xfu, 0x8u},
    {Op::StoreDwordx4, 0x1104dfacu, 16u, 0xfu, 0x0u},
    {Op::StoreDwordx4, 0x2104dfacu, 0u, 0x0u, 0x0u},
    {Op::StoreDwordx4, 0x2104dfacu, 4u, 0xfu, 0xeu},
    {Op::StoreDwordx4, 0x2104dfacu, 8u, 0xfu, 0xcu},
    {Op::StoreDwordx4, 0x2104dfacu, 14u, 0xfu, 0x8u},
    {Op::StoreDwordx4, 0x2104dfacu, 16u, 0xfu, 0x0u},
    {Op::StoreDwordx4, 0x3104dfacu, 0u, 0x0u, 0x0u},
    {Op::StoreDwordx4, 0x3104dfacu, 4u, 0x1u, 0x0u},
    {Op::StoreDwordx4, 0x3104dfacu, 8u, 0x3u, 0x0u},
    {Op::StoreDwordx4, 0x3104dfacu, 14u, 0x7u, 0x0u},
    {Op::StoreDwordx4, 0x3104dfacu, 16u, 0xfu, 0x0u},
    {Op::StoreFormatXyzw, 0x0104dfacu, 0u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x0104dfacu, 4u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x0104dfacu, 8u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x0104dfacu, 14u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x0104dfacu, 16u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x1104dfacu, 0u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x1104dfacu, 4u, 0xfu, 0xeu},
    {Op::StoreFormatXyzw, 0x1104dfacu, 8u, 0xfu, 0xcu},
    {Op::StoreFormatXyzw, 0x1104dfacu, 14u, 0xfu, 0x8u},
    {Op::StoreFormatXyzw, 0x1104dfacu, 16u, 0xfu, 0x0u},
    {Op::StoreFormatXyzw, 0x2104dfacu, 0u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x2104dfacu, 4u, 0xfu, 0xeu},
    {Op::StoreFormatXyzw, 0x2104dfacu, 8u, 0xfu, 0xcu},
    {Op::StoreFormatXyzw, 0x2104dfacu, 14u, 0xfu, 0x8u},
    {Op::StoreFormatXyzw, 0x2104dfacu, 16u, 0xfu, 0x0u},
    {Op::StoreFormatXyzw, 0x3104dfacu, 0u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x3104dfacu, 4u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x3104dfacu, 8u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x3104dfacu, 14u, 0x0u, 0x0u},
    {Op::StoreFormatXyzw, 0x3104dfacu, 16u, 0xfu, 0x0u},
}};

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t StoreValue = 0x11111111u;
constexpr std::uint32_t Untouched = 0xeeeeeeeeu;
alignas(256) std::array<std::uint32_t, Lanes * 2> Input{};
alignas(256) std::array<std::uint32_t, Lanes * 4> Output{};
alignas(256) std::array<std::uint32_t, 192> Data{};
alignas(256) std::array<std::uint32_t, 64> Slot{};
std::vector<std::string> Mismatches;

template<std::uint32_t Opcode>
alignas(256) constexpr std::array<std::uint32_t, 15> LoadCode{
    0x34020083u, 0xe0341000u, 0x80000401u, 0xbf8c3f70u,
    0x7e140280u, 0x7e160280u, 0x7e180280u, 0x7e1a0280u,
    0xe0003000u | (Opcode << 18u), 0x0c020a04u, 0xbf8c3f70u,
    0x34040084u, 0xe0781000u, 0x80010a02u, 0xbf810000u,
};

template<std::uint32_t Opcode>
alignas(256) constexpr std::array<std::uint32_t, 11> StoreCode{
    0x7e0c02ffu, StoreValue, 0x7e0e02ffu, StoreValue + 1u, 0x7e1002ffu, StoreValue + 2u, 0x7e1202ffu, StoreValue + 3u,
    0xe0000000u | (Opcode << 18u), 0x80020600u, 0xbf810000u,
};

std::span<const std::uint32_t> Program(Op op) {
    switch (op) {
    case Op::LoadDword: return LoadCode<12u>;
    case Op::LoadDwordx4: return LoadCode<14u>;
    case Op::LoadFormatX: return LoadCode<0u>;
    case Op::LoadFormatXyzw: return LoadCode<3u>;
    case Op::StoreDwordx4: return StoreCode<30u>;
    case Op::StoreFormatXyzw: return StoreCode<7u>;
    }
    return {};
}

const char* Name(Op op) {
    switch (op) {
    case Op::LoadDword: return "buffer_load_dword";
    case Op::LoadDwordx4: return "buffer_load_dwordx4";
    case Op::LoadFormatX: return "buffer_load_format_x";
    case Op::LoadFormatXyzw: return "buffer_load_format_xyzw";
    case Op::StoreDwordx4: return "buffer_store_dwordx4";
    case Op::StoreFormatXyzw: return "buffer_store_format_xyzw";
    }
    return "";
}

std::array<std::uint32_t, 4> Descriptor(const void* data, std::uint32_t word1, std::uint32_t records, std::uint32_t word3) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), (word1 & 0xffff0000u) | static_cast<std::uint32_t>((address >> 32u) & 0xffffu), records, word3};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "%08x", value);
    return text;
}

std::string Fields(std::uint32_t word1, std::uint32_t records, std::uint32_t word3) {
    return "stride " + std::to_string((word1 >> 16u) & 0x3fffu) + (((word1 >> 31u) & 1u) != 0u ? " swizzled" : "") + " NUM_RECORDS " + std::to_string(records) + " word3 " + Hex(word3);
}

void Dispatch(AgcDriver::VulkanDevice& device, Op op, const std::array<std::uint32_t, 4>& data, std::uint32_t soffset, std::uint32_t invocations, bool reachable) {
    std::vector<std::uint32_t> userData(13, 0u);
    const auto input = Descriptor(Input.data(), 0u, sizeof(Input), 0x31016facu);
    const auto output = Descriptor(Output.data(), 0u, sizeof(Output), 0x31016facu);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(data.begin(), data.end(), userData.begin() + 8);
    userData[12] = soffset;
    const auto code = Program(op);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{invocations, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    const bool bound = std::ranges::any_of(result.bindings, [&](const ShaderRecompiler::DescriptorBinding& binding) {
        if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) return false;
        for (std::size_t element = 0; element + 4u <= binding.guestDescriptor.size(); element += 4u) {
            if (binding.guestDescriptor[element] == data[0] && binding.guestDescriptor[element + 2u] == data[2]) return true;
        }
        return false;
    });
    if (!bound && reachable) {
        std::string bindings;
        for (const auto& binding : result.bindings) {
            bindings += " [role " + std::to_string(static_cast<int>(binding.role));
            for (const auto word : binding.guestDescriptor) bindings += " " + Hex(word);
            bindings += "]";
        }
        Require(false, std::string(Name(op)) + " soffset " + std::to_string(soffset) + ": the tested V# " + Hex(data[0]) + " " + Hex(data[1]) + " " + Hex(data[2]) + " " + Hex(data[3]) + " is not bound as a guest buffer; bindings:" + bindings);
    }
    Require(std::ranges::none_of(result.bindings, [](const ShaderRecompiler::DescriptorBinding& binding) { return binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable; }), "the tested V# is read through its physical address");
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Loads(AgcDriver::VulkanDevice& device, std::span<const LoadRow> table) {
    std::map<std::tuple<Op, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>, std::vector<const LoadRow*>> groups;
    for (const auto& row : table) groups[{row.op, row.word1, row.records, row.word3, row.packed >> 24u}].push_back(&row);
    for (const auto& [key, rows] : groups) {
        const auto& [op, word1, records, word3, soffset] = key;
        Require(rows.size() <= Lanes, "too many rows for one dispatch");
        Input.fill(0u);
        for (std::size_t lane = 0; lane < rows.size(); ++lane) {
            Input[lane * 2u] = (rows[lane]->packed >> 12u) & 0xfffu;
            Input[lane * 2u + 1u] = rows[lane]->packed & 0xfffu;
        }
        Output.fill(0xdeadbeefu);
        Dispatch(device, op, Descriptor(Data.data(), word1, records, word3), soffset, Lanes, records != 0u);
        for (std::size_t lane = 0; lane < rows.size(); ++lane) {
            const auto& row = *rows[lane];
            for (std::uint32_t component = 0; component < (op == Op::LoadDword || op == Op::LoadFormatX ? 1u : 4u); ++component) {
                if (((row.pastRange >> component) & 1u) != 0u) continue;
                const auto value = Output[lane * 4u + component];
                if (value == row.expected[component]) continue;
                Mismatches.push_back(std::string(Name(op)) + " " + Fields(word1, records, word3) + " index " + std::to_string((row.packed >> 12u) & 0xfffu) + " offset " + std::to_string(row.packed & 0xfffu) + " soffset " + std::to_string(soffset) + " component " + std::to_string(component) + " is " + Hex(value) + ", expected " + Hex(row.expected[component]));
            }
        }
    }
}

void Stores(AgcDriver::VulkanDevice& device) {
    for (const auto& row : StoreRows) {
        Slot.fill(Untouched);
        Dispatch(device, row.op, Descriptor(Slot.data(), 0u, row.records, row.word3), 0u, 1u, row.landed != 0u);
        for (std::uint32_t dword = 0; dword < Slot.size(); ++dword) {
            if (dword < 4u && ((row.pastRange >> dword) & 1u) != 0u) continue;
            const auto expected = dword < 4u && ((row.landed >> dword) & 1u) != 0u ? StoreValue + dword : Untouched;
            if (Slot[dword] == expected) continue;
            Mismatches.push_back(std::string(Name(row.op)) + " " + Fields(0u, row.records, row.word3) + " dword " + std::to_string(dword) + " is " + Hex(Slot[dword]) + ", expected " + Hex(expected));
        }
    }
}

}

int main() {
    try {
        constexpr std::array<std::uint32_t, 12> head{0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u, 0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u, 0xffffffffu, 0x00000000u, 0x55555555u, 0xaaaaaaaau};
        for (std::uint32_t dword = 0; dword < Data.size(); ++dword) Data[dword] = dword < head.size() ? head[dword] : dword < 64u ? dword * 0x04040404u + 0x03020100u : 0xa5000000u | dword;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Loads(*device, LoadRows);
        Loads(*device, RawSoffsetRows);
        Stores(*device);
        for (const auto& mismatch : Mismatches) std::cerr << mismatch << '\n';
        Require(Mismatches.empty(), std::to_string(Mismatches.size()) + " buffer descriptor bounds mismatches");
        std::puts("buffer descriptor bounds tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
