#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "SplitStateAbi.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

using AgcDriver::Graphics::Require;
using namespace ShaderRecompiler;

constexpr std::uint32_t Records = 4;
constexpr std::uint32_t Textures = 3;

struct alignas(4096) GuestData {
    std::array<std::array<std::uint32_t, 8>, Records> table{};
    std::array<std::uint32_t, 64> output{};
};

alignas(256) std::array<std::array<std::uint32_t, 64>, Textures> textures{};
std::array<GuestData, 3> guest;

alignas(256) constexpr std::array<std::uint32_t, 46> WholeWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xe0382000u, 0x80000201u, 0xe0382010u, 0x80000601u,
    0xbf8c3f70u, 0xbe94037eu, 0xbe961314u, 0xd7600008u, 0x00002d02u, 0xd7600009u, 0x00002d03u, 0xd760000au,
    0x00002d04u, 0xd760000bu, 0x00002d05u, 0xd760000cu, 0x00002d06u, 0xd760000du, 0x00002d07u, 0xd760000eu,
    0x00002d08u, 0xd760000fu, 0x00002d09u, 0xbe98037eu, 0x7da40408u, 0x7da40609u, 0x7da4080au, 0x7da40a0bu,
    0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xf0000f08u, 0x00020a0eu, 0xbe9a037eu, 0x8a141a14u,
    0xbefe0318u, 0xbf85ffe0u, 0xbf8c3f70u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 60> MaskedTableWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0x7e040280u, 0x7e060280u, 0x7e080280u, 0x7e0a0280u,
    0x7e0c0280u, 0x7e0e0280u, 0x7e100280u, 0x7e120280u, 0xbe9c037eu, 0xe0302000u, 0x80011000u, 0xbf8c3f70u,
    0x7daa2087u, 0xe0382000u, 0x80000201u, 0xe0382010u, 0x80000601u, 0xbf8c3f70u, 0xbefe031cu, 0xbe94037eu,
    0xbe961314u, 0xd7600008u, 0x00002d02u, 0xd7600009u, 0x00002d03u, 0xd760000au, 0x00002d04u, 0xd760000bu,
    0x00002d05u, 0xd760000cu, 0x00002d06u, 0xd760000du, 0x00002d07u, 0xd760000eu, 0x00002d08u, 0xd760000fu,
    0x00002d09u, 0xbe98037eu, 0x7da40408u, 0x7da40609u, 0x7da4080au, 0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du,
    0x7da4100eu, 0x7da4120fu, 0xf0000f08u, 0x00020a0eu, 0xbe9a037eu, 0x8a141a14u, 0xbefe0318u, 0xbf85ffe0u,
    0xbf8c3f70u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 50> PartialWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0x36200087u, 0xbe9c037eu, 0x7daa2087u, 0xe0382000u,
    0x80000201u, 0xe0382010u, 0x80000601u, 0xbf8c3f70u, 0xbe94037eu, 0xbe961314u, 0xd7600008u, 0x00002d02u,
    0xd7600009u, 0x00002d03u, 0xd760000au, 0x00002d04u, 0xd760000bu, 0x00002d05u, 0xd760000cu, 0x00002d06u,
    0xd760000du, 0x00002d07u, 0xd760000eu, 0x00002d08u, 0xd760000fu, 0x00002d09u, 0xbe98037eu, 0x7da40408u,
    0x7da40609u, 0x7da4080au, 0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xf0000f08u,
    0x00020a0eu, 0xbe9a037eu, 0x8a141a14u, 0xbefe0318u, 0xbf85ffe0u, 0xbf8c3f70u, 0xbefe031cu, 0xe0702000u,
    0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 50> PartialWave64{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0x36200087u, 0xbe9c047eu, 0x7daa2087u, 0xe0382000u,
    0x80000201u, 0xe0382010u, 0x80000601u, 0xbf8c3f70u, 0xbe94047eu, 0xbe961414u, 0xd7600008u, 0x00002d02u,
    0xd7600009u, 0x00002d03u, 0xd760000au, 0x00002d04u, 0xd760000bu, 0x00002d05u, 0xd760000cu, 0x00002d06u,
    0xd760000du, 0x00002d07u, 0xd760000eu, 0x00002d08u, 0xd760000fu, 0x00002d09u, 0xbe98047eu, 0x7da40408u,
    0x7da40609u, 0x7da4080au, 0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xf0000f08u,
    0x00020a0eu, 0xbe9a047eu, 0x8a941a14u, 0xbefe0418u, 0xbf85ffe0u, 0xbf8c3f70u, 0xbefe041cu, 0xe0702000u,
    0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 50> GuardedWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e1402c1u, 0xbe9c037eu, 0x7da80202u, 0xbf880026u, 0xe0382000u,
    0x80000201u, 0xe0382010u, 0x80000601u, 0xbf8c3f70u, 0xbe94037eu, 0xbe961314u, 0xd7600008u, 0x00002d02u,
    0xd7600009u, 0x00002d03u, 0xd760000au, 0x00002d04u, 0xd760000bu, 0x00002d05u, 0xd760000cu, 0x00002d06u,
    0xd760000du, 0x00002d07u, 0xd760000eu, 0x00002d08u, 0xd760000fu, 0x00002d09u, 0xbe98037eu, 0x7da40408u,
    0x7da40609u, 0x7da4080au, 0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xf0000f08u,
    0x00020a0eu, 0xbe9a037eu, 0x8a141a14u, 0xbefe0318u, 0xbf85ffe0u, 0xbf8c3f70u, 0xbefe031cu, 0xe0702000u,
    0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 59> StaleWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0x7e040208u, 0x7e060209u, 0x7e08020au, 0x7e0a020bu,
    0x7e0c020cu, 0x7e0e020du, 0x7e10020eu, 0x7e12020fu, 0x36200087u, 0xbe9c037eu, 0x7daa2087u, 0xe0382000u,
    0x80000201u, 0xe0382010u, 0x80000601u, 0xbf8c3f70u, 0xbefe031cu, 0xbe94037eu, 0xbe961314u, 0xd7600008u,
    0x00002d02u, 0xd7600009u, 0x00002d03u, 0xd760000au, 0x00002d04u, 0xd760000bu, 0x00002d05u, 0xd760000cu,
    0x00002d06u, 0xd760000du, 0x00002d07u, 0xd760000eu, 0x00002d08u, 0xd760000fu, 0x00002d09u, 0xbe98037eu,
    0x7da40408u, 0x7da40609u, 0x7da4080au, 0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu,
    0xf0000f08u, 0x00020a0eu, 0xbe9a037eu, 0x8a141a14u, 0xbefe0318u, 0xbf85ffe0u, 0xbf8c3f70u, 0xbefe031cu,
    0xe0702000u, 0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 37> FirstLaneWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xe0382000u, 0x80000201u, 0xe0382010u, 0x80000601u,
    0xbf8c3f70u, 0xbe94037eu, 0x7e100502u, 0x7e120503u, 0x7e140504u, 0x7e160505u, 0x7e180506u, 0x7e1a0507u,
    0x7e1c0508u, 0x7e1e0509u, 0xbe98037eu, 0x7da40408u, 0x7da40609u, 0x7da4080au, 0x7da40a0bu, 0x7da40c0cu,
    0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xf0000f08u, 0x00020a0eu, 0xbe9a037eu, 0x8a7e1a18u, 0xbf85ffeau,
    0xbf8c3f70u, 0xbefe0314u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 42> Compare64Wave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xe0382000u, 0x80000201u, 0xe0382010u, 0x80000601u,
    0xbf8c3f70u, 0xbe94037eu, 0xbe961314u, 0xd7600008u, 0x00002d02u, 0xd7600009u, 0x00002d03u, 0xd760000au,
    0x00002d04u, 0xd760000bu, 0x00002d05u, 0xd760000cu, 0x00002d06u, 0xd760000du, 0x00002d07u, 0xd760000eu,
    0x00002d08u, 0xd760000fu, 0x00002d09u, 0xbe98037eu, 0x7de40408u, 0x7de4080au, 0x7de40c0cu, 0x7de4100eu,
    0xf0000f08u, 0x00020a0eu, 0xbe9a037eu, 0x8a141a14u, 0xbefe0318u, 0xbf85ffe4u, 0xbf8c3f70u, 0xe0702000u,
    0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 68> MaskedStaleWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0x7e040280u, 0x7e060280u, 0x7e080280u, 0x7e0a0280u,
    0x7e0c0280u, 0x7e0e0280u, 0x7e100280u, 0x7e120280u, 0x36200087u, 0xbe9c037eu, 0x7da42087u, 0x7e040208u,
    0x7e060209u, 0x7e08020au, 0x7e0a020bu, 0x7e0c020cu, 0x7e0e020du, 0x7e10020eu, 0x7e12020fu, 0xbefe031cu,
    0x7daa2087u, 0xe0382000u, 0x80000201u, 0xe0382010u, 0x80000601u, 0xbf8c3f70u, 0xbefe031cu, 0xbe94037eu,
    0xbe961314u, 0xd7600008u, 0x00002d02u, 0xd7600009u, 0x00002d03u, 0xd760000au, 0x00002d04u, 0xd760000bu,
    0x00002d05u, 0xd760000cu, 0x00002d06u, 0xd760000du, 0x00002d07u, 0xd760000eu, 0x00002d08u, 0xd760000fu,
    0x00002d09u, 0xbe98037eu, 0x7da40408u, 0x7da40609u, 0x7da4080au, 0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du,
    0x7da4100eu, 0x7da4120fu, 0xf0000f08u, 0x00020a0eu, 0xbe9a037eu, 0x8a141a14u, 0xbefe0318u, 0xbf85ffe0u,
    0xbf8c3f70u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 45> SevenDwordsWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xe0382000u, 0x80000201u, 0xe0382010u, 0x80000601u,
    0xbf8c3f70u, 0xbe94037eu, 0xbe961314u, 0xd7600008u, 0x00002d02u, 0xd7600009u, 0x00002d03u, 0xd760000au,
    0x00002d04u, 0xd760000bu, 0x00002d05u, 0xd760000cu, 0x00002d06u, 0xd760000du, 0x00002d07u, 0xd760000eu,
    0x00002d08u, 0xd760000fu, 0x00002d09u, 0xbe98037eu, 0x7da40408u, 0x7da40609u, 0x7da4080au, 0x7da40a0bu,
    0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0xf0000f08u, 0x00020a0eu, 0xbe9a037eu, 0x8a141a14u, 0xbefe0318u,
    0xbf85ffe1u, 0xbf8c3f70u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 46> OutsideWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xe0382000u, 0x80000201u, 0xe0382010u, 0x80000601u,
    0xbf8c3f70u, 0xbe94037eu, 0xbe961314u, 0xd7600008u, 0x00002d02u, 0xd7600009u, 0x00002d03u, 0xd760000au,
    0x00002d04u, 0xd760000bu, 0x00002d05u, 0xd760000cu, 0x00002d06u, 0xd760000du, 0x00002d07u, 0xd760000eu,
    0x00002d08u, 0xd760000fu, 0x00002d09u, 0xbe98037eu, 0x7da40408u, 0x7da40609u, 0x7da4080au, 0x7da40a0bu,
    0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xbe9a037eu, 0x8a141a14u, 0xbefe0318u, 0xf0000f08u,
    0x00020a0eu, 0xbf85ffe0u, 0xbf8c3f70u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 46> StoreWave32{
    0x36020083u, 0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xe0382000u, 0x80000201u, 0xe0382010u, 0x80000601u,
    0xbf8c3f70u, 0xbe94037eu, 0xbe961314u, 0xd7600008u, 0x00002d02u, 0xd7600009u, 0x00002d03u, 0xd760000au,
    0x00002d04u, 0xd760000bu, 0x00002d05u, 0xd760000cu, 0x00002d06u, 0xd760000du, 0x00002d07u, 0xd760000eu,
    0x00002d08u, 0xd760000fu, 0x00002d09u, 0xbe98037eu, 0x7da40408u, 0x7da40609u, 0x7da4080au, 0x7da40a0bu,
    0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xf0200f08u, 0x00020a0eu, 0xbe9a037eu, 0x8a141a14u,
    0xbefe0318u, 0xbf85ffe0u, 0xbf8c3f70u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};


std::array<std::uint32_t, 4> Buffer(const void* pointer, std::uint32_t stride, std::uint32_t records) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) | (stride << 16u), records, 0x01016facu};
}

