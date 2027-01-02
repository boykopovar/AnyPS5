#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uintptr_t GcnAddressLimit = std::uintptr_t{1} << 44u;
constexpr std::uint32_t AnyNan = 0xffffffffu;
constexpr std::uint64_t AnyNan64 = 0xffffffffffffffffu;

enum class Form { Vop1, Vop2, Vop3 };

struct Case {
    Form form;
    std::uint32_t op;
    std::uint32_t a;
    std::uint32_t b;
    std::uint32_t expected;
    std::uint32_t negate;
    std::uint32_t absolute;
    std::uint32_t omod;
    std::uint32_t clamp;
    std::uint32_t previous = 0u;
};

struct DoubleCase {
    std::uint32_t op;
    std::uint64_t source;
    std::uint64_t expected;
    std::uint32_t negate = 0u;
    std::uint32_t absolute = 0u;
    std::uint32_t omod = 0u;
    std::uint32_t clamp = 0u;
};

constexpr std::array<Case, 196> Cases{{
    {Form::Vop2, 0x00du, 0x3f800000u, 0x40000000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x3f800000u, 0x40000000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x40000000u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x40000000u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x40400000u, 0x40400000u, 0x40400000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x40400000u, 0x40400000u, 0x40400000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x7fc00001u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x7fc00001u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x3f800000u, 0x7fc00001u, 0x7fc00001u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x3f800000u, 0x7fc00001u, 0x7fc00001u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x7f800001u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x7f800001u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x00000000u, 0x80000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x00000000u, 0x80000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x80000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x80000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0xff800000u, 0x3f800000u, 0xff800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0xff800000u, 0x3f800000u, 0xff800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x3f800000u, 0x7f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x3f800000u, 0x7f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x7f800000u, 0xff800000u, 0xff800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x7f800000u, 0xff800000u, 0xff800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x00000001u, 0x80000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x00000001u, 0x80000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x80000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x80000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00du, 0x80000001u, 0x3f800000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x80000001u, 0x3f800000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x3f800000u, 0x40000000u, 0x40000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x3f800000u, 0x40000000u, 0x40000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x40000000u, 0x3f800000u, 0x40000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x40000000u, 0x3f800000u, 0x40000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x40400000u, 0x40400000u, 0x40400000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x40400000u, 0x40400000u, 0x40400000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x7fc00001u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x7fc00001u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x3f800000u, 0x7fc00001u, 0x7fc00001u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x3f800000u, 0x7fc00001u, 0x7fc00001u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x7f800001u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x7f800001u, 0x3f800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x00000000u, 0x80000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x00000000u, 0x80000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x80000000u, 0x00000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x80000000u, 0x00000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x7f800000u, 0x3f800000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x7f800000u, 0x3f800000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x3f800000u, 0xff800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x3f800000u, 0xff800000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x7f800000u, 0xff800000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x7f800000u, 0xff800000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x00000001u, 0x80000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x00000001u, 0x80000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x80000001u, 0x00000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x80000001u, 0x00000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop2, 0x00eu, 0x80000001u, 0xbf800000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x80000001u, 0xbf800000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x028u, 0x00000000u, 0x00000000u, 0x7f7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0x00000000u, 0x00000000u, 0x7f7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x028u, 0x80000000u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0x80000000u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x028u, 0x00000001u, 0x00000000u, 0x7f7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0x00000001u, 0x00000000u, 0x7f7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x028u, 0x80000001u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0x80000001u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x028u, 0x7f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0x7f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x028u, 0xff800000u, 0x00000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0xff800000u, 0x00000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x028u, 0x40000000u, 0x00000000u, 0x3f000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0x40000000u, 0x00000000u, 0x3f000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x028u, 0xc0800000u, 0x00000000u, 0xbe800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0xc0800000u, 0x00000000u, 0xbe800000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x028u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x029u, 0x00000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a9u, 0x00000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x029u, 0x80000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a9u, 0x80000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x029u, 0x00000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a9u, 0x00000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x029u, 0x80000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a9u, 0x80000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x029u, 0x7f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a9u, 0x7f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x029u, 0xff800000u, 0x00000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a9u, 0xff800000u, 0x00000000u, 0x80000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x029u, 0x40000000u, 0x00000000u, 0x3f000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a9u, 0x40000000u, 0x00000000u, 0x3f000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x029u, 0xc0800000u, 0x00000000u, 0xbe800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a9u, 0xc0800000u, 0x00000000u, 0xbe800000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x029u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a9u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0x00000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0x00000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0x80000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0x80000000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0x00000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0x00000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0x80000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0x80000001u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0x7f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0x7f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0x40800000u, 0x00000000u, 0x3f000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0x40800000u, 0x00000000u, 0x3f000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0x3e800000u, 0x00000000u, 0x40000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0x3e800000u, 0x00000000u, 0x40000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0xbf800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0xbf800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0xff800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0xff800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x02du, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0x00000000u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0x00000000u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0x80000000u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0x80000000u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0x00000001u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0x00000001u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0x80000001u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0x80000001u, 0x00000000u, 0xff7fffffu, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0xff800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0xff800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0xbf800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0xbf800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0x3f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0x3f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0x41000000u, 0x00000000u, 0x40400000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0x41000000u, 0x00000000u, 0x40400000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x026u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0x40000000u, 0x3f800000u, 0xc0000000u, 1u, 0u, 0u, 0u},
    {Form::Vop3, 0x10du, 0xc0400000u, 0xc0a00000u, 0xc0400000u, 0u, 2u, 0u, 0u},
    {Form::Vop3, 0x10eu, 0x3f800000u, 0x40000000u, 0x40800000u, 0u, 0u, 1u, 0u},
    {Form::Vop3, 0x10eu, 0x40400000u, 0x40000000u, 0x3f800000u, 0u, 0u, 0u, 1u},
    {Form::Vop3, 0x1a8u, 0x00000000u, 0x00000000u, 0xff7fffffu, 1u, 0u, 0u, 0u},
    {Form::Vop3, 0x1a8u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u, 0u, 0u, 1u},
    {Form::Vop3, 0x1a9u, 0x40000000u, 0x00000000u, 0x3f800000u, 0u, 0u, 1u, 0u},
    {Form::Vop3, 0x1a9u, 0x7f800000u, 0x00000000u, 0x80000000u, 1u, 0u, 0u, 0u},
    {Form::Vop3, 0x1adu, 0xc0800000u, 0x00000000u, 0x3f000000u, 0u, 1u, 0u, 0u},
    {Form::Vop3, 0x1a6u, 0xbf800000u, 0x00000000u, 0x00000000u, 1u, 0u, 0u, 0u},
    {Form::Vop1, 0x045u, 0x3f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0x3f800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x045u, 0x41000000u, 0x00000000u, 0x40400000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0x41000000u, 0x00000000u, 0x40400000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x045u, 0x3e800000u, 0x00000000u, 0xc0000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0x3e800000u, 0x00000000u, 0xc0000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x045u, 0x00000000u, 0x00000000u, 0xff800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0x00000000u, 0x00000000u, 0xff800000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x045u, 0x80000000u, 0x00000000u, 0xff800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0x80000000u, 0x00000000u, 0xff800000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x045u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x045u, 0xbf800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0xbf800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x045u, 0xff800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0xff800000u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x045u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x046u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c6u, 0x00000000u, 0x00000000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x046u, 0x80000000u, 0x00000000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c6u, 0x80000000u, 0x00000000u, 0x3f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x046u, 0x40400000u, 0x00000000u, 0x41000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c6u, 0x40400000u, 0x00000000u, 0x41000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x046u, 0xbf800000u, 0x00000000u, 0x3f000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c6u, 0xbf800000u, 0x00000000u, 0x3f000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x046u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c6u, 0x7f800000u, 0x00000000u, 0x7f800000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x046u, 0xff800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c6u, 0xff800000u, 0x00000000u, 0x00000000u, 0u, 0u, 0u, 0u},
    {Form::Vop1, 0x046u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c6u, 0x7fc00001u, 0x00000000u, AnyNan, 0u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0xc1000000u, 0x00000000u, 0x40400000u, 1u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c5u, 0xc1000000u, 0x00000000u, 0x40c00000u, 0u, 1u, 1u, 0u},
    {Form::Vop3, 0x1c6u, 0x40400000u, 0x00000000u, 0x3e000000u, 1u, 0u, 0u, 0u},
    {Form::Vop3, 0x1c6u, 0x40400000u, 0x00000000u, 0x3f800000u, 0u, 0u, 0u, 1u},
    {Form::Vop2, 0x02cu, 0x40400000u, 0x00000000u, 0xaabbcc03u, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop3, 0x12cu, 0x40400000u, 0x00000000u, 0xaabbcc03u, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop2, 0x02cu, 0x437f0000u, 0x00000001u, 0xaabbffddu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop3, 0x12cu, 0x437f0000u, 0x00000001u, 0xaabbffddu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop2, 0x02cu, 0x43960000u, 0x00000002u, 0xaaffccddu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop3, 0x12cu, 0x43960000u, 0x00000002u, 0xaaffccddu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop2, 0x02cu, 0xc0a00000u, 0x00000003u, 0x00bbccddu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop3, 0x12cu, 0xc0a00000u, 0x00000003u, 0x00bbccddu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop2, 0x02cu, 0x7f800000u, 0x00000000u, 0xaabbccffu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop3, 0x12cu, 0x7f800000u, 0x00000000u, 0xaabbccffu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop2, 0x02cu, 0xff800000u, 0x00000001u, 0xaabb00ddu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop3, 0x12cu, 0xff800000u, 0x00000001u, 0xaabb00ddu, 0u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop3, 0x12cu, 0xc0e00000u, 0x00000002u, 0xaa07ccddu, 1u, 0u, 0u, 0u, 0xaabbccddu},
    {Form::Vop3, 0x12cu, 0xc0e00000u, 0x00000003u, 0x07bbccddu, 0u, 1u, 0u, 0u, 0xaabbccddu},
}};

