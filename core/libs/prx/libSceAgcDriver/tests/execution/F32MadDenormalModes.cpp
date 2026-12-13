#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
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

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Outputs = 8;

alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Outputs> Output{};

alignas(256) constexpr std::array<std::uint32_t, 27> MainCode{
    0x34020084u, 0x34040085u, 0xe03c1000u, 0x80000401u, 0xbf8c3f70u, 0xd541000au, 0x041a0b04u, 0x7e160306u, 0x3e160b04u,
    0x7e180306u, 0xd51f000cu, 0x00020b04u, 0x401a0d04u, 0x3f000000u, 0x421c0b04u, 0x00800000u, 0x421e0b04u, 0x80000000u,
    0x40200d04u, 0x3f7ffffeu, 0xd5410111u, 0x441a0b04u, 0xe0781000u, 0x80010a02u, 0xe0781010u, 0x80010e02u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 27> LiteralModifierCode{
    0x34020084u, 0x34040085u, 0xe03c1000u, 0x80000401u, 0xbf8c3f70u, 0x40140d04u, 0x007fffffu, 0x40160d04u, 0x7fc00001u,
    0x42180b04u, 0x807fffffu, 0x421a0b04u, 0x7f812345u, 0xd541000eu, 0x0c1a0b04u, 0xd541000fu, 0x1c1a0b04u, 0x7e200306u,
    0xd51f8010u, 0x00020b04u, 0xd5418011u, 0x041a0b04u, 0xe0781000u, 0x80010a02u, 0xe0781010u, 0x80010e02u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 19> RuntimeModeCode{
    0x34020084u, 0x34040085u, 0xe03c1000u, 0x80000401u, 0xbf8c3f70u, 0xbfa5000fu, 0xd541000au, 0x041a0b04u, 0xbfa5000du,
    0xd541000bu, 0x041a0b04u, 0xbfa5000eu, 0xd541000cu, 0x041a0b04u, 0xe0781000u, 0x80010a02u, 0xe0781010u, 0x80010e02u,
    0xbf810000u,
};

struct MainVector {
    std::uint32_t a;
    std::uint32_t b;
    std::uint32_t c;
    std::array<std::uint32_t, Outputs> noIeee;
    std::array<std::uint32_t, Outputs> ieee;
};

constexpr MainVector MainVectors[] = {
    {0x00000001u, 0x3f800000u, 0x80000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x80000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x80000000u}},
    {0x807fffffu, 0x3f800000u, 0x80000000u, {0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u, 0x00800000u, 0x80000000u, 0x80000000u, 0x80000000u}, {0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u, 0x00800000u, 0x80000000u, 0x80000000u, 0x80000000u}},
    {0x007fffffu, 0xbf800000u, 0x80000000u, {0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00800000u, 0x80000000u, 0x00000000u, 0x00000000u}, {0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00800000u, 0x80000000u, 0x00000000u, 0x00000000u}},
    {0x3f800000u, 0x00400000u, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x3f000000u, 0x00800000u, 0x00000000u, 0x3f7ffffeu, 0x00000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x3f000000u, 0x00800000u, 0x00000000u, 0x3f7ffffeu, 0x00000000u}},
    {0x00000000u, 0x3f800000u, 0x807fffffu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x80000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x80000000u}},
    {0x80000000u, 0x3f800000u, 0x007fffffu, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x80000000u, 0x00000000u, 0x00000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x80000000u, 0x00000000u, 0x00000000u}},
    {0x1fffffffu, 0x1fffffffu, 0x00800000u, {0x00800000u, 0x00800000u, 0x00800000u, 0x1f7fffffu, 0x00800000u, 0x00000000u, 0x1ffffffdu, 0x00800000u}, {0x00800000u, 0x00800000u, 0x00800000u, 0x1f7fffffu, 0x00800000u, 0x00000000u, 0x1ffffffdu, 0x00800000u}},
    {0x3f800001u, 0x3f7fffffu, 0xbf800000u, {0x00000000u, 0x00000000u, 0x00000000u, 0xbefffffeu, 0x3f800000u, 0x3f800000u, 0x00000000u, 0xc0000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0xbefffffeu, 0x3f800000u, 0x3f800000u, 0x00000000u, 0xc0000000u}},
    {0x00800000u, 0x3f000000u, 0x00800000u, {0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00000000u, 0x00800000u, 0x00800000u}, {0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00000000u, 0x00800000u, 0x00800000u}},
    {0x80800000u, 0x3f000000u, 0x00800000u, {0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x80000000u, 0x00800000u, 0x00800000u}, {0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x80000000u, 0x00800000u, 0x00800000u}},
    {0x80800000u, 0x3f000000u, 0x80000000u, {0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u, 0x00800000u, 0x80000000u, 0x80000000u, 0x80000000u}, {0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u, 0x00800000u, 0x80000000u, 0x80000000u, 0x80000000u}},
    {0x00800000u, 0x3f000000u, 0x80000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x80000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x80000000u}},
    {0x00800001u, 0x3f7ffffeu, 0x00000000u, {0x00800000u, 0x00800000u, 0x00800000u, 0x00000000u, 0x01000000u, 0x00800000u, 0x00800000u, 0x80800000u}, {0x00800000u, 0x00800000u, 0x00800000u, 0x00000000u, 0x01000000u, 0x00800000u, 0x00800000u, 0x80800000u}},
    {0x80800001u, 0x3f7ffffeu, 0x80000000u, {0x80800000u, 0x80800000u, 0x80800000u, 0x80000000u, 0x00000000u, 0x80800000u, 0x80800000u, 0x80800000u}, {0x80800000u, 0x80800000u, 0x80800000u, 0x80000000u, 0x00000000u, 0x80800000u, 0x80800000u, 0x80800000u}},
    {0x00800001u, 0x3f7ffffeu, 0x80800000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x80800000u, 0x01000000u, 0x00800000u, 0x00000000u, 0x81000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x80800000u, 0x01000000u, 0x00800000u, 0x00000000u, 0x81000000u}},
    {0x80800001u, 0x3f7ffffeu, 0x00800000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x80800000u, 0x00000000u, 0x00000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x80800000u, 0x00000000u, 0x00000000u}},
    {0x00800000u, 0x3f7fffffu, 0x00000000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x00000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00800000u, 0x00000000u, 0x00000000u, 0x00000000u}},
    {0x00800000u, 0x3f7fffffu, 0x00800000u, {0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00000000u, 0x00800000u, 0x00800000u}, {0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00000000u, 0x00800000u, 0x00800000u}},
    {0x00800000u, 0x3f800001u, 0x80800000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x80800000u, 0x01000000u, 0x00800001u, 0x80800000u, 0x81000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x80800000u, 0x01000000u, 0x00800001u, 0x80800000u, 0x81000000u}},
    {0x80800000u, 0x3f800001u, 0x00800000u, {0x80000000u, 0x80000000u, 0x80000000u, 0x00800000u, 0x80000000u, 0x80800001u, 0x00800000u, 0x80000000u}, {0x80000000u, 0x80000000u, 0x80000000u, 0x00800000u, 0x80000000u, 0x80800001u, 0x00800000u, 0x80000000u}},
    {0x7f800000u, 0x00000001u, 0x7fc00001u, {0xffc00000u, 0xffc00000u, 0xffc00000u, 0x7fc00001u, 0xffc00000u, 0xffc00000u, 0x7fc00001u, 0xffc00000u}, {0xffc00000u, 0xffc00000u, 0xffc00000u, 0x7fc00001u, 0xffc00000u, 0xffc00000u, 0x7fc00001u, 0xffc00000u}},
    {0x807fffffu, 0xff800000u, 0x7f812345u, {0xffc00000u, 0xffc00000u, 0xffc00000u, 0x7f812345u, 0xffc00000u, 0xffc00000u, 0x7f812345u, 0xffc00000u}, {0xffc00000u, 0xffc00000u, 0xffc00000u, 0x7fc12345u, 0xffc00000u, 0xffc00000u, 0x7fc12345u, 0xffc00000u}},
    {0x7f812345u, 0x00000001u, 0x7fc00002u, {0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u}, {0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u}},
    {0x00000001u, 0x7f823456u, 0x7fc00002u, {0x7f823456u, 0x7f823456u, 0x7f823456u, 0x7fc00002u, 0x7f823456u, 0x7f823456u, 0x7fc00002u, 0xff823456u}, {0x7fc23456u, 0x7fc23456u, 0x7fc23456u, 0x7fc00002u, 0x7fc23456u, 0x7fc23456u, 0x7fc00002u, 0xffc23456u}},
    {0x3f800000u, 0x3f800000u, 0x7f834567u, {0x7f834567u, 0x7f834567u, 0x7f834567u, 0x7f834567u, 0x3f800000u, 0x3f800000u, 0x7f834567u, 0x7f834567u}, {0x7fc34567u, 0x7fc34567u, 0x7fc34567u, 0x7fc34567u, 0x3f800000u, 0x3f800000u, 0x7fc34567u, 0x7fc34567u}},
    {0x7f800000u, 0x3f800000u, 0xff800000u, {0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0x7f800000u, 0x7f800000u, 0xffc00000u, 0xff800000u}, {0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0x7f800000u, 0x7f800000u, 0xffc00000u, 0xff800000u}},
    {0x7f7fffffu, 0x40000000u, 0xff800000u, {0xffc00000u, 0xffc00000u, 0xffc00000u, 0xff800000u, 0x7f800000u, 0x7f800000u, 0xff800000u, 0xff800000u}, {0xffc00000u, 0xffc00000u, 0xffc00000u, 0xff800000u, 0x7f800000u, 0x7f800000u, 0xff800000u, 0xff800000u}},
};

