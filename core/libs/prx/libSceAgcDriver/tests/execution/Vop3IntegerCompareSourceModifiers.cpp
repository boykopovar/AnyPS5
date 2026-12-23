#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t Rows = 16;
constexpr std::uint32_t Cases = 16;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr std::array<std::uint32_t, 78> AbsCode{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xd4890114u, 0x00020b04u, 0xd501000au, 0x00510280u,
    0xd4890214u, 0x00020b04u, 0xd501000bu, 0x00510280u, 0xd48c0314u, 0x00020b04u, 0xd501000cu, 0x00510280u, 0xd4a90114u,
    0x00020b04u, 0xd501000du, 0x00510280u, 0xd4ac0214u, 0x00020b04u, 0xd501000eu, 0x00510280u, 0xd4810114u, 0x00020b04u,
    0xd501000fu, 0x00510280u, 0xd4840214u, 0x00020b04u, 0xd5010010u, 0x00510280u, 0xd4860314u, 0x00020b04u, 0xd5010011u,
    0x00510280u, 0xd4c10114u, 0x00020b04u, 0xd5010012u, 0x00510280u, 0xd4c40214u, 0x00020b04u, 0xd5010013u, 0x00510280u,
    0xd4820114u, 0x00020b04u, 0xd5010014u, 0x00510280u, 0xd4a10114u, 0x00020d04u, 0xd5010015u, 0x00510280u, 0xd4a40214u,
    0x00020d04u, 0xd5010016u, 0x00510280u, 0xd4e10314u, 0x00020d04u, 0xd5010017u, 0x00510280u, 0xd4e10214u, 0x00020d04u,
    0xd5010018u, 0x00510280u, 0xd4a40314u, 0x00020d04u, 0xd5010019u, 0x00510280u, 0xe0781000u, 0x80010a03u, 0xe0781010u,
    0x80010e03u, 0xe0781020u, 0x80011203u, 0xe0781030u, 0x80011603u, 0xbf810000u,
};

constexpr std::uint32_t AbsExpected[Rows][Cases] = {
    {1u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 1u, 0u},
    {0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 0u},
    {0u, 1u, 1u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 1u},
    {1u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 0u},
    {0u, 1u, 1u, 0u, 1u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 1u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 1u, 1u, 0u},
    {0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 0u},
    {0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u},
    {1u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 0u, 0u},
    {0u, 1u, 1u, 0u, 1u, 0u, 1u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 1u, 0u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u},
    {0u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 0u, 1u, 0u, 0u},
    {0u, 1u, 1u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 0u},
    {0u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 0u, 0u},
    {0u, 0u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u},
    {1u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 1u, 0u},
};

alignas(256) constexpr std::array<std::uint32_t, 78> NegCode{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xd4890014u, 0x20020b04u, 0xd501000au, 0x00510280u,
    0xd48c0014u, 0x40020b04u, 0xd501000bu, 0x00510280u, 0xd4a90014u, 0x40020b04u, 0xd501000cu, 0x00510280u, 0xd4ac0114u,
    0x20020b04u, 0xd501000du, 0x00510280u, 0xd4810014u, 0x20020b04u, 0xd501000eu, 0x00510280u, 0xd4840014u, 0x40020b04u,
    0xd501000fu, 0x00510280u, 0xd4820014u, 0x20020b04u, 0xd5010010u, 0x00510280u, 0xd4860114u, 0x20020b04u, 0xd5010011u,
    0x00510280u, 0xd4c10014u, 0x20020b04u, 0xd5010012u, 0x00510280u, 0xd4c40014u, 0x40020b04u, 0xd5010013u, 0x00510280u,
    0xd4c20014u, 0x40020b04u, 0xd5010014u, 0x00510280u, 0xd4a10014u, 0x20020d04u, 0xd5010015u, 0x00510280u, 0xd4a40114u,
    0x20020d04u, 0xd5010016u, 0x00510280u, 0xd4e10014u, 0x40020d04u, 0xd5010017u, 0x00510280u, 0xd4e10014u, 0x20020d04u,
    0xd5010018u, 0x00510280u, 0xd4e10114u, 0x20020d04u, 0xd5010019u, 0x00510280u, 0xe0781000u, 0x80010a03u, 0xe0781010u,
    0x80010e03u, 0xe0781020u, 0x80011203u, 0xe0781030u, 0x80011603u, 0xbf810000u,
};

constexpr std::uint32_t NegExpected[Rows][Cases] = {
    {1u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 0u},
    {1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u},
    {0u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u},
    {1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u},
    {0u, 0u, 0u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 0u},
    {1u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 1u, 0u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 0u, 0u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u},
    {0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 0u, 1u, 1u, 0u},
    {0u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 0u},
    {1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 1u, 0u},
    {1u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u},
    {1u, 1u, 1u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u},
};