constexpr std::array<DoubleCase, 43> DoubleCases{{
    {0x030u, 0x0000000000000000u, 0x7fefffffffffffffu},
    {0x1b0u, 0x0000000000000000u, 0x7fefffffffffffffu},
    {0x030u, 0x8000000000000000u, 0xffefffffffffffffu},
    {0x1b0u, 0x8000000000000000u, 0xffefffffffffffffu},
    {0x030u, 0x0000000000000001u, 0x7fefffffffffffffu},
    {0x1b0u, 0x0000000000000001u, 0x7fefffffffffffffu},
    {0x030u, 0x8000000000000001u, 0xffefffffffffffffu},
    {0x1b0u, 0x8000000000000001u, 0xffefffffffffffffu},
    {0x030u, 0x7ff0000000000000u, 0x0000000000000000u},
    {0x1b0u, 0x7ff0000000000000u, 0x0000000000000000u},
    {0x030u, 0xfff0000000000000u, 0x8000000000000000u},
    {0x1b0u, 0xfff0000000000000u, 0x8000000000000000u},
    {0x030u, 0x4000000000000000u, 0x3fe0000000000000u},
    {0x1b0u, 0x4000000000000000u, 0x3fe0000000000000u},
    {0x030u, 0xc010000000000000u, 0xbfd0000000000000u},
    {0x1b0u, 0xc010000000000000u, 0xbfd0000000000000u},
    {0x030u, 0x0010000000000000u, 0x7fd0000000000000u},
    {0x1b0u, 0x0010000000000000u, 0x7fd0000000000000u},
    {0x030u, 0x7ff8000000000001u, AnyNan64},
    {0x1b0u, 0x7ff8000000000001u, AnyNan64},
    {0x032u, 0x0000000000000000u, 0x7fefffffffffffffu},
    {0x1b2u, 0x0000000000000000u, 0x7fefffffffffffffu},
    {0x032u, 0x8000000000000000u, 0xffefffffffffffffu},
    {0x1b2u, 0x8000000000000000u, 0xffefffffffffffffu},
    {0x032u, 0x7ff0000000000000u, 0x0000000000000000u},
    {0x1b2u, 0x7ff0000000000000u, 0x0000000000000000u},
    {0x032u, 0xfff0000000000000u, AnyNan64},
    {0x1b2u, 0xfff0000000000000u, AnyNan64},
    {0x032u, 0xbff0000000000000u, AnyNan64},
    {0x1b2u, 0xbff0000000000000u, AnyNan64},
    {0x032u, 0x4010000000000000u, 0x3fe0000000000000u},
    {0x1b2u, 0x4010000000000000u, 0x3fe0000000000000u},
    {0x032u, 0x3fd0000000000000u, 0x4000000000000000u},
    {0x1b2u, 0x3fd0000000000000u, 0x4000000000000000u},
    {0x032u, 0x0010000000000000u, 0x5fe0000000000000u},
    {0x1b2u, 0x0010000000000000u, 0x5fe0000000000000u},
    {0x032u, 0x7ff8000000000001u, AnyNan64},
    {0x1b2u, 0x7ff8000000000001u, AnyNan64},
    {0x1b0u, 0x0000000000000000u, 0xffefffffffffffffu, 1u, 0u, 0u, 0u},
    {0x1b0u, 0x0000000000000000u, 0x3ff0000000000000u, 0u, 0u, 0u, 1u},
    {0x1b0u, 0xc010000000000000u, 0x3fd0000000000000u, 0u, 1u, 0u, 0u},
    {0x1b2u, 0xc010000000000000u, 0x3fe0000000000000u, 1u, 0u, 0u, 0u},
    {0x1b2u, 0x8000000000000000u, 0x7fefffffffffffffu, 0u, 1u, 0u, 0u},
}};