std::array<std::uint32_t, 8> Image(std::uint32_t texture) {
    const auto address = reinterpret_cast<std::uintptr_t>(textures[texture].data());
    const std::uint32_t format = texture == 1u ? 22u : 20u;
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u) | (format << 20u) | (3u << 30u), 7u, 0x90000facu, 0u, 0u, 0u, 0u};
}

alignas(256) constexpr std::array<std::uint32_t, 55> ChosenFirstLaneWave32{
    0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xf42c0600u, 0xfa000000u, 0xf42c0800u, 0xfa000020u, 0xbf8c0000u,
    0x36020081u, 0x7d8a0280u, 0x7e040220u, 0x02040418u, 0x7e060221u, 0x02060619u, 0x7e080222u, 0x0208081au,
    0x7e0a0223u, 0x020a0a1bu, 0x7e0c0224u, 0x020c0c1cu, 0x7e0e0225u, 0x020e0e1du, 0x7e100226u, 0x0210101eu,
    0x7e120227u, 0x0212121fu, 0xbea8037eu, 0xbeaa037eu, 0x7e100502u, 0x7e120503u, 0x7e140504u, 0x7e160505u,
    0x7e180506u, 0x7e1a0507u, 0x7e1c0508u, 0x7e1e0509u, 0xbeae037eu, 0x7da40408u, 0x7da40609u, 0x7da4080au,
    0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xf0000f08u, 0x00020a0eu, 0x8a287e28u,
    0x8a7e7e2eu, 0xbf89ffeau, 0xbefe032au, 0xbf8c0000u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 64> ChosenReadLaneWave32{
    0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xf42c0600u, 0xfa000000u, 0xf42c0800u, 0xfa000020u, 0xbf8c0000u,
    0x36020081u, 0x7d8a0280u, 0x7e040220u, 0x02040418u, 0x7e060221u, 0x02060619u, 0x7e080222u, 0x0208081au,
    0x7e0a0223u, 0x020a0a1bu, 0x7e0c0224u, 0x020c0c1cu, 0x7e0e0225u, 0x020e0e1du, 0x7e100226u, 0x0210101eu,
    0x7e120227u, 0x0212121fu, 0xbea8037eu, 0xbeaa037eu, 0xbeac1328u, 0xd7600008u, 0x00005902u, 0xd7600009u,
    0x00005903u, 0xd760000au, 0x00005904u, 0xd760000bu, 0x00005905u, 0xd760000cu, 0x00005906u, 0xd760000du,
    0x00005907u, 0xd760000eu, 0x00005908u, 0xd760000fu, 0x00005909u, 0xbeae037eu, 0x7da40408u, 0x7da40609u,
    0x7da4080au, 0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xf0000f08u, 0x00020a0eu,
    0x8a287e28u, 0x8a7e7e2eu, 0xbf89ffe1u, 0xbefe032au, 0xbf8c0000u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 58> ChosenUnderExecWave32{
    0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xf42c0600u, 0xfa000000u, 0xf42c0800u, 0xfa000020u, 0xbf8c0000u,
    0x36020081u, 0x7d8a0280u, 0xbeb23c6au, 0x7e040220u, 0x7e060221u, 0x7e080222u, 0x7e0a0223u, 0x7e0c0224u,
    0x7e0e0225u, 0x7e100226u, 0x7e120227u, 0x897e327eu, 0x7e040218u, 0x7e060219u, 0x7e08021au, 0x7e0a021bu,
    0x7e0c021cu, 0x7e0e021du, 0x7e10021eu, 0x7e12021fu, 0xbefe0332u, 0xbea8037eu, 0xbeaa037eu, 0x7e100502u,
    0x7e120503u, 0x7e140504u, 0x7e160505u, 0x7e180506u, 0x7e1a0507u, 0x7e1c0508u, 0x7e1e0509u, 0xbeae037eu,
    0x7da40408u, 0x7da40609u, 0x7da4080au, 0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu,
    0xf0000f08u, 0x00020a0eu, 0x8a287e28u, 0x8a7e7e2eu, 0xbf89ffeau, 0xbefe032au, 0xbf8c0000u, 0xe0702000u,
    0x80010a00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 64> ChosenReadLaneWave64{
    0x2c1c0082u, 0x7e1e0280u, 0x7e140280u, 0xf42c0600u, 0xfa000000u, 0xf42c0800u, 0xfa000020u, 0xbf8c0000u,
    0x36020081u, 0x7d8a0280u, 0x7e040220u, 0x02040418u, 0x7e060221u, 0x02060619u, 0x7e080222u, 0x0208081au,
    0x7e0a0223u, 0x020a0a1bu, 0x7e0c0224u, 0x020c0c1cu, 0x7e0e0225u, 0x020e0e1du, 0x7e100226u, 0x0210101eu,
    0x7e120227u, 0x0212121fu, 0xbea8047eu, 0xbeaa047eu, 0xbeac1428u, 0xd7600008u, 0x00005902u, 0xd7600009u,
    0x00005903u, 0xd760000au, 0x00005904u, 0xd760000bu, 0x00005905u, 0xd760000cu, 0x00005906u, 0xd760000du,
    0x00005907u, 0xd760000eu, 0x00005908u, 0xd760000fu, 0x00005909u, 0xbeae047eu, 0x7da40408u, 0x7da40609u,
    0x7da4080au, 0x7da40a0bu, 0x7da40c0cu, 0x7da40e0du, 0x7da4100eu, 0x7da4120fu, 0xf0000f08u, 0x00020a0eu,
    0x8aa87e28u, 0x8afe7e2eu, 0xbf89ffe1u, 0xbefe042au, 0xbf8c0000u, 0xe0702000u, 0x80010a00u, 0xbf810000u,
};

std::uint32_t TextureOf(std::uint32_t iteration, std::uint32_t key) {
    return key == Records - 1u - iteration ? Textures : (key + iteration) % Textures;
}

bool DecoratesNonUniform(std::span<const std::uint32_t> words) {
    for (std::size_t index = 5u; index < words.size();) {
        const auto count = words[index] >> 16u;
        if (count == 0u) return false;
        if ((words[index] & 0xffffu) == spv::OpDecorate && count >= 3u && index + 2u < words.size() && words[index + 2u] == spv::DecorationNonUniform) return true;
        index += count;
    }
    return false;
}

std::vector<std::uint32_t> splitPlan;

RecompileRequest Request(const AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint32_t wave, std::uint32_t lanes, std::span<const std::uint32_t> userData, const std::array<MemoryRegion, 1>& regions) {
    const ShaderComputeStageInfo compute{{lanes, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    RecompileRequest request{{ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0u, {}}, {wave, 0u, userData, compute, std::nullopt, std::nullopt, regions}, device.Target(), {0u, 0u, 0u, 128u}};
    request.context.splitState = splitPlan;
    return request;
}

std::array<std::uint32_t, 20> UserData(GuestData& data, std::uint32_t lanes, std::uint32_t records = Records) {
    const auto table = Buffer(data.table.data(), 32u, records);
    const auto output = Buffer(data.output.data(), 4u, lanes);
    const auto fixed = Image(0u);
    constexpr std::array<std::uint32_t, 4> sampler{0x00000092u, 0x00fff000u, 0u, 0u};
    std::array<std::uint32_t, 20> userData{};
    std::copy(table.begin(), table.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4u);
    std::copy(fixed.begin(), fixed.end(), userData.begin() + 8u);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16u);
    return userData;
}

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = std::tmpfile();
        Require(file != nullptr, "cannot open a temporary file for stderr");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        _dup2(_fileno(file), _fileno(stderr));
#else
        saved = dup(fileno(stderr));
        dup2(fileno(file), fileno(stderr));
#endif
    }

    std::string Finish() {
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::rewind(file);
        std::string text;
        char buffer[4096];
        for (std::size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) text.append(buffer, read);
        std::fclose(file);
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

struct Outcome {
    std::string log;
    std::string failure;

    std::string Text() const {
        return log + failure;
    }
};

Outcome Dispatch(AgcDriver::VulkanDevice& device, const std::vector<RecompileResult>& shaders) {
    Outcome outcome;
    StderrCapture capture;
    try {
        for (const auto& shader : shaders) {
            if (!splitPlan.empty()) device.SetSplitSlice(AgcDriver::VulkanDevice::SplitSlice{shader.splitStateLanes, 0u, 1u, SplitStateAbi::TotalSlots(0u)});
            device.Dispatch(shader, 1u, 1u, 1u);
            device.SetSplitSlice(std::nullopt);
            device.SubmitRecorded(false);
        }
        device.WaitIdle();
    } catch (const std::exception& error) {
        outcome.failure = error.what();
    }
    outcome.log = capture.Finish();
    return outcome;
}

bool Faulted(const Outcome& outcome) {
    return outcome.Text().find("image table:") != std::string::npos;
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint32_t wave, bool partial, const std::string& what, std::uint32_t records = Records, bool sampled = false, std::uint32_t added = 0u) {
    for (std::uint32_t texture = 0u; texture < Textures; ++texture) {
        for (std::uint32_t x = 0u; x < textures[texture].size(); ++x) textures[texture][x] = (sampled ? 0x40000000u : 0u) + 0x1000u * (texture + 1u) + x;
    }
    const auto lanes = wave == 64u ? 64u : std::min(32u, device.Target().subgroupSize);
    std::vector<RecompileResult> shaders;
    for (std::uint32_t iteration = 0u; iteration < guest.size(); ++iteration) {
        auto& data = guest[iteration];
        for (std::uint32_t key = 0u; key < Records; ++key) {
            const auto texture = TextureOf(iteration, key);
            data.table[key] = texture == Textures ? std::array<std::uint32_t, 8>{} : Image(texture);
        }
        data.output.fill(0xdeadbeefu);
        const auto userData = UserData(data, lanes, records);
        const std::array regions{MemoryRegion{reinterpret_cast<std::uintptr_t>(&data), std::as_bytes(std::span(&data, 1u))}};
        auto shader = Recompile(Request(device, code, wave, lanes, userData, regions));
        Require(DecoratesNonUniform(shader.spirv.Words()), what + ": the per-lane table slot is not decorated NonUniform");
        Require(shaders.empty() || shader.variantId == shaders.front().variantId, what + ": a new table changed the compiled artifact");
        shaders.push_back(std::move(shader));
    }
    const auto outcome = Dispatch(device, shaders);
    Require(outcome.failure.empty() && !Faulted(outcome), what + " failed:\n" + outcome.Text());
    for (std::uint32_t iteration = 0u; iteration < guest.size(); ++iteration) {
        for (std::uint32_t lane = 0u; lane < lanes; ++lane) {
            const auto key = lane % Records;
            const auto texture = TextureOf(iteration, key);
            const bool skipped = partial && lane % 8u == 7u;
            const auto expected = skipped ? 0u : (key >= records || texture == Textures ? 0u : textures[texture][sampled ? 0u : lane / 4u]) + added;
            const auto actual = guest[iteration].output[lane];
            Require(actual == expected, what + ": iteration " + std::to_string(iteration) + " lane " + std::to_string(lane) + " read " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
}

void RunChosen(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint32_t wave, const std::string& what, bool nullChoice = false) {
    for (std::uint32_t texture = 0u; texture < Textures; ++texture) {
        for (std::uint32_t x = 0u; x < textures[texture].size(); ++x) textures[texture][x] = 0x1000u * (texture + 1u) + x;
    }
    auto& data = guest[0];
    for (std::uint32_t key = 0u; key < Records; ++key) data.table[key] = Image(key % Textures);
    if (nullChoice) data.table[1] = {};
    data.output.fill(0xdeadbeefu);
    const auto lanes = wave == 64u ? 64u : std::min(32u, device.Target().subgroupSize);
    const auto userData = UserData(data, lanes);
    const std::array regions{MemoryRegion{reinterpret_cast<std::uintptr_t>(&data), std::as_bytes(std::span(&data, 1u))}};
    auto request = Request(device, code, wave, lanes, userData, regions);
    request.useCache = false;
    std::vector<RecompileResult> shaders;
    shaders.push_back(Recompile(request));
    const auto outcome = Dispatch(device, shaders);
    Require(outcome.failure.empty() && outcome.Text().find("BDA access failed") == std::string::npos, what + " failed:\n" + outcome.Text());
    for (std::uint32_t lane = 0u; lane < lanes; ++lane) {
        const auto expected = lane % 2u == 0u ? textures[0][lane / 4u] : nullChoice ? 0u : textures[1][lane / 4u];
        Require(data.output[lane] == expected, what + ": lane " + std::to_string(lane) + " read " + std::to_string(data.output[lane]) + ", expected " + std::to_string(expected));
    }
}

void RunSampled(AgcDriver::VulkanDevice& device) {
    alignas(256) static auto code = WholeWave32;
    const auto load = std::find(code.begin(), code.end(), 0xf0000f08u);
    Require(load != code.end() && load + 1 != code.end(), "the wave32 waterfall has no image_load");
    load[0] = 0xf0800f08u;
    load[1] = 0x00820a0eu;
    Run(device, code, 32u, false, "wave32 waterfall around an image_sample without a LOD", Records, true);
}

void RunChangedTexel(AgcDriver::VulkanDevice& device) {
    alignas(256) static std::array<std::uint32_t, WholeWave32.size() + 1u> code{};
    const auto after = std::find(WholeWave32.begin(), WholeWave32.end(), 0xf0000f08u) + 2;
    auto out = std::copy(WholeWave32.begin(), after, code.begin());
    *out++ = 0x4a141485u;
    std::copy(after, WholeWave32.end(), out);
    std::replace(code.begin(), code.end(), 0xbf85ffe0u, 0xbf85ffdfu);
    Run(device, code, 32u, false, "wave32 waterfall that adds to the texel in its own register", Records, false, 5u);
}

void RunMaskedTable(AgcDriver::VulkanDevice& device, bool invalid, bool unbounded = false, bool partial = false) {
    const std::string what = (partial ? invalid ? "partially skipped descriptor loads from a short-stride table" : "partially skipped descriptor loads from a valid table" : invalid ? "skipped descriptor loads from a nonempty swizzled table" : "skipped descriptor loads from a valid table") + std::string(unbounded ? " with an unbounded key" : "");
    auto& data = guest[0];
    for (std::uint32_t x = 0u; x < textures[0].size(); ++x) textures[0][x] = 0x1000u + x;
    for (auto& record : data.table) record = Image(0u);
    data.output.fill(7u);
    const auto lanes = std::min(32u, device.Target().subgroupSize);
    if (partial) for (std::uint32_t lane = 0u; lane < lanes; ++lane) data.output[lane] = lane % 2u == 0u ? 0u : 7u;
    auto userData = UserData(data, lanes);
    if (invalid && partial) userData[1] = (userData[1] & 0xc000ffffu) | (28u << 16u);
    else if (invalid) userData[1] |= 1u << 31u;
    alignas(256) auto code = MaskedTableWave32;
    if (unbounded) code[0] = 0x7e020300u;
    const std::array regions{MemoryRegion{reinterpret_cast<std::uintptr_t>(&data), std::as_bytes(std::span(&data, 1u))}};
    auto request = Request(device, code, 32u, lanes, userData, regions);
    request.useCache = false;
    std::vector<RecompileResult> shaders;
    shaders.push_back(Recompile(request));
    Require(DecoratesNonUniform(shaders.front().spirv.Words()), what + ": the per-lane table slot is not decorated NonUniform");
    const auto outcome = Dispatch(device, shaders);
    if (invalid && partial) {
        Require(Faulted(outcome) && outcome.Text().find("records smaller than the descriptor") != std::string::npos, what + " did not fault for the lanes that loaded the invalid descriptor:\n" + outcome.Text());
        return;
    }
    Require(outcome.failure.empty() && !Faulted(outcome), what + (partial ? " faulted for supported descriptor loads:\n" : " faulted although no descriptor load executed:\n") + outcome.Text());
    for (std::uint32_t lane = 0u; lane < lanes; ++lane) {
        const auto expected = partial && lane % 2u == 0u ? textures[0][lane / 4u] : 0u;
        Require(data.output[lane] == expected, what + ": lane " + std::to_string(lane) + " did not retain the descriptor selected by its load predicate");
    }
}

void RequireRefused(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::string& what) {
    auto& data = guest[0];
    const auto userData = UserData(data, 32u);
    const std::array regions{MemoryRegion{reinterpret_cast<std::uintptr_t>(&data), std::as_bytes(std::span(&data, 1u))}};
    auto request = Request(device, code, 32u, std::min(32u, device.Target().subgroupSize), userData, regions);
    request.useCache = false;
    bool refused = false;
    try {
        static_cast<void>(Recompile(request));
    } catch (const std::exception& error) {
        refused = std::string_view(error.what()).find("GetImageResource dword 0 is not a valid runtime value") != std::string_view::npos;
    }
    Require(refused, what + " was accepted");
}

void RunWithoutRecords(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, 4>& table, const std::string& what) {
    auto& data = guest[0];
    data.output.fill(0xdeadbeefu);
    const auto lanes = std::min(32u, device.Target().subgroupSize);
    auto userData = UserData(data, lanes);
    std::copy(table.begin(), table.end(), userData.begin());
    const std::array regions{MemoryRegion{reinterpret_cast<std::uintptr_t>(&data), std::as_bytes(std::span(&data, 1u))}};
    std::vector<RecompileResult> shaders;
    shaders.push_back(Recompile(Request(device, GuardedWave32, 32u, lanes, userData, regions)));
    const auto outcome = Dispatch(device, shaders);
    Require(outcome.failure.empty() && !Faulted(outcome), what + " failed:\n" + outcome.Text());
    for (std::uint32_t lane = 0u; lane < lanes; ++lane) {
        const auto actual = data.output[lane];
        Require(actual == 0xffffffffu, what + ": lane " + std::to_string(lane) + " read " + std::to_string(actual) + ", expected the value it holds outside the loop");
    }
}

void RequireFault(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 4>& table, std::string_view reason, const std::string& what) {
    auto& data = guest[0];
    data.output.fill(0xdeadbeefu);
    const auto lanes = std::min(32u, device.Target().subgroupSize);
    auto userData = UserData(data, lanes);
    std::copy(table.begin(), table.end(), userData.begin());
    const std::array regions{MemoryRegion{reinterpret_cast<std::uintptr_t>(&data), std::as_bytes(std::span(&data, 1u))}};
    auto request = Request(device, code, 32u, lanes, userData, regions);
    request.useCache = false;
    std::vector<RecompileResult> shaders;
    shaders.push_back(Recompile(request));
    Require(DecoratesNonUniform(shaders.front().spirv.Words()), what + ": the per-lane table slot is not decorated NonUniform");
    const auto outcome = Dispatch(device, shaders);
    Require(Faulted(outcome) && outcome.Text().find(reason) != std::string::npos, what + " was not refused:\n" + outcome.Text());
}

void RequireActiveInvalidKey(AgcDriver::VulkanDevice& device, std::uint32_t mode) {
    auto& data = guest[0];
    for (auto& record : data.table) record = Image(0u);
    alignas(256) auto code = WholeWave32;
    code[0] = 0x7e0202c1u;
    code[5] = 0xa0000201u;
    code[7] = 0xa0000601u;
    auto table = Buffer(data.table.data(), 32u, mode == 2u ? Records : static_cast<std::uint32_t>(sizeof(data.table)));
    table[3] = (table[3] & ~(3u << 28u)) | (mode << 28u);
    RequireFault(device, code, table, "table V# indexed per lane is swizzled", "an active UINT_MAX key with unsupported OOB_SELECT " + std::to_string(mode));
}

}

int main(int argc, char** argv) {
    try {
        const std::string_view argument = argc == 2 ? argv[1] : "";
        const bool maskedOnly = argument == "--masked-invalid-table-only";
        const bool sharedReads = argument == "--shared-reads";
        Require(argc == 1 || maskedOnly || sharedReads, "unknown waterfall test argument");
        if (sharedReads) splitPlan = SplitStateAbi::Encode({});
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->Target().subgroupSize < 32u) {
            std::printf("skipped, the host subgroup has %u lanes and LLVM cannot compile the wave32 emulation\n", device->Target().subgroupSize);
            return VulkanTestSkipped;
        }
        RunMaskedTable(*device, false);
        RunMaskedTable(*device, true);
        RunMaskedTable(*device, false, true);
        RunMaskedTable(*device, true, true);
        RunMaskedTable(*device, false, false, true);
        RunMaskedTable(*device, true, false, true);
        RequireActiveInvalidKey(*device, 2u);
        RequireActiveInvalidKey(*device, 3u);
        if (maskedOnly) {
            std::cout << "masked invalid table tests passed\n";
            return 0;
        }
        Run(*device, WholeWave32, 32u, false, "wave32 waterfall over the whole wave");
        Run(*device, WholeWave32, 32u, false, "wave32 waterfall over a table V# with fewer records than keys", Records - 1u);
        RunSampled(*device);
        RunChangedTexel(*device);
        Run(*device, PartialWave32, 32u, true, "wave32 waterfall under a partial EXEC");
        if (device->Target().subgroupSize >= 32u) Run(*device, PartialWave64, 64u, true, "wave64 waterfall under a partial EXEC");
        Run(*device, FirstLaneWave32, 32u, false, "wave32 waterfall picking lanes with v_readfirstlane");
        Run(*device, Compare64Wave32, 32u, false, "wave32 waterfall comparing the T# with v_cmpx_eq_u64");
        Run(*device, GuardedWave32, 32u, false, "wave32 waterfall behind a branch over the lanes inside the table");
        RunChosen(*device, ChosenFirstLaneWave32, 32u, "wave32 waterfall over one of two T#s that each lane picks");
        RunChosen(*device, ChosenFirstLaneWave32, 32u, "wave32 waterfall over a T# or a null T# that each lane picks", true);
        RunChosen(*device, ChosenReadLaneWave32, 32u, "wave32 waterfall with v_readlane over one of two T#s that each lane picks");
        RunChosen(*device, ChosenUnderExecWave32, 32u, "wave32 waterfall over one of two T#s written under EXEC");
        RunChosen(*device, ChosenReadLaneWave64, 64u, "wave64 waterfall over one of two T#s that each lane picks");
        RunWithoutRecords(*device, {0u, 0u, 0u, 0u}, "a waterfall no lane enters over a null table V#");
        RunWithoutRecords(*device, Buffer(guest[0].table.data(), 0u, 0u), "a waterfall no lane enters over a table V# with stride 0 and no records");
        auto unchecked = Buffer(guest[0].table.data(), 32u, 0u);
        unchecked[1] |= 1u << 31u;
        unchecked[3] |= (1u << 23u) | (2u << 28u);
        RunWithoutRecords(*device, unchecked, "a waterfall no lane enters over a swizzled ADD_TID table V# with OOB_SELECT 2 and no records");
        RequireRefused(*device, StaleWave32, "a waterfall over a table T# and a T# left in the VGPRs of lanes the load skipped");
        RequireRefused(*device, MaskedStaleWave32, "a waterfall over a table T# and a T# written under EXEC to the VGPRs of lanes the load skipped");
        RequireRefused(*device, SevenDwordsWave32, "a waterfall that compares seven of the eight T# dwords");
        RequireRefused(*device, OutsideWave32, "an image load after the waterfall restores EXEC");
        RequireRefused(*device, StoreWave32, "an image store in a waterfall");
        auto swizzled = Buffer(guest[0].table.data(), 32u, Records);
        swizzled[1] |= 1u << 31u;
        RequireFault(*device, WholeWave32, swizzled, "table V# indexed per lane is swizzled", "a waterfall over a swizzled table V# with records");
        RequireFault(*device, WholeWave32, Buffer(guest[0].table.data(), 28u, Records), "records smaller than the descriptor", "a waterfall over a table V# whose records are smaller than a T#");
        std::cout << "waterfall image tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