alignas(256) constexpr std::array<std::uint32_t, 84> ConstCode{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xd4890114u, 0x000208c1u, 0xd501000au, 0x00510280u,
    0xd4890014u, 0x20020881u, 0xd501000bu, 0x00510280u, 0xd4890014u, 0x200208ffu, 0x80008001u, 0xd501000cu, 0x00510280u,
    0xd4a90114u, 0x000208d0u, 0xd501000du, 0x00510280u, 0xd4a90114u, 0x200208c0u, 0xd501000eu, 0x00510280u, 0xd4a90114u,
    0x000208ffu, 0x80008001u, 0xd501000fu, 0x00510280u, 0xd4810114u, 0x000208d0u, 0xd5010010u, 0x00510280u, 0xd4810014u,
    0x20020880u, 0xd5010011u, 0x00510280u, 0xd4810114u, 0x000208ffu, 0x80008001u, 0xd5010012u, 0x00510280u, 0xd4c10014u,
    0x200208c1u, 0xd5010013u, 0x00510280u, 0xd4c10114u, 0x20020881u, 0xd5010014u, 0x00510280u, 0xd4c10014u, 0x200208ffu,
    0x80008001u, 0xd5010015u, 0x00510280u, 0xd4a10014u, 0x200208d0u, 0xd5010016u, 0x00510280u, 0xd4a10114u, 0x000208ffu,
    0x80008001u, 0xd5010017u, 0x00510280u, 0xd4e10114u, 0x20020881u, 0xd5010018u, 0x00510280u, 0xd4e10014u, 0x200208ffu,
    0x80008001u, 0xd5010019u, 0x00510280u, 0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u,
    0xe0781030u, 0x80011603u, 0xbf810000u,
};