struct LiteralModifierVector {
    std::uint32_t a;
    std::uint32_t b;
    std::uint32_t c;
    std::array<std::uint32_t, Outputs> noIeeeDx10Off;
    std::array<std::uint32_t, Outputs> noIeeeDx10On;
    std::array<std::uint32_t, Outputs> ieeeDx10Off;
    std::array<std::uint32_t, Outputs> ieeeDx10On;
};

constexpr LiteralModifierVector LiteralModifierVectors[] = {
    {
        0x3f800000u, 0x3f800000u, 0x3f000000u,
        {0x3f000000u, 0x7fc00001u, 0x3f800000u, 0x7f812345u, 0x40400000u, 0x3f400000u, 0x3f800000u, 0x3f800000u},
        {0x3f000000u, 0x7fc00001u, 0x3f800000u, 0x7f812345u, 0x40400000u, 0x3f400000u, 0x3f800000u, 0x3f800000u},
        {0x3f000000u, 0x7fc00001u, 0x3f800000u, 0x7fc12345u, 0x3fc00000u, 0x3fc00000u, 0x3f800000u, 0x3f800000u},
        {0x3f000000u, 0x7fc00001u, 0x3f800000u, 0x7fc12345u, 0x3fc00000u, 0x3fc00000u, 0x3f800000u, 0x3f800000u},
    },
    {
        0x7f800000u, 0x00000001u, 0x7fc00002u,
        {0xffc00000u, 0x7fc00001u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u},
        {0xffc00000u, 0x7fc00001u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0x00000000u, 0x00000000u},
        {0xffc00000u, 0x7fc00001u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u},
        {0xffc00000u, 0x7fc00001u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, 0x00000000u, 0x00000000u},
    },
    {
        0x007fffffu, 0x3f800000u, 0x00000000u,
        {0x00000000u, 0x7fc00001u, 0x00000000u, 0x7f812345u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fc00001u, 0x00000000u, 0x7f812345u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fc00001u, 0x00000000u, 0x7fc12345u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fc00001u, 0x00000000u, 0x7fc12345u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u},
    },
    {
        0x00800000u, 0x3f800000u, 0x00000000u,
        {0x00000000u, 0x7fc00001u, 0x00800000u, 0x7f812345u, 0x01000000u, 0x00000000u, 0x00800000u, 0x00800000u},
        {0x00000000u, 0x7fc00001u, 0x00800000u, 0x7f812345u, 0x01000000u, 0x00000000u, 0x00800000u, 0x00800000u},
        {0x00000000u, 0x7fc00001u, 0x00800000u, 0x7fc12345u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u},
        {0x00000000u, 0x7fc00001u, 0x00800000u, 0x7fc12345u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u},
    },
    {
        0x80800000u, 0x3f800000u, 0x00000000u,
        {0x00000000u, 0x7fc00001u, 0x80800000u, 0x7f812345u, 0x81000000u, 0x80000000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fc00001u, 0x80800000u, 0x7f812345u, 0x81000000u, 0x80000000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fc00001u, 0x80800000u, 0x7fc12345u, 0x80800000u, 0x80800000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fc00001u, 0x80800000u, 0x7fc12345u, 0x80800000u, 0x80800000u, 0x00000000u, 0x00000000u},
    },
    {
        0x00800000u, 0x3f800000u, 0x00800000u,
        {0x00800000u, 0x7fc00001u, 0x00800000u, 0x7f812345u, 0x01800000u, 0x00800000u, 0x01000000u, 0x01000000u},
        {0x00800000u, 0x7fc00001u, 0x00800000u, 0x7f812345u, 0x01800000u, 0x00800000u, 0x01000000u, 0x01000000u},
        {0x00800000u, 0x7fc00001u, 0x00800000u, 0x7fc12345u, 0x01000000u, 0x01000000u, 0x01000000u, 0x01000000u},
        {0x00800000u, 0x7fc00001u, 0x00800000u, 0x7fc12345u, 0x01000000u, 0x01000000u, 0x01000000u, 0x01000000u},
    },
    {
        0x3f800000u, 0x40000000u, 0xbf800000u,
        {0xbf800000u, 0x7fc00001u, 0x40000000u, 0x7f812345u, 0x40000000u, 0x3f000000u, 0x3f800000u, 0x3f800000u},
        {0xbf800000u, 0x7fc00001u, 0x40000000u, 0x7f812345u, 0x40000000u, 0x3f000000u, 0x3f800000u, 0x3f800000u},
        {0xbf800000u, 0x7fc00001u, 0x40000000u, 0x7fc12345u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u},
        {0xbf800000u, 0x7fc00001u, 0x40000000u, 0x7fc12345u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u},
    },
    {
        0xbf800000u, 0x3f800000u, 0x00000000u,
        {0x00000000u, 0x7fc00001u, 0xbf800000u, 0x7f812345u, 0xc0000000u, 0xbf000000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fc00001u, 0xbf800000u, 0x7f812345u, 0xc0000000u, 0xbf000000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fc00001u, 0xbf800000u, 0x7fc12345u, 0xbf800000u, 0xbf800000u, 0x00000000u, 0x00000000u},
        {0x00000000u, 0x7fc00001u, 0xbf800000u, 0x7fc12345u, 0xbf800000u, 0xbf800000u, 0x00000000u, 0x00000000u},
    },
    {
        0x7fc00001u, 0x3f800000u, 0x3f000000u,
        {0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u},
        {0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x00000000u, 0x00000000u},
        {0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u},
        {0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x00000000u, 0x00000000u},
    },
    {
        0x7f812345u, 0x3f800000u, 0x3f000000u,
        {0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u},
        {0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x7f812345u, 0x00000000u, 0x00000000u},
        {0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u},
        {0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x7fc12345u, 0x00000000u, 0x00000000u},
    },
    {
        0x00800001u, 0x3f7ffffeu, 0x00000000u,
        {0x00000000u, 0x7fc00001u, 0x00800000u, 0x7f812345u, 0x01000000u, 0x00000000u, 0x00800000u, 0x00800000u},
        {0x00000000u, 0x7fc00001u, 0x00800000u, 0x7f812345u, 0x01000000u, 0x00000000u, 0x00800000u, 0x00800000u},
        {0x00000000u, 0x7fc00001u, 0x00800000u, 0x7fc12345u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u},
        {0x00000000u, 0x7fc00001u, 0x00800000u, 0x7fc12345u, 0x00800000u, 0x00800000u, 0x00800000u, 0x00800000u},
    },
};