alignas(256) std::array<std::uint32_t, Cases.size() * 10u + DoubleCases.size() * 10u + 1u> Code{};

void Append(const Case& test, std::size_t& cursor) {
    if (test.form == Form::Vop1) {
        Code[cursor++] = 0x7e000000u | (2u << 17u) | (test.op << 9u) | 256u;
    } else if (test.form == Form::Vop2) {
        Code[cursor++] = (test.op << 25u) | (2u << 17u) | (1u << 9u) | 256u;
    } else {
        Code[cursor++] = (0x34u << 26u) | (test.op << 17u) | (test.clamp << 11u) | (test.absolute << 8u) | 2u;
        Code[cursor++] = 256u | (test.op < 0x180u ? 257u << 9u : 0u) | (test.omod << 27u) | (test.negate << 29u);
    }
}

std::size_t BuildProgram(std::size_t doubleCases) {
    std::size_t cursor = 0;
    for (std::size_t index = 0; index < Cases.size(); ++index) {
        Code[cursor++] = 0x7e0002ffu;
        Code[cursor++] = Cases[index].a;
        Code[cursor++] = 0x7e0202ffu;
        Code[cursor++] = Cases[index].b;
        Code[cursor++] = 0x7e0402ffu;
        Code[cursor++] = Cases[index].previous;
        Append(Cases[index], cursor);
        Code[cursor++] = 0xe0700000u | static_cast<std::uint32_t>(index * 4u);
        Code[cursor++] = 0x80000000u | (2u << 8u);
    }
    for (std::size_t index = 0; index < doubleCases; ++index) {
        const auto& test = DoubleCases[index];
        Code[cursor++] = 0x7e0002ffu;
        Code[cursor++] = static_cast<std::uint32_t>(test.source);
        Code[cursor++] = 0x7e0202ffu;
        Code[cursor++] = static_cast<std::uint32_t>(test.source >> 32u);
        Append({test.op < 0x180u ? Form::Vop1 : Form::Vop3, test.op, 0u, 0u, 0u, test.negate, test.absolute, test.omod, test.clamp}, cursor);
        const auto offset = static_cast<std::uint32_t>((Cases.size() + index * 2u) * 4u);
        for (const std::uint32_t word : {0u, 1u}) {
            Code[cursor++] = 0xe0700000u | (offset + word * 4u);
            Code[cursor++] = 0x80000000u | ((2u + word) << 8u);
        }
    }
    Code[cursor++] = 0xbf810000u;
    return cursor;
}