constexpr std::uint32_t ConstExpected[Rows][Cases] = {
    {0u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {0u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 1u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 0u, 0u},
    {0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u},
    {0u, 1u, 0u, 1u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 1u, 0u, 0u, 1u, 0u},
    {0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {0u, 1u, 1u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 0u, 0u},
    {0u, 1u, 1u, 0u, 0u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u},
    {0u, 1u, 1u, 0u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 1u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u},
    {0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 0u, 0u},
    {0u, 1u, 1u, 0u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 1u},
    {0u, 1u, 1u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u},
    {0u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 0u, 0u},
};

alignas(256) constexpr std::array<std::uint32_t, 82> Const2Code{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xd4890014u, 0x200208f8u, 0xd501000au, 0x00510280u,
    0xd4a90014u, 0x200208f3u, 0xd501000bu, 0x00510280u, 0xd4810114u, 0x000208f3u, 0xd501000cu, 0x00510280u, 0xd4c10014u,
    0x200208f2u, 0xd501000du, 0x00510280u, 0xd4a10014u, 0x200208f8u, 0xd501000eu, 0x00510280u, 0xd4e10114u, 0x000208f3u,
    0xd501000fu, 0x00510280u, 0xd4890014u, 0x40018104u, 0xd5010010u, 0x00510280u, 0xd4a90214u, 0x0001ff04u, 0x80008001u,
    0xd5010011u, 0x00510280u, 0xd4a90014u, 0x4001f104u, 0xd5010012u, 0x00510280u, 0xd4810014u, 0x4001ff04u, 0x80008001u,
    0xd5010013u, 0x00510280u, 0xd4810014u, 0x4001e104u, 0xd5010014u, 0x00510280u, 0xd4c10214u, 0x40010104u, 0xd5010015u,
    0x00510280u, 0xd4a10214u, 0x0001ff04u, 0x80008001u, 0xd5010016u, 0x00510280u, 0xd4a10014u, 0x4001e704u, 0xd5010017u,
    0x00510280u, 0xd4e10014u, 0x40010304u, 0xd5010018u, 0x00510280u, 0xd4e10014u, 0x4001ff04u, 0x80008001u, 0xd5010019u,
    0x00510280u, 0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u, 0xe0781030u, 0x80011603u,
    0xbf810000u,
};

constexpr std::uint32_t Const2Expected[Rows][Cases] = {
    {0u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 1u},
    {0u, 0u, 0u, 0u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 0u, 0u},
    {0u, 1u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 1u, 1u, 1u},
    {0u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 1u, 1u},
    {0u, 1u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 0u, 1u},
    {0u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u},
    {1u, 0u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 1u, 1u, 1u},
    {0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 1u, 1u, 1u, 1u},
    {0u, 0u, 0u, 0u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 0u, 0u},
    {0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u, 1u},
    {0u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 1u, 1u, 1u, 1u},
    {0u, 0u, 0u, 0u, 0u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 0u, 0u},
    {0u, 1u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 1u, 1u, 1u},
    {0u, 0u, 0u, 0u, 1u, 1u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 0u, 0u},
    {1u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u, 1u, 1u},
    {0u, 0u, 0u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 1u},
};

alignas(256) constexpr std::array<std::uint32_t, 126> CmpxCode{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xbe95037eu, 0xd499017eu, 0x00020b04u, 0xbe94037eu,
    0xbefe0315u, 0xd501000au, 0x00510280u, 0xbe95037eu, 0xd49c007eu, 0x40020b04u, 0xbe94037eu, 0xbefe0315u, 0xd501000bu,
    0x00510280u, 0xbe95037eu, 0xd4b9027eu, 0x00020b04u, 0xbe94037eu, 0xbefe0315u, 0xd501000cu, 0x00510280u, 0xbe95037eu,
    0xd4bc017eu, 0x20020b04u, 0xbe94037eu, 0xbefe0315u, 0xd501000du, 0x00510280u, 0xbe95037eu, 0xd491007eu, 0x20020b04u,
    0xbe94037eu, 0xbefe0315u, 0xd501000eu, 0x00510280u, 0xbe95037eu, 0xd494027eu, 0x00020b04u, 0xbe94037eu, 0xbefe0315u,
    0xd501000fu, 0x00510280u, 0xbe95037eu, 0xd492007eu, 0x40020b04u, 0xbe94037eu, 0xbefe0315u, 0xd5010010u, 0x00510280u,
    0xbe95037eu, 0xd496037eu, 0x00020b04u, 0xbe94037eu, 0xbefe0315u, 0xd5010011u, 0x00510280u, 0xbe95037eu, 0xd4d1017eu,
    0x20020b04u, 0xbe94037eu, 0xbefe0315u, 0xd5010012u, 0x00510280u, 0xbe95037eu, 0xd4d4007eu, 0x20020b04u, 0xbe94037eu,
    0xbefe0315u, 0xd5010013u, 0x00510280u, 0xbe95037eu, 0xd4d2017eu, 0x00020b04u, 0xbe94037eu, 0xbefe0315u, 0xd5010014u,
    0x00510280u, 0xbe95037eu, 0xd4b1027eu, 0x00020d04u, 0xbe94037eu, 0xbefe0315u, 0xd5010015u, 0x00510280u, 0xbe95037eu,
    0xd4b4007eu, 0x20020d04u, 0xbe94037eu, 0xbefe0315u, 0xd5010016u, 0x00510280u, 0xbe95037eu, 0xd4b1017eu, 0x20020d04u,
    0xbe94037eu, 0xbefe0315u, 0xd5010017u, 0x00510280u, 0xbe95037eu, 0xd4f1007eu, 0x40020d04u, 0xbe94037eu, 0xbefe0315u,
    0xd5010018u, 0x00510280u, 0xbe95037eu, 0xd4f1037eu, 0x00020d04u, 0xbe94037eu, 0xbefe0315u, 0xd5010019u, 0x00510280u,
    0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u, 0xe0781030u, 0x80011603u, 0xbf810000u,
};

constexpr std::uint32_t CmpxExpected[Rows][Cases] = {
    {1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u},
    {0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u},
    {1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u},
    {0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 0u},
    {1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u},
    {0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 1u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 1u, 0u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 1u, 0u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 0u},
    {1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 1u},
};

alignas(256) constexpr std::array<std::uint32_t, 84> FullCode{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xd48b0314u, 0x40020b04u, 0xd501000au, 0x00510280u,
    0xd4ab0314u, 0x20020b04u, 0xd501000bu, 0x00510280u, 0xd4830114u, 0x40020b04u, 0xd501000cu, 0x00510280u, 0xd4c30214u,
    0x60020b04u, 0xd501000du, 0x00510280u, 0xd4a30114u, 0x60020d04u, 0xd501000eu, 0x00510280u, 0xd4e30014u, 0x60020d04u,
    0xd501000fu, 0x00510280u, 0xd4e60314u, 0x20020d04u, 0xd5010010u, 0x00510280u, 0xd4e40214u, 0x20020d04u, 0xd5010011u,
    0x00510280u, 0xd4ad0014u, 0x40020b04u, 0xd5010012u, 0x00510280u, 0xd4850314u, 0x20020b04u, 0xd5010013u, 0x00510280u,
    0xd4aa0314u, 0x40020b04u, 0xd5010014u, 0x00510280u, 0xd4ae0114u, 0x40020b04u, 0xd5010015u, 0x00510280u, 0xd4a20114u,
    0x20020904u, 0xd5010016u, 0x00510280u, 0xd4e50214u, 0x40020904u, 0xd5010017u, 0x00510280u, 0xbe95037eu, 0xd4f3017eu,
    0x60020d04u, 0xbe94037eu, 0xbefe0315u, 0xd5010018u, 0x00510280u, 0xbe95037eu, 0xd49d037eu, 0x40020b04u, 0xbe94037eu,
    0xbefe0315u, 0xd5010019u, 0x00510280u, 0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xe0781020u, 0x80011203u,
    0xe0781030u, 0x80011603u, 0xbf810000u,
};

constexpr std::uint32_t FullExpected[Rows][Cases] = {
    {0u, 0u, 0u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 1u},
    {0u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 1u},
    {0u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 1u, 0u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 0u, 1u, 0u, 1u, 1u, 1u},
    {0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 1u},
    {0u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u, 1u, 1u},
    {0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 1u},
    {0u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u, 1u, 0u, 1u, 1u},
    {0u, 0u, 0u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 1u},
    {0u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 0u, 1u, 1u},
    {0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 0u, 1u},
};

alignas(256) constexpr std::array<std::uint32_t, 140> SgprCode{
    0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0xd7600016u, 0x00010d04u, 0xbf800004u, 0xd4890214u,
    0x40002d04u, 0xd501000au, 0x00510280u, 0xd7600016u, 0x00010b04u, 0xbf800004u, 0xd4ae0114u, 0x00020816u, 0xd501000bu,
    0x00510280u, 0xd7600016u, 0x00010d04u, 0xbf800004u, 0xd48a0014u, 0x20020816u, 0xd501000cu, 0x00510280u, 0xd7600016u,
    0x00010d04u, 0xbf800004u, 0xd4810214u, 0x00002d04u, 0xd501000du, 0x00510280u, 0xd7600016u, 0x00010d04u, 0xbf800004u,
    0xd4840014u, 0x20020816u, 0xd501000eu, 0x00510280u, 0xd7600016u, 0x00010704u, 0xbf800004u, 0xd4850114u, 0x00020816u,
    0xd501000fu, 0x00510280u, 0xd7600016u, 0x00010704u, 0xbf800004u, 0xd4c30014u, 0x40002d04u, 0xd5010010u, 0x00510280u,
    0xd7600016u, 0x00010704u, 0xbf800004u, 0xd4c60114u, 0x00020816u, 0xd5010011u, 0x00510280u, 0xd7600016u, 0x00010304u,
    0xd7600017u, 0x00010305u, 0xbf800004u, 0xd4a10014u, 0x40002d04u, 0xd5010012u, 0x00510280u, 0xd7600016u, 0x00011b04u,
    0xd7600017u, 0x00011b05u, 0xbf800004u, 0xd4a40114u, 0x00020816u, 0xd5010013u, 0x00510280u, 0xd7600016u, 0x00011304u,
    0xd7600017u, 0x00011305u, 0xbf800004u, 0xd4a30014u, 0x20020816u, 0xd5010014u, 0x00510280u, 0xd7600016u, 0x00010904u,
    0xd7600017u, 0x00010905u, 0xbf800004u, 0xd4a20014u, 0x40002d04u, 0xd5010015u, 0x00510280u, 0xd7600016u, 0x00010904u,
    0xd7600017u, 0x00010905u, 0xbf800004u, 0xd4e10114u, 0x00020816u, 0xd5010016u, 0x00510280u, 0xd7600016u, 0x00010904u,
    0xd7600017u, 0x00010905u, 0xbf800004u, 0xd4e40014u, 0x40002d04u, 0xd5010017u, 0x00510280u, 0xd7600016u, 0x00010904u,
    0xd7600017u, 0x00010905u, 0xbf800004u, 0xd4e60014u, 0x20020816u, 0xd5010018u, 0x00510280u, 0xd7600016u, 0x00010d04u,
    0xbf800004u, 0xd4ad0214u, 0x40002d04u, 0xd5010019u, 0x00510280u, 0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u,
    0xe0781020u, 0x80011203u, 0xe0781030u, 0x80011603u, 0xbf810000u,
};

constexpr std::uint32_t SgprExpected[Rows][Cases] = {
    {0u, 1u, 0u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {0u, 0u, 1u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 0u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {0u, 0u, 1u, 0u, 0u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 0u},
    {1u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 0u, 1u, 1u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {1u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 0u, 1u, 1u},
    {1u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {1u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {1u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {0u, 0u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
    {0u, 1u, 0u, 1u, 1u, 1u, 0u, 0u, 1u, 1u, 1u, 0u, 1u, 1u, 0u, 1u},
};

constexpr const char* Names[7][Cases] = {
    {
        "v_cmp_lt_i16_e64 abs0",
        "v_cmp_lt_i16_e64 abs1",
        "v_cmp_gt_i16_e64 abs0 abs1",
        "v_cmp_lt_u16_e64 abs0",
        "v_cmp_gt_u16_e64 abs1",
        "v_cmp_lt_i32_e64 abs0",
        "v_cmp_gt_i32_e64 abs1",
        "v_cmp_ge_i32_e64 abs0 abs1",
        "v_cmp_lt_u32_e64 abs0",
        "v_cmp_gt_u32_e64 abs1",
        "v_cmp_eq_i32_e64 abs0",
        "v_cmp_lt_i64_e64 abs0",
        "v_cmp_gt_i64_e64 abs1",
        "v_cmp_lt_u64_e64 abs0 abs1",
        "v_cmp_lt_u64_e64 abs1",
        "v_cmp_gt_i64_e64 abs0 abs1",
    },
    {
        "v_cmp_lt_i16_e64 neg0",
        "v_cmp_gt_i16_e64 neg1",
        "v_cmp_lt_u16_e64 neg1",
        "v_cmp_gt_u16_e64 abs0 neg0",
        "v_cmp_lt_i32_e64 neg0",
        "v_cmp_gt_i32_e64 neg1",
        "v_cmp_eq_i32_e64 neg0",
        "v_cmp_ge_i32_e64 abs0 neg0",
        "v_cmp_lt_u32_e64 neg0",
        "v_cmp_gt_u32_e64 neg1",
        "v_cmp_eq_u32_e64 neg1",
        "v_cmp_lt_i64_e64 neg0",
        "v_cmp_gt_i64_e64 abs0 neg0",
        "v_cmp_lt_u64_e64 neg1",
        "v_cmp_lt_u64_e64 neg0",
        "v_cmp_lt_u64_e64 abs0 neg0",
    },
    {
        "v_cmp_lt_i16_e64 -1, v abs0",
        "v_cmp_lt_i16_e64 1, v neg0",
        "v_cmp_lt_i16_e64 0x80008001, v neg0",
        "v_cmp_lt_u16_e64 -16, v abs0",
        "v_cmp_lt_u16_e64 64, v abs0 neg0",
        "v_cmp_lt_u16_e64 0x80008001, v abs0",
        "v_cmp_lt_i32_e64 -16, v abs0",
        "v_cmp_lt_i32_e64 0, v neg0",
        "v_cmp_lt_i32_e64 0x80008001, v abs0",
        "v_cmp_lt_u32_e64 -1, v neg0",
        "v_cmp_lt_u32_e64 1, v abs0 neg0",
        "v_cmp_lt_u32_e64 0x80008001, v neg0",
        "v_cmp_lt_i64_e64 -16, v neg0",
        "v_cmp_lt_i64_e64 0x80008001, v abs0",
        "v_cmp_lt_u64_e64 1, v abs0 neg0",
        "v_cmp_lt_u64_e64 0x80008001, v neg0",
    },
    {
        "v_cmp_lt_i16_e64 1/(2pi), v neg0",
        "v_cmp_lt_u16_e64 -1.0, v neg0",
        "v_cmp_lt_i32_e64 -1.0, v abs0",
        "v_cmp_lt_u32_e64 1.0, v neg0",
        "v_cmp_lt_i64_e64 1/(2pi), v neg0",
        "v_cmp_lt_u64_e64 -1.0, v abs0",
        "v_cmp_lt_i16_e64 v, 64 neg1",
        "v_cmp_lt_u16_e64 v, 0x80008001 abs1",
        "v_cmp_lt_u16_e64 v, 1/(2pi) neg1",
        "v_cmp_lt_i32_e64 v, 0x80008001 neg1",
        "v_cmp_lt_i32_e64 v, 0.5 neg1",
        "v_cmp_lt_u32_e64 v, 0 abs1 neg1",
        "v_cmp_lt_i64_e64 v, 0x80008001 abs1",
        "v_cmp_lt_i64_e64 v, -1.0 neg1",
        "v_cmp_lt_u64_e64 v, 1 neg1",
        "v_cmp_lt_u64_e64 v, 0x80008001 neg1",
    },
    {
        "v_cmpx_lt_i16_e64 abs0",
        "v_cmpx_gt_i16_e64 neg1",
        "v_cmpx_lt_u16_e64 abs1",
        "v_cmpx_gt_u16_e64 abs0 neg0",
        "v_cmpx_lt_i32_e64 neg0",
        "v_cmpx_gt_i32_e64 abs1",
        "v_cmpx_eq_i32_e64 neg1",
        "v_cmpx_ge_i32_e64 abs0 abs1",
        "v_cmpx_lt_u32_e64 abs0 neg0",
        "v_cmpx_gt_u32_e64 neg0",
        "v_cmpx_eq_u32_e64 abs0",
        "v_cmpx_lt_i64_e64 abs1",
        "v_cmpx_gt_i64_e64 neg0",
        "v_cmpx_lt_i64_e64 abs0 neg0",
        "v_cmpx_lt_u64_e64 neg1",
        "v_cmpx_lt_u64_e64 abs0 abs1",
    },
    {
        "v_cmp_le_i16_e64 abs0 abs1 neg1",
        "v_cmp_le_u16_e64 abs0 abs1 neg0",
        "v_cmp_le_i32_e64 abs0 neg1",
        "v_cmp_le_u32_e64 abs1 neg0 neg1",
        "v_cmp_le_i64_e64 abs0 neg0 neg1",
        "v_cmp_le_u64_e64 neg0 neg1",
        "v_cmp_ge_u64_e64 abs0 abs1 neg0",
        "v_cmp_gt_u64_e64 abs1 neg0",
        "v_cmp_ne_u16_e64 neg1",
        "v_cmp_ne_i32_e64 abs0 abs1 neg0",
        "v_cmp_eq_u16_e64 abs0 abs1 neg1",
        "v_cmp_ge_u16_e64 abs0 neg1",
        "v_cmp_eq_i64_e64 one source twice abs0 neg0",
        "v_cmp_ne_u64_e64 one source twice abs1 neg1",
        "v_cmpx_le_u64_e64 abs0 neg0 neg1",
        "v_cmpx_ne_i16_e64 abs0 abs1 neg1",
    },
    {
        "v_cmp_lt_i16_e64 v, s (lane 6) abs1 neg1",
        "v_cmp_ge_u16_e64 s (lane 5), v abs0",
        "v_cmp_eq_i16_e64 s (lane 6), v neg0",
        "v_cmp_lt_i32_e64 v, s (lane 6) abs1",
        "v_cmp_gt_i32_e64 s (lane 6), v neg0",
        "v_cmp_ne_i32_e64 s (lane 3), v abs0",
        "v_cmp_le_u32_e64 v, s (lane 3) neg1",
        "v_cmp_ge_u32_e64 s (lane 3), v abs0",
        "v_cmp_lt_i64_e64 v, s (lane 1) neg1",
        "v_cmp_gt_i64_e64 s (lane 13), v abs0",
        "v_cmp_le_i64_e64 s (lane 9), v neg0",
        "v_cmp_eq_i64_e64 v, s (lane 4) neg1",
        "v_cmp_lt_u64_e64 s (lane 4), v abs0",
        "v_cmp_gt_u64_e64 v, s (lane 4) neg1",
        "v_cmp_ge_u64_e64 s (lane 4), v neg0",
        "v_cmp_ne_u16_e64 v, s (lane 6) abs1 neg1",
    },
};

constexpr std::uint32_t Sources[Rows][Inputs] = {
    {0x00000000u, 0x00000005u, 0x7fffff00u, 0x00000005u},
    {0x00000001u, 0xffffffffu, 0x80000010u, 0xffffffffu},
    {0xffffffffu, 0x00000001u, 0x00000000u, 0x80000001u},
    {0x80000000u, 0x00000003u, 0xffffffffu, 0x80000003u},
    {0x7fffffffu, 0x80000000u, 0x7ffffff0u, 0x00000000u},
    {0x00008001u, 0x7fffffffu, 0x80000000u, 0xffffffffu},
    {0xffff7fffu, 0x00008001u, 0x00000001u, 0x25a5a5a5u},
    {0x12345678u, 0x12345678u, 0x12345678u, 0x92345678u},
    {0x00000080u, 0xffff7fffu, 0x7fffff00u, 0x7fff7fffu},
    {0x0000ff80u, 0x00000000u, 0x80000010u, 0xa5a5a5a5u},
    {0x00008000u, 0x0000ff80u, 0x00000000u, 0x8000ff80u},
    {0x80008000u, 0x80008000u, 0xffffffffu, 0x00008000u},
    {0xfffffffeu, 0x00000010u, 0x7ffffff0u, 0x25a5a5a5u},
    {0x000000ffu, 0xc0000000u, 0x80000000u, 0x40000000u},
    {0x00007fffu, 0x3f800000u, 0x00000001u, 0xbf800000u},
    {0xc0000000u, 0x00000002u, 0x12345678u, 0xa5a5a5a5u},
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code) {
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
    request.context.floatMode = ShaderRecompiler::ShaderFloatMode{0xc0u, true, false, false};
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

std::string Check(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const char* const (&names)[Cases], const std::uint32_t (&expected)[Rows][Cases]) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        std::copy(std::begin(Sources[tid % Rows]), std::end(Sources[tid % Rows]), Input.begin() + tid * Inputs);
    }
    Run(device, code);
    std::uint32_t mismatches = 0;
    std::string first;
    std::array<bool, Cases> failing{};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t row = tid % Rows;
        for (std::uint32_t column = 0; column < Cases; ++column) {
            const std::uint32_t actual = Output[tid * Results + column];
            if (actual == expected[row][column]) continue;
            if (mismatches++ == 0u) {
                first = std::string("lane ") + std::to_string(tid) + " " + names[column] + " of " + Hex(Sources[row][0]) + ", " + Hex(Sources[row][1]) + ", " +
                    Hex(Sources[row][2]) + ", " + Hex(Sources[row][3]) + " is " + Hex(actual) + ", expected " + Hex(expected[row][column]);
            }
            failing[column] = true;
        }
    }
    std::string failingNames;
    for (std::uint32_t column = 0; column < Cases; ++column) {
        if (failing[column]) failingNames += std::string(failingNames.empty() ? "" : "; ") + names[column];
    }
    if (mismatches == 0u) return {};
    return std::to_string(mismatches) + " results differ, first " + first + "; cases: " + failingNames + "\n";
}

std::string DecodeError(std::span<const std::uint32_t> words) {
    try {
        ShaderRecompiler::DecodeRdnaInstruction(0u, words, 0u);
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return {};
}

void TestDecodedModifiers() {
    struct Form {
        const char* name;
        std::uint32_t opcode;
        bool exec;
    };
    constexpr std::array<Form, 6> Forms{{
        {"v_cmp_lt_i32_e64", 0x81u, false},
        {"v_cmp_lt_u16_e64", 0xa9u, false},
        {"v_cmp_lt_i64_e64", 0xa1u, false},
        {"v_cmpx_lt_i32_e64", 0x91u, true},
        {"v_cmpx_lt_u16_e64", 0xb9u, true},
        {"v_cmpx_lt_u64_e64", 0xf1u, true},
    }};
    constexpr std::uint32_t BothSources = 3u;
    constexpr std::uint32_t SourceWord = (0x105u << 9u) | 0x104u;
    for (const auto& form : Forms) {
        const std::uint32_t opWord = 0xd4000000u | (form.opcode << 16u) | 20u;
        const std::array<std::uint32_t, 2> absWords{opWord | (BothSources << 8u), SourceWord};
        const auto absolute = ShaderRecompiler::DecodeRdnaInstruction(0u, absWords, 0u);
        Require(absolute.source0.absolute && absolute.source1.absolute && !absolute.source0.negate && !absolute.source1.negate,
            std::string(form.name) + " with abs on both sources decoded other source modifiers");
        Require((absolute.destination.kind == ShaderRecompiler::RdnaOperandKind::ExecLo) == form.exec,
            std::string(form.name) + (form.exec ? " must write EXEC" : " must not write EXEC"));
        const std::array<std::uint32_t, 2> negWords{opWord, SourceWord | (BothSources << 29u)};
        const auto negated = ShaderRecompiler::DecodeRdnaInstruction(0u, negWords, 0u);
        Require(negated.source0.negate && negated.source1.negate && !negated.source0.absolute && !negated.source1.absolute,
            std::string(form.name) + " with neg on both sources decoded other source modifiers");
    }
    constexpr std::array<Form, 2> ConstantResults{{
        {"v_cmp_f_i32_e64", 0x80u, false},
        {"v_cmpx_t_u64_e64", 0xf7u, true},
    }};
    for (const auto& form : ConstantResults) {
        const std::array<std::uint32_t, 2> negWords{0xd4000000u | (form.opcode << 16u) | 20u, SourceWord | (1u << 29u)};
        Require(DecodeError(negWords) == "VOP3 source modifiers are not implemented", std::string(form.name) + " with neg must throw");
    }
}

void TestRefusedSdwa64BitCompares() {
    struct Form {
        const char* name;
        std::uint32_t opcode;
        bool refused;
    };
    constexpr std::array<Form, 15> Forms{{
        {"v_cmpx_class_f16_sdwa", 0x9fu, false},
        {"v_cmp_f_i64_sdwa", 0xa0u, true},
        {"v_cmp_t_i64_sdwa", 0xa7u, true},
        {"v_cmpx_f_i64_sdwa", 0xb0u, true},
        {"v_cmpx_t_i64_sdwa", 0xb7u, true},
        {"v_cmpx_lt_u16_sdwa", 0xb9u, false},
        {"v_cmp_lt_u32_sdwa", 0xc1u, false},
        {"v_cmpx_o_f16_sdwa", 0xdfu, false},
        {"v_cmp_f_u64_sdwa", 0xe0u, true},
        {"v_cmp_t_u64_sdwa", 0xe7u, true},
        {"v_cmp_u_f16_sdwa", 0xe8u, false},
        {"v_cmp_tru_f16_sdwa", 0xefu, false},
        {"v_cmpx_f_u64_sdwa", 0xf0u, true},
        {"v_cmpx_t_u64_sdwa", 0xf7u, true},
        {"v_cmpx_u_f16_sdwa", 0xf8u, false},
    }};
    constexpr std::uint32_t VopcEncoding = 0x7c000000u;
    constexpr std::uint32_t SdwaSource = 0xf9u;
    constexpr std::uint32_t Source1 = 5u;
    constexpr std::uint32_t DwordSelectors = (6u << 24u) | (6u << 16u) | 4u;
    for (const auto& form : Forms) {
        const std::array<std::uint32_t, 2> words{VopcEncoding | (form.opcode << 17u) | (Source1 << 9u) | SdwaSource, DwordSelectors};
        const std::string error = DecodeError(words);
        Require(error == (form.refused ? "VOPC SDWA modifier is not supported for opcode" : ""),
            std::string(form.name) + (form.refused ? " must be refused as a 64-bit compare" : " must decode") + (error.empty() ? "" : ": " + error));
    }
}

void TestRefusedDppCompareModifiers() {
    struct Form {
        const char* name;
        std::uint32_t opcode;
        bool refused;
    };
    constexpr std::array<Form, 9> Forms{{
        {"v_cmp_lt_f32_dpp", 0x01u, false},
        {"v_cmp_lt_i32_dpp", 0x81u, true},
        {"v_cmp_lt_i16_dpp", 0x89u, true},
        {"v_cmpx_lt_i32_dpp", 0x91u, true},
        {"v_cmpx_ge_i16_dpp", 0x9eu, true},
        {"v_cmp_lt_u16_dpp", 0xa9u, true},
        {"v_cmp_lt_u32_dpp", 0xc1u, true},
        {"v_cmp_lt_f16_dpp", 0xc9u, false},
        {"v_cmpx_lt_u32_dpp", 0xd1u, true},
    }};
    constexpr std::uint32_t VopcEncoding = 0x7c000000u;
    constexpr std::uint32_t DppSource = 0xfau;
    constexpr std::uint32_t Source1 = 5u;
    constexpr std::uint32_t IdentityControl = (0xffu << 24u) | (0xe4u << 8u) | 4u;
    constexpr std::array<std::pair<const char*, std::uint32_t>, 4> Modifiers{{
        {"neg on src0", 1u << 20u},
        {"abs on src0", 1u << 21u},
        {"neg on src1", 1u << 22u},
        {"abs on src1", 1u << 23u},
    }};
    for (const auto& form : Forms) {
        const std::uint32_t opWord = VopcEncoding | (form.opcode << 17u) | (Source1 << 9u) | DppSource;
        const std::string plain = DecodeError(std::array<std::uint32_t, 2>{opWord, IdentityControl});
        Require(plain.empty(), std::string(form.name) + " without source modifiers must decode: " + plain);
        for (const auto& [modifier, bit] : Modifiers) {
            const std::string error = DecodeError(std::array<std::uint32_t, 2>{opWord, IdentityControl | bit});
            Require(error == (form.refused ? "VOPC DPP source modifiers are not supported for opcode" : ""),
                std::string(form.name) + " with " + modifier + (form.refused ? " must be refused" : " must decode") + (error.empty() ? "" : ": " + error));
        }
    }
}

}

int main() {
    try {
        TestDecodedModifiers();
        TestRefusedSdwa64BitCompares();
        TestRefusedDppCompareModifiers();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->Target().subgroupSize < Threads) {
            std::printf("skipped, the device's subgroups are narrower than a wave (%u lanes)\n", device->Target().subgroupSize);
            return VulkanTestSkipped;
        }
        std::string failures = Check(*device, AbsCode, Names[0], AbsExpected);
        failures += Check(*device, NegCode, Names[1], NegExpected);
        failures += Check(*device, ConstCode, Names[2], ConstExpected);
        failures += Check(*device, Const2Code, Names[3], Const2Expected);
        failures += Check(*device, CmpxCode, Names[4], CmpxExpected);
        failures += Check(*device, FullCode, Names[5], FullExpected);
        failures += Check(*device, SgprCode, Names[6], SgprExpected);
        Require(failures.empty(), "VOP3 integer compare source modifiers:\n" + failures);
        std::puts("VOP3 integer compare source modifier tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