static_assert(std::size(MainVectors) <= Threads);
static_assert(std::size(LiteralModifierVectors) <= Threads);

bool IsNan32(std::uint32_t value) {
    return (value & 0x7fffffffu) > 0x7f800000u;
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

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint32_t denorm32, bool ieee, bool dx10Clamp = true) {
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
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.context.floatMode = ShaderRecompiler::ShaderFloatMode{(denorm32 << 4u) | (3u << 6u), dx10Clamp, ieee, false};
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void CheckResult(const std::string& label, std::uint32_t actual, std::uint32_t expected, bool allowAnyNan) {
    if (actual == expected) return;
    if ((allowAnyNan || !ShaderRecompiler::ExactF32Arithmetic()) && IsNan32(expected) && IsNan32(actual)) return;
    Require(false, label + " got " + Hex(actual) + ", expected " + Hex(expected));
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;

        std::uint32_t checked = 0u;
        for (const std::uint32_t denorm32 : {1u, 2u}) {
            for (const bool ieee : {false, true}) {
                Input.fill(0u);
                for (std::size_t row = 0; row < std::size(MainVectors); ++row) {
                    Input[row * Inputs] = MainVectors[row].a;
                    Input[row * Inputs + 1u] = MainVectors[row].b;
                    Input[row * Inputs + 2u] = MainVectors[row].c;
                }
                Run(*device, MainCode, denorm32, ieee);
                for (std::size_t row = 0; row < std::size(MainVectors); ++row) {
                    const auto& vector = MainVectors[row];
                    const auto& expected = ieee ? vector.ieee : vector.noIeee;
                    const bool infCancellation = row >= 25u;
                    for (std::size_t col = 0; col < Outputs; ++col) {
                        CheckResult("main denorm32=" + std::to_string(denorm32) + " ieee=" + std::to_string(ieee) +
                                        " row=" + std::to_string(row) + " col=" + std::to_string(col),
                                    Output[row * Outputs + col], expected[col], infCancellation && IsNan32(expected[col]));
                    }
                }
                ++checked;

                Input.fill(0u);
                for (std::size_t row = 0; row < 10u; ++row) {
                    Input[row * Inputs] = MainVectors[row].a;
                    Input[row * Inputs + 1u] = MainVectors[row].b;
                    Input[row * Inputs + 2u] = MainVectors[row].c;
                }
                Run(*device, RuntimeModeCode, denorm32, ieee);
                for (std::size_t row = 0; row < 10u; ++row) {
                    const std::uint32_t expected = (ieee ? MainVectors[row].ieee : MainVectors[row].noIeee)[0];
                    for (std::size_t col = 0; col < 3u; ++col) {
                        CheckResult("runtime s_denorm_mode denorm32=" + std::to_string(denorm32) + " ieee=" + std::to_string(ieee) +
                                        " row=" + std::to_string(row) + " col=" + std::to_string(col),
                                    Output[row * Outputs + col], expected, false);
                    }
                }
                ++checked;

                for (const bool dx10Clamp : {false, true}) {
                    Input.fill(0u);
                    for (std::size_t row = 0; row < std::size(LiteralModifierVectors); ++row) {
                        Input[row * Inputs] = LiteralModifierVectors[row].a;
                        Input[row * Inputs + 1u] = LiteralModifierVectors[row].b;
                        Input[row * Inputs + 2u] = LiteralModifierVectors[row].c;
                    }
                    Run(*device, LiteralModifierCode, denorm32, ieee, dx10Clamp);
                    for (std::size_t row = 0; row < std::size(LiteralModifierVectors); ++row) {
                        const auto& vector = LiteralModifierVectors[row];
                        const auto& expected = ieee ? (dx10Clamp ? vector.ieeeDx10On : vector.ieeeDx10Off)
                                                    : (dx10Clamp ? vector.noIeeeDx10On : vector.noIeeeDx10Off);
                        for (std::size_t col = 0; col < Outputs; ++col) {
                            if (denorm32 == 2u && (col == 4u || col == 5u)) continue;
                            CheckResult("literal/mod denorm32=" + std::to_string(denorm32) + " ieee=" + std::to_string(ieee) +
                                            " dx10=" + std::to_string(dx10Clamp) + " row=" + std::to_string(row) + " col=" + std::to_string(col),
                                        Output[row * Outputs + col], expected[col], false);
                        }
                    }
                    ++checked;
                }
            }
        }
        std::printf("f32 v_mad/v_mac/v_madmk/v_madak denormal mode 1 and 2 tests passed (%u runs)\n", checked);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
