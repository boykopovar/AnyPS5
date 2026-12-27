#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 16;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr std::array<std::uint32_t, 28> Code{
    0x34020084, 0x34060086, 0xe0381000, 0x80000401, 0xbf8c3f70, 0x7e142104, 0x7e180905, 0x7e1c2d05,
    0xd5648010, 0x02020d06, 0xd5650112, 0x3a020d06, 0xd5640014, 0x0201ff06, 0x40080000, 0xd5980016,
    0x22010106, 0xd54c0018, 0x13e1e506, 0xe0781000, 0x80010a03, 0xe0781010, 0x80010e03, 0xe0781020,
    0x80011203, 0xe0781030, 0x80011603, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 46> IntegerModifierCode{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xd583000au, 0x00000106u, 0xd583000bu,
    0x08000106u, 0xd583000cu, 0x10000106u, 0xd583000du, 0x18000106u, 0xd583800eu, 0x00000106u, 0xd583800fu,
    0x08000106u, 0xd5838010u, 0x10000106u, 0xd5838011u, 0x18000106u, 0xd5950012u, 0x00000106u, 0xd5950013u,
    0x08000106u, 0xd5950014u, 0x10000106u, 0xd5950015u, 0x18000106u, 0xd5958016u, 0x00000106u, 0xd5958017u,
    0x08000106u, 0xd5958018u, 0x10000106u, 0xd5958019u, 0x18000106u, 0xe0781000u, 0x80010a03u, 0xe0781010u,
    0x80010e03u, 0xe0781020u, 0x80011203u, 0xe0781030u, 0x80011603u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 7> ScalarInv2PiCode{
    0x34060086u, 0xbe8a04f8u, 0x7e14020au, 0x7e16020bu, 0xe0741000u, 0x80010a03u, 0xbf810000u,
};

constexpr std::uint32_t Rows[32][4] = {
    {0x7f800001u, 0x00000001u, 0x00000000u, 0x00000000u},
    {0x8e317041u, 0x00000000u, 0x00000000u, 0x7ff00000u},
    {0x7f7fffffu, 0xa7abe1c2u, 0x00100000u, 0xc1e00000u},
    {0xff800000u, 0x7e9508cbu, 0x00000000u, 0xfff00000u},
    {0x7f800000u, 0xffffffffu, 0xf0000000u, 0x47efffffu},
    {0xffffffffu, 0x00000001u, 0x00000000u, 0x80000000u},
    {0x80000000u, 0x7fffffffu, 0x00000000u, 0xbff00000u},
    {0x00000000u, 0x00000000u, 0x00000001u, 0x43300000u},
    {0x6513270eu, 0x00000000u, 0x00000000u, 0x80000000u},
    {0x128b2f33u, 0x7fffffffu, 0x00000000u, 0x3ff00000u},
    {0x0ed90475u, 0x7fffffffu, 0x00000000u, 0x3fe00000u},
    {0x36f675ccu, 0x00000000u, 0x00000000u, 0xbfe00000u},
    {0x3d9c1724u, 0x7fffffffu, 0x00000000u, 0x40040000u},
    {0x6cad4a26u, 0x7fffffffu, 0x00000000u, 0xc0040000u},
    {0x7f7fffffu, 0x00000000u, 0xffffffffu, 0x7fefffffu},
    {0xf9ebdaccu, 0x00000000u, 0xffffffffu, 0xffefffffu},
    {0x8e81973eu, 0x00000001u, 0x00000000u, 0x7ff00000u},
    {0x7fc00000u, 0x00000001u, 0x00000000u, 0xfff00000u},
    {0x5f557203u, 0x7fffffffu, 0x00000000u, 0x41e00000u},
    {0x0f4205b4u, 0x00000001u, 0x00100000u, 0xc1e00000u},
    {0x7f150524u, 0x7fffffffu, 0xffc00000u, 0x41dfffffu},
    {0x7731af10u, 0x80000000u, 0x00000000u, 0x41f00000u},
    {0x5c90a958u, 0x00000001u, 0xffffffffu, 0xbfefffffu},
    {0x7f800000u, 0x00000001u, 0xffffffffu, 0x3fefffffu},
    {0x14f4733fu, 0xffffffffu, 0x00000001u, 0x43300000u},
    {0x86734721u, 0xffffffffu, 0x00000000u, 0x43400000u},
    {0x9be4bcfcu, 0x00000000u, 0xe0000000u, 0x47efffffu},
    {0x1e398f10u, 0x80000000u, 0xefffffffu, 0x47efffffu},
    {0x26e87555u, 0x80000000u, 0x00000000u, 0x36a00000u},
    {0x6bf46c69u, 0x0a097c97u, 0x00000000u, 0x36900000u},
    {0x80000000u, 0x7fffffffu, 0xffffffffu, 0x369fffffu},
    {0x92b1d3f2u, 0xffffffffu, 0xffffffffu, 0x380fffffu}
};
constexpr std::uint32_t Expected[32][16] = {
    {0x20000000u, 0x7ff80000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x80000000u, 0x00000000u, 0x40080000u, 0x00000000u, 0x80000000u, 0x6dc9c882u, 0x3fc45f30u},
    {0x20000000u, 0xb9c62e08u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0xfff00000u, 0x00000000u, 0x7ff00000u, 0x00000000u, 0xfff00000u, 0x00000000u, 0x7ff00000u},
    {0xe0000000u, 0x47efffffu, 0x8f800000u, 0xc1d61507u, 0x38400000u, 0x41e4f57cu, 0x00000000u, 0x00000000u, 0x00200000u, 0x43d00000u, 0xff600000u, 0xc1dfffffu, 0x00200000u, 0x41e00000u, 0x000ae834u, 0xc1e00000u},
    {0x00000000u, 0xfff00000u, 0x32c00000u, 0x41dfa542u, 0x32c00000u, 0x41dfa542u, 0x00000000u, 0x00000000u, 0x00000000u, 0x7ff00000u, 0x00000000u, 0xfff00000u, 0x00000000u, 0x7ff00000u, 0x00000000u, 0xfff00000u},
    {0x00000000u, 0x7ff00000u, 0x00000000u, 0xbff00000u, 0xffe00000u, 0x41efffffu, 0x00000000u, 0x3ff00000u, 0xe0000008u, 0xcfefffffu, 0xf0000000u, 0x47efffffu, 0xf0000000u, 0xc7efffffu, 0xf0000000u, 0x47efffffu},
    {0xe0000000u, 0xffffffffu, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x40080000u, 0x00000000u, 0x00000000u, 0x6dc9c882u, 0x3fc45f30u},
    {0x00000000u, 0x80000000u, 0xffc00000u, 0x41dfffffu, 0xffc00000u, 0x41dfffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x40000000u, 0x00000000u, 0x3ff00000u, 0xe48d8de0u, 0xbfeae833u},
    {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x3ff00000u, 0x00000002u, 0xc6700000u, 0x00000004u, 0x43300000u, 0x00000001u, 0xc3300000u, 0x00000001u, 0x43300000u},
    {0xc0000000u, 0x44a264e1u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x40080000u, 0x00000000u, 0x00000000u, 0x6dc9c882u, 0x3fc45f30u},
    {0x60000000u, 0x3a5165e6u, 0xffc00000u, 0x41dfffffu, 0xffc00000u, 0x41dfffffu, 0x00000000u, 0x3ff00000u, 0x00000000u, 0xbff00000u, 0x00000000u, 0x40100000u, 0x00000000u, 0xbff00000u, 0x0db93910u, 0x3ff28be6u},
    {0xa0000000u, 0x39db208eu, 0xffc00000u, 0x41dfffffu, 0xffc00000u, 0x41dfffffu, 0x00000000u, 0x3ff00000u, 0x00000000u, 0xbfd00000u, 0x00000000u, 0x400c0000u, 0x00000000u, 0x80000000u, 0x1b727220u, 0x3fe517ccu},
    {0x80000000u, 0x3edeceb9u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x3fd00000u, 0x00000000u, 0x40040000u, 0x00000000u, 0x3ff00000u, 0xc91b1bbfu, 0xbfd5d067u},
    {0x80000000u, 0x3fb382e4u, 0xffc00000u, 0x41dfffffu, 0xffc00000u, 0x41dfffffu, 0x00000000u, 0x3ff00000u, 0x00000000u, 0xc0190000u, 0x00000000u, 0x40160000u, 0x00000000u, 0xc0000000u, 0x06dc9c88u, 0x400545f3u},
    {0xc0000000u, 0x4595a944u, 0xffc00000u, 0x41dfffffu, 0xffc00000u, 0x41dfffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x40190000u, 0x00000000u, 0x3fe00000u, 0x00000000u, 0x40080000u, 0xf9236378u, 0xc002ba0cu},
    {0xe0000000u, 0x47efffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0xfff00000u, 0xffffffffu, 0x7fefffffu, 0xffffffffu, 0xffefffffu, 0xffffffffu, 0x7fefffffu},
    {0x80000000u, 0xc73d7b59u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x7ff00000u, 0xffffffffu, 0xffefffffu, 0xffffffffu, 0x7fefffffu, 0xffffffffu, 0xffefffffu},
    {0xc0000000u, 0xb9d032e7u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0xfff00000u, 0x00000000u, 0x7ff00000u, 0x00000000u, 0xfff00000u, 0x00000000u, 0x7ff00000u},
    {0x00000000u, 0x7ff80000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x7ff00000u, 0x00000000u, 0xfff00000u, 0x00000000u, 0x7ff00000u, 0x00000000u, 0xfff00000u},
    {0x60000000u, 0x43eaae40u, 0xffc00000u, 0x41dfffffu, 0xffc00000u, 0x41dfffffu, 0x00000000u, 0x3ff00000u, 0x00000000u, 0xc3d00000u, 0x00600000u, 0x41e00000u, 0x00000000u, 0xc1e00000u, 0x000517ccu, 0x41e00000u},
    {0x80000000u, 0x39e840b6u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x00000000u, 0x00200000u, 0x43d00000u, 0xff600000u, 0xc1dfffffu, 0x00200000u, 0x41e00000u, 0x000ae834u, 0xc1e00000u},
    {0x80000000u, 0x47e2a0a4u, 0xffc00000u, 0x41dfffffu, 0xffc00000u, 0x41dfffffu, 0x00000000u, 0x3ff00000u, 0xff800000u, 0xc3cfffffu, 0x00400000u, 0x41e00000u, 0xffc00000u, 0xc1dfffffu, 0xffca2f98u, 0x41dfffffu},
    {0x00000000u, 0x46e635e2u, 0x00000000u, 0xc1e00000u, 0x00000000u, 0x41e00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0xc3f00000u, 0x00300000u, 0x41f00000u, 0x00000000u, 0xc1f00000u, 0x00028be6u, 0x41f00000u},
    {0x00000000u, 0x4392152bu, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x00000000u, 0xfffffffeu, 0x3fefffffu, 0x00000000u, 0x40000000u, 0x00000000u, 0x3ff00000u, 0xe48d8ddeu, 0xbfeae833u},
    {0x00000000u, 0x7ff00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x3ff00000u, 0x00000000u, 0x3ff00000u, 0xfffffffeu, 0xbfefffffu, 0x00000000u, 0x40100000u, 0x00000000u, 0x80000000u, 0x0db93910u, 0x3ff28be6u},
    {0xe0000000u, 0x3a9e8e67u, 0x00000000u, 0xbff00000u, 0xffe00000u, 0x41efffffu, 0x00000000u, 0x3ff00000u, 0x00000002u, 0xc6700000u, 0x00000004u, 0x43300000u, 0x00000001u, 0xc3300000u, 0x00000001u, 0x43300000u},
    {0x20000000u, 0xb8ce68e4u, 0x00000000u, 0xbff00000u, 0xffe00000u, 0x41efffffu, 0x00000000u, 0x3ff00000u, 0x00000000u, 0xc6900000u, 0x00000002u, 0x43400000u, 0x00000000u, 0xc3400000u, 0x00000000u, 0x43400000u},
    {0x80000000u, 0xbb7c979fu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x3ff00000u, 0xc0000020u, 0xcfefffffu, 0xe0000000u, 0x47efffffu, 0xe0000000u, 0xc7efffffu, 0xe0000000u, 0x47efffffu},
    {0x00000000u, 0x3bc731e2u, 0x00000000u, 0xc1e00000u, 0x00000000u, 0x41e00000u, 0x00000000u, 0x3ff00000u, 0xe0000006u, 0xcfefffffu, 0xefffffffu, 0x47efffffu, 0xefffffffu, 0xc7efffffu, 0xefffffffu, 0x47efffffu},
    {0xa0000000u, 0x3cdd0eaau, 0x00000000u, 0xc1e00000u, 0x00000000u, 0x41e00000u, 0x00000000u, 0x36b00000u, 0x00000000u, 0xad500000u, 0x00000000u, 0x40080000u, 0x00000000u, 0x80000000u, 0x6dc9c882u, 0x3fc45f30u},
    {0x20000000u, 0x457e8d8du, 0x2e000000u, 0x41a412f9u, 0x2e000000u, 0x41a412f9u, 0x00000000u, 0x36a00000u, 0x00000000u, 0xad300000u, 0x00000000u, 0x40080000u, 0x00000000u, 0x80000000u, 0x6dc9c882u, 0x3fc45f30u},
    {0x00000000u, 0x80000000u, 0xffc00000u, 0x41dfffffu, 0xffc00000u, 0x41dfffffu, 0xffffffffu, 0x36afffffu, 0xfffffffeu, 0xad4fffffu, 0x00000000u, 0x40080000u, 0x00000000u, 0x80000000u, 0x6dc9c882u, 0x3fc45f30u},
    {0x40000000u, 0xba563a7eu, 0x00000000u, 0xbff00000u, 0xffe00000u, 0x41efffffu, 0xffffffffu, 0x381fffffu, 0xfffffffeu, 0xb02fffffu, 0x00000000u, 0x40080000u, 0x00000000u, 0x80000000u, 0x6dc9c882u, 0x3fc45f30u}
};
constexpr const char* Names[16] = {"cvt f64 f32 lo", "cvt f64 f32 hi", "cvt f64 i32 lo", "cvt f64 i32 hi", "cvt f64 u32 lo", "cvt f64 u32 hi", "add clamp lo", "add clamp hi", "mul abs neg omod lo", "mul abs neg omod hi", "literal lo", "literal hi", "ceil neg lo", "ceil neg hi", "fma inv2pi omod lo", "fma inv2pi omod hi"};

void Fill(std::uint32_t tid, std::uint32_t* words) {
    std::copy(std::begin(Rows[tid]), std::end(Rows[tid]), words);
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

void Expect(std::uint32_t tid, std::uint32_t actual, std::uint32_t expected, const std::string& name) {
    Require(actual == expected, std::string("f64 conversions: lane ") + std::to_string(tid) + " " + name + " is " + Hex(actual) + ", expected " + Hex(expected));
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, ShaderRecompiler::ShaderFloatMode mode) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) Fill(tid, &Input[tid * Inputs]);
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
    request.context.floatMode = mode;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Check() {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t* in = &Input[tid * Inputs];
        const std::uint32_t* out = &Output[tid * Results];
        for (std::uint32_t i = 0; i < 16; ++i) Expect(tid, out[i], Expected[tid][i], Names[i]);
    }
}