class LowBlock {
public:
    LowBlock() : block(static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, BlockBytes))) {
        Require(block != nullptr, "GCN legacy float: cannot allocate the buffer block in the guest arena");
        GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, 0x04u, BlockBytes);
    }

    ~LowBlock() {
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
    }

    LowBlock(const LowBlock&) = delete;
    LowBlock& operator=(const LowBlock&) = delete;

    std::uint32_t* Data() const { return block; }
    bool Addressable() const { return reinterpret_cast<std::uintptr_t>(block) + BlockBytes <= GcnAddressLimit; }

private:
    std::uint32_t* block = nullptr;
};

bool IsNan(std::uint32_t bits) {
    return (bits & 0x7fffffffu) > 0x7f800000u;
}

bool IsNan64(std::uint32_t low, std::uint32_t high) {
    const auto magnitude = high & 0x7fffffffu;
    return magnitude > 0x7ff00000u || (magnitude == 0x7ff00000u && low != 0u);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        ShaderRecompiler::SetGcnGuestShaders(true);
        const LowBlock block;
        if (!block.Addressable()) {
            std::puts("skipped, the guest arena block lies above the 44-bit GCN V# address range");
            return VulkanTestSkipped;
        }
        const std::size_t doubleCases = TargetHasCapability(device->Target(), spv::CapabilityFloat64) ? DoubleCases.size() : 0u;
        if (doubleCases == 0u) std::puts("the f64 cases do not run, the device has no shaderFloat64");
        const std::span<const std::uint32_t> code(Code.data(), BuildProgram(doubleCases));
        const auto words = static_cast<std::uint32_t>(Cases.size() + doubleCases * 2u);
        std::fill_n(block.Data(), words, 0xdeadbeefu);
        const auto address = reinterpret_cast<std::uintptr_t>(block.Data());
        const std::array<std::uint32_t, 4> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), words * 4u, 0xfacu | (4u << 12u) | (4u << 15u)};
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
        ShaderRecompiler::RecompileRequest request{
            {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
            {64u, 0, userData, compute, std::nullopt, std::nullopt, memory},
            device->Target(),
            {0, 0, 0, 128}
        };
        request.useCache = false;
        const auto result = ShaderRecompiler::Recompile(request);
        device->Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device->WaitIdle();
        std::vector<std::uint32_t> stored(words);
        AgcDriver::GuestMemory::Read(address, std::as_writable_bytes(std::span(stored)), 4);
        std::size_t failures = 0;
        for (std::size_t index = 0; index < Cases.size(); ++index) {
            const auto& test = Cases[index];
            const bool matches = test.expected == AnyNan ? IsNan(stored[index]) : stored[index] == test.expected;
            if (matches) continue;
            ++failures;
            std::cerr << "case " << index << " op " << Hex(test.op) << " of " << Hex(test.a) << ", " << Hex(test.b) << ": " << Hex(stored[index]) << ", expected " << Hex(test.expected) << '\n';
        }
        for (std::size_t index = 0; index < doubleCases; ++index) {
            const auto& test = DoubleCases[index];
            const auto low = stored[Cases.size() + index * 2u];
            const auto high = stored[Cases.size() + index * 2u + 1u];
            const bool matches = test.expected == AnyNan64 ? IsNan64(low, high) : low == static_cast<std::uint32_t>(test.expected) && high == static_cast<std::uint32_t>(test.expected >> 32u);
            if (matches) continue;
            ++failures;
            std::cerr << "double case " << index << " op " << Hex(test.op) << " of " << Hex(static_cast<std::uint32_t>(test.source >> 32u)) << ' ' << Hex(static_cast<std::uint32_t>(test.source)) << ": " << Hex(high) << ' ' << Hex(low) << ", expected " << Hex(static_cast<std::uint32_t>(test.expected >> 32u)) << ' ' << Hex(static_cast<std::uint32_t>(test.expected)) << '\n';
        }
        Require(failures == 0, "GCN legacy float: " + std::to_string(failures) + " cases differ");
        std::puts("GCN legacy float tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