void CheckIntegerModifiers() {
    for (std::uint32_t output = 0; output < Results; ++output) {
        const auto inst = ShaderRecompiler::DecodeRdnaInstruction(0u, IntegerModifierCode, 5u + 2u * output);
        Require(inst.destination.clamp == ((output & 4u) != 0u), "f64-to-integer conversion lost its inexact control bit");
        Require(inst.destination.omod == 0u, "f64-to-integer conversion retained output scaling");
    }
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto bits = (static_cast<std::uint64_t>(Rows[tid][3]) << 32u) | Rows[tid][2];
        const double input = std::bit_cast<double>(bits);
        const double value = std::isnan(input) ? 0.0 : input;
        const auto signedResult = static_cast<std::uint32_t>(static_cast<std::int32_t>(std::clamp(value, -2147483648.0, 2147483647.0)));
        const auto unsignedResult = static_cast<std::uint32_t>(std::clamp(value, 0.0, 4294967295.0));
        for (std::uint32_t form = 0; form < 8; ++form) {
            const std::string modifiers = " omod=" + std::to_string(form & 3u) + " clamp=" + std::to_string(form >> 2u);
            Expect(tid, Output[tid * Results + form], signedResult, "v_cvt_i32_f64" + modifiers);
            Expect(tid, Output[tid * Results + 8u + form], unsignedResult, "v_cvt_u32_f64" + modifiers);
        }
    }
}

void CheckScalarInv2Pi() {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        Expect(tid, Output[tid * Results], 0x6dc9c882u, "s_mov_b64 inv2pi lo");
        Expect(tid, Output[tid * Results + 1u], 0x3fc45f30u, "s_mov_b64 inv2pi hi");
    }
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
        Run(*device, Code, {0xf0u, true, true, false});
        Check();
        Run(*device, ScalarInv2PiCode, {0xf0u, true, true, false});
        CheckScalarInv2Pi();
        for (const bool ieee : {false, true}) {
            Run(*device, IntegerModifierCode, {0xc0u, true, ieee, false});
            CheckIntegerModifiers();
        }
        std::puts("f64 conversions tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
