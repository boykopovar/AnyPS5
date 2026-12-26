#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t MaxThreads = 128;
constexpr std::uint32_t Words = 8;
constexpr std::uint32_t LdsDwords = 4096;
constexpr std::uint32_t Sign = 0x80000000u;
constexpr std::uint32_t Sentinel = 0xdeadbeefu;
enum class Pattern { Mixed, LowHalf, HighHalf, OddEnabled, ThreeEnabled };
alignas(256) std::array<std::uint32_t, MaxThreads * Words> Input{};
alignas(256) std::array<std::uint32_t, MaxThreads * Words> Output{};
bool NativeAdd64 = false;

bool HasName(std::span<const std::uint32_t> words, std::string_view name) {
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        if (count == 0u || cursor + count > words.size()) return false;
        if ((words[cursor] & 0xffffu) == 5u && count >= 3u && std::string_view(reinterpret_cast<const char*>(words.data() + cursor + 2u)) == name) return true;
        cursor += count;
    }
    return false;
}

auto Code(std::uint32_t waveSize, std::uint32_t offset, std::uint32_t destination, bool inactive, bool contended, bool allLanesInit = false) {
    const std::uint32_t saveExec = waveSize == 32u ? 0xbe943c6au : 0xbe94246au;
    const std::uint32_t restoreExec = waveSize == 32u ? 0xbefe0314u : 0xbefe0414u;
    return std::to_array<std::uint32_t>({
        0x34020085u, 0xe0381000u, 0x80000201u, 0xe0381010u, 0x80000601u, 0xbf8c3f70u,
        0x7e160304u, 0x7e180305u, 0x7e1a02ffu, Sentinel, 0x7e140280u,
        contended && !allLanesInit ? 0x7d840080u : 0x7d841480u, saveExec,
        0xd9340000u, 0x00000206u, 0xd9340008u, 0x00000806u, 0xd9340010u, 0x00000806u,
        0xbf8cc07fu, restoreExec, 0xbf8a0000u,
        NativeAdd64 ? 0xd9000000u | 0x2400u : 0xbf800000u, NativeAdd64 ? 0x00000a0au : 0xbf800000u,
        inactive ? 0x36140081u : 0x36140080u, 0x7d841480u, saveExec,
        0xd9f80000u | offset, (destination << 24u) | 0x00000b07u,
        0xbf8cc07fu, restoreExec, 0xbf8a0000u,
        0x7e280300u | destination, 0x7e2a0300u | (destination + 1u),
        0xd9d80000u, 0x16000006u, 0xd9d80008u, 0x18000006u, 0xd9d80010u, 0x1a000006u,
        0xbf8cc07fu, 0xe0781000u, 0x80011401u, 0xe0781010u, 0x80011801u, 0xbf810000u,
    });
}

bool OrderedExact(const ShaderRecompiler::SpirvTarget& target, std::uint32_t waveSize, std::uint32_t threads) {
    const std::uint32_t hostSubgroup = target.subgroupSize == 0u ? waveSize : target.subgroupSize;
    const bool halfHost = waveSize == 64u && hostSubgroup == 32u;
    const bool spannedWave = halfHost && target.spannedWaves && threads == 64u;
    const std::uint32_t laneCount = halfHost && !spannedWave ? 2u : 1u;
    const std::uint32_t hostPerWave = std::max(1u, waveSize / laneCount);
    return laneCount == 1u && hostSubgroup >= hostPerWave && hostSubgroup % hostPerWave == 0u;
}

template<typename TUse>
void Translate(std::span<const std::uint32_t> code, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target, TUse&& use, std::uint32_t threads = 0u) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const std::uint32_t workgroupThreads = threads == 0u ? waveSize : threads;
    const ShaderRecompiler::ShaderComputeStageInfo compute{{workgroupThreads, 1, 1}, LdsDwords, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    use(ShaderRecompiler::Recompile(request));
}

void Expect(std::uint32_t tid, std::uint32_t index, std::uint32_t expected) {
    const auto actual = Output[tid * Words + index];
    Require(actual == expected, "lds condxchg: lane " + std::to_string(tid) + " word " + std::to_string(index) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
}

template<typename TCheck>
void ExpectError(TCheck&& check, const std::string& reason) {
    std::string error;
    try {
        check();
    } catch (const std::exception& exception) {
        error = exception.what();
    }
    Require(error.find(reason) != std::string::npos, "lds condxchg: expected \"" + reason + "\", got \"" + error + "\"");
}

std::vector<std::uint32_t> BranchCode(std::uint32_t waveSize, std::uint32_t offset, std::uint32_t destination) {
    const std::uint32_t saveExec = waveSize == 32u ? 0xbe943c6au : 0xbe94246au;
    const std::uint32_t restoreExec = waveSize == 32u ? 0xbefe0314u : 0xbefe0414u;
    std::vector<std::uint32_t> words{
        0x34020085u, 0xe0381000u, 0x80000201u, 0xe0381010u, 0x80000601u, 0xbf8c3f70u,
        0x7e160304u, 0x7e180305u, 0x7e1a02ffu, Sentinel, 0x7e140280u,
        0x7d841480u, saveExec,
        0xd9340000u, 0x00000206u, 0xd9340008u, 0x00000806u, 0xd9340010u, 0x00000806u,
        0xbf8cc07fu, restoreExec, 0xbf8a0000u,
        0x7e140280u, 0x7d841480u, saveExec,
        0x36140088u, 0x7da41480u,
    };
    const std::uint32_t branch = static_cast<std::uint32_t>(words.size());
    words.push_back(0u);
    words.push_back(0xd9f80000u | offset);
    words.push_back((destination << 24u) | 0x00000b07u);
    words.push_back(0xbf8cc07fu);
    const std::uint32_t target = static_cast<std::uint32_t>(words.size());
    words.push_back(restoreExec);
    words.push_back(0xbf8a0000u);
    words.push_back(0x7e280300u | destination);
    words.push_back(0x7e2a0300u | (destination + 1u));
    words.push_back(0xd9d80000u);
    words.push_back(0x16000006u);
    words.push_back(0xd9d80008u);
    words.push_back(0x18000006u);
    words.push_back(0xd9d80010u);
    words.push_back(0x1a000006u);
    words.push_back(0xbf8cc07fu);
    words.push_back(0xe0781000u);
    words.push_back(0x80011401u);
    words.push_back(0xe0781010u);
    words.push_back(0x80011801u);
    words.push_back(0xbf810000u);
    words[branch] = 0xbf880000u | (target - branch - 1u);
    return words;
}

void RunBranch(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    const bool ordered = OrderedExact(target, 32u, 128u);
    constexpr std::uint32_t waveSize = 32u;
    constexpr std::uint32_t threads = 128u;
    constexpr std::uint32_t offset = 0x120u;
    for (std::uint32_t tid = 0u; tid < threads; ++tid) {
        auto* in = &Input[tid * Words];
        const std::uint32_t wave = tid / waveSize;
        const std::uint32_t lane = tid % waveSize;
        const std::uint32_t base = wave * 0x400u;
        in[0] = 0xffffffffu;
        in[1] = 0xfffffffeu;
        const bool signedData = lane < 16u || lane >= 24u;
        in[2] = signedData ? Sign | (lane + 1u) : lane + 1u;
        in[3] = signedData ? Sign | (lane + 1u) : lane + 1u;
        in[4] = base;
        in[5] = base - offset;
        in[6] = 0xa5a5a5a5u;
        in[7] = 0x5a5a5a5au;
    }
    Output.fill(Sentinel);
    auto code = BranchCode(waveSize, offset, 12u);
    Translate(code, waveSize, target, [&](const auto& result) {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    }, threads);
    for (std::uint32_t tid = 0u; tid < threads; ++tid) {
        const std::uint32_t lane = tid % waveSize;
        const auto* in = &Input[tid * Words];
        if (ordered) {
            if (lane < 8u) {
                Expect(tid, 0u, lane == 0u ? in[0] : lane);
                Expect(tid, 1u, lane == 0u ? in[1] : lane);
            } else if (lane < 16u || lane >= 24u) {
                Expect(tid, 0u, in[3]);
                Expect(tid, 1u, Sentinel);
            } else {
                Expect(tid, 0u, 8u);
                Expect(tid, 1u, 8u);
            }
            Expect(tid, 2u, 8u);
            Expect(tid, 3u, 8u);
        } else if (lane < 8u || (lane >= 16u && lane < 24u)) {
            Require(Output[tid * Words + 1u] != Sentinel, "lds condxchg: branching lane did not exchange");
        } else {
            Expect(tid, 0u, in[3]);
            Expect(tid, 1u, Sentinel);
        }
        for (std::uint32_t index = 4u; index < Words; ++index) Expect(tid, index, in[6u + index % 2u]);
    }
}

void CheckRejections(AgcDriver::VulkanDevice& device) {
    const auto translate = [&](std::span<const std::uint32_t> code) { Translate(code, 32u, device.Target(), [](const auto&) {}); };
    constexpr std::array<std::uint32_t, 3> boundary{0xd9f80000u, 0xfe00fe00u, 0xbf810000u};
    translate(boundary);
    ExpectError([&] { translate(std::span(boundary).first(1u)); }, "truncated DS instruction");
    constexpr std::array<std::uint32_t, 3> sourceOverflow{0xd9f80000u, 0x0200ff00u, 0xbf810000u};
    constexpr std::array<std::uint32_t, 3> destinationOverflow{0xd9f80000u, 0xff000400u, 0xbf810000u};
    constexpr std::array<std::uint32_t, 3> gds{0xd9fa0000u, 0x02000400u, 0xbf810000u};
    ExpectError([&] { translate(sourceOverflow); }, "DS conditional exchange source register range overflow");
    ExpectError([&] { translate(destinationOverflow); }, "DS conditional exchange destination register range overflow");
    translate(gds);
}

void Fill(std::uint32_t threads, std::uint32_t offset, bool contended) {
    for (std::uint32_t tid = 0u; tid < threads; ++tid) {
        auto* in = &Input[tid * Words];
        const auto seed = (tid + 1u) * 0x9e3779b97f4a7c15ull;
        in[0] = contended ? 0xffffffffu : static_cast<std::uint32_t>(seed);
        in[1] = contended ? 0xfffffffeu : static_cast<std::uint32_t>(seed >> 32u);
        in[2] = contended ? Sign | (tid + 1u) : ((tid & 1u) != 0u ? Sign : 0u) | ((tid / 4u) % 2u != 0u ? 0x7fffffffu : 0u);
        in[3] = contended ? Sign | (tid + 1u) : ((tid & 2u) != 0u ? Sign : 0u) | ((tid / 8u) % 2u != 0u ? 0x13579bdfu : 0u);
        const bool outOfRange = !contended && ((tid & 8u) == 0u || offset >= LdsDwords * 4u);
        in[4] = contended ? 0u : outOfRange ? tid * 32u : LdsDwords * 4u - 24u - tid * 32u;
        in[5] = in[4] + (outOfRange ? 0x10000u : 0u) - offset;
        in[6] = 0xa5a5a5a5u;
        in[7] = 0x5a5a5a5au;
    }
}

void FillPattern(std::uint32_t threads, std::uint32_t offset, Pattern pattern) {
    for (std::uint32_t tid = 0u; tid < threads; ++tid) {
        auto* in = &Input[tid * Words];
        in[0] = 0x13579bdfu;
        in[1] = 0x2468ace0u;
        switch (pattern) {
        case Pattern::Mixed:
            in[2] = ((tid & 1u) == 0u ? Sign : 0u) | (0x100u + tid);
            in[3] = ((tid & 1u) == 0u ? Sign : 0u) | (0x200u + tid);
            break;
        case Pattern::LowHalf:
            in[2] = Sign | (0x100u + tid);
            in[3] = 0x200u + tid;
            break;
        case Pattern::HighHalf:
            in[2] = 0x100u + tid;
            in[3] = Sign | (0x200u + tid);
            break;
        case Pattern::OddEnabled:
            in[2] = ((tid & 1u) != 0u ? Sign : 0u) | (0x100u + tid);
            in[3] = ((tid & 1u) != 0u ? Sign : 0u) | (0x200u + tid);
            break;
        case Pattern::ThreeEnabled: {
            const bool enabled = tid >= 1u && tid <= 3u;
            in[2] = (enabled ? Sign : 0u) | (0x100u + tid);
            in[3] = (enabled ? Sign : 0u) | (0x200u + tid);
            break;
        }
        }
        in[4] = 0u;
        in[5] = 0u - offset;
        in[6] = 0xa5a5a5a5u;
        in[7] = 0x5a5a5a5au;
    }
}

void CheckPattern(std::uint32_t threads, bool ordered) {
    if (ordered) {
        std::array<std::uint32_t, 2> state{0x13579bdfu, 0x2468ace0u};
        for (std::uint32_t tid = 0u; tid < threads; ++tid) {
            const auto* in = &Input[tid * Words];
            Expect(tid, 0u, state[0]);
            Expect(tid, 1u, state[1]);
            if ((in[2] & Sign) != 0u) state[0] = in[2] & ~Sign;
            if ((in[3] & Sign) != 0u) state[1] = in[3] & ~Sign;
        }
        for (std::uint32_t tid = 0u; tid < threads; ++tid) {
            const auto* in = &Input[tid * Words];
            Expect(tid, 2u, state[0]);
            Expect(tid, 3u, state[1]);
            for (std::uint32_t index = 4u; index < Words; ++index) Expect(tid, index, in[6u + index % 2u]);
        }
        return;
    }
    for (std::uint32_t word = 0u; word < 2u; ++word) {
        const std::uint32_t initial = Input[word];
        std::vector<std::uint32_t> sources;
        for (std::uint32_t tid = 0u; tid < threads; ++tid) {
            const auto mask = Input[tid * Words + 2u + word];
            if ((mask & Sign) != 0u) sources.push_back(mask & ~Sign);
        }
        const auto legal = [&](std::uint32_t value) {
            return value == initial || std::find(sources.begin(), sources.end(), value) != sources.end();
        };
        const std::uint32_t finalValue = Output[2u + word];
        Require(legal(finalValue), "lds condxchg: pattern final dword is not a written value");
        std::vector<std::uint32_t> returned;
        for (std::uint32_t tid = 0u; tid < threads; ++tid) {
            Expect(tid, 2u + word, finalValue);
            const auto old = Output[tid * Words + word];
            Require(legal(old), "lds condxchg: pattern returned dword is not a written value");
            returned.push_back(old);
        }
        Require(std::find(returned.begin(), returned.end(), initial) != returned.end(), "lds condxchg: pattern lost the initial dword");
        for (const auto source : sources) {
            if (source != finalValue) Require(std::find(returned.begin(), returned.end(), source) != returned.end(), "lds condxchg: pattern lost an exchanged dword");
        }
    }
    for (std::uint32_t tid = 0u; tid < threads; ++tid) {
        const auto* in = &Input[tid * Words];
        for (std::uint32_t index = 4u; index < Words; ++index) Expect(tid, index, in[6u + index % 2u]);
    }
}

void CheckContention(std::uint32_t threads, bool ordered) {
    for (std::uint32_t word = 0u; word < 2u; ++word) {
        const auto finalValue = Output[2u + word];
        Require(finalValue >= 1u && finalValue <= threads, "lds condxchg: invalid final contended dword");
        std::array<bool, MaxThreads + 1u> seen{};
        for (std::uint32_t tid = 0u; tid < threads; ++tid) {
            Expect(tid, 2u + word, finalValue);
            const auto old = Output[tid * Words + word];
            const auto index = old == Input[word] ? 0u : old;
            Require(index <= threads && index != tid + 1u && !seen[index], "lds condxchg: invalid or duplicate returned contended dword");
            seen[index] = true;
            if (ordered) Expect(tid, word, tid == 0u ? Input[word] : tid);
        }
        Require(seen[0] && !seen[finalValue], "lds condxchg: contended dword returns lost an exchange");
        if (ordered) Expect(0u, 2u + word, threads);
    }
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target, std::uint32_t offset, std::uint32_t destination, bool inactive, bool contended) {
    Fill(waveSize, offset, contended);
    Output.fill(Sentinel);
    alignas(256) const auto code = Code(waveSize, offset, destination, inactive, contended);
    Translate(code, waveSize, target, [&](const auto& result) {
        if (NativeAdd64 && target.sharedInt64Atomics) Require(HasName(result.spirv.Words(), "lds_u64"), "the ordered exchange next to a 64-bit LDS atomic did not use the native 64-bit LDS variable");
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    });
    for (std::uint32_t tid = 0u; tid < waveSize; ++tid) {
        const auto* in = &Input[tid * Words];
        if (!contended) {
            const bool active = !inactive || tid % 2u == 0u;
            const bool inBounds = in[5] + offset < LdsDwords * 4u;
            Expect(tid, 0u, active ? inBounds ? in[0] : 0u : destination == 12u ? in[3] : in[5]);
            Expect(tid, 1u, active ? inBounds ? in[1] : 0u : destination == 12u ? Sentinel : in[6]);
            Expect(tid, 2u, active && inBounds && (in[2] & Sign) != 0u ? in[2] & ~Sign : in[0]);
            Expect(tid, 3u, active && inBounds && (in[3] & Sign) != 0u ? in[3] & ~Sign : in[1]);
        }
        for (std::uint32_t index = 4u; index < Words; ++index) Expect(tid, index, in[6u + index % 2u]);
    }
    if (contended) CheckContention(waveSize, OrderedExact(target, waveSize, waveSize));
}

void RunPattern(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target, Pattern pattern) {
    constexpr std::uint32_t offset = 0x120u;
    FillPattern(waveSize, offset, pattern);
    Output.fill(Sentinel);
    alignas(256) const auto code = Code(waveSize, offset, 12u, false, true);
    Translate(code, waveSize, target, [&](const auto& result) {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    });
    CheckPattern(waveSize, OrderedExact(target, waveSize, waveSize));
}

void FillWaveContended(std::uint32_t threads, std::uint32_t waveSize, std::uint32_t offset) {
    for (std::uint32_t tid = 0u; tid < threads; ++tid) {
        auto* in = &Input[tid * Words];
        const std::uint32_t wave = tid / waveSize;
        const std::uint32_t lane = tid % waveSize;
        const std::uint32_t base = wave * 0x400u;
        in[0] = 0xffffffffu;
        in[1] = 0xfffffffeu;
        in[2] = Sign | (lane + 1u);
        in[3] = Sign | (lane + 1u);
        in[4] = base;
        in[5] = base - offset;
        in[6] = 0xa5a5a5a5u;
        in[7] = 0x5a5a5a5au;
    }
}

void CheckWaveContended(std::uint32_t threads, std::uint32_t waveSize, bool ordered) {
    const std::uint32_t waves = (threads + waveSize - 1u) / waveSize;
    for (std::uint32_t wave = 0u; wave < waves; ++wave) {
        const std::uint32_t present = std::min(waveSize, threads - wave * waveSize);
        for (std::uint32_t word = 0u; word < 2u; ++word) {
            const std::uint32_t initial = word == 0u ? 0xffffffffu : 0xfffffffeu;
            if (ordered) {
                for (std::uint32_t lane = 0u; lane < present; ++lane) {
                    const std::uint32_t tid = wave * waveSize + lane;
                    Expect(tid, 2u + word, present);
                    Expect(tid, word, lane == 0u ? initial : lane);
                }
            } else {
                std::array<bool, MaxThreads + 2u> seen{};
                for (std::uint32_t lane = 0u; lane < present; ++lane) {
                    const std::uint32_t tid = wave * waveSize + lane;
                    const auto old = Output[tid * Words + word];
                    const auto index = old == initial ? 0u : old;
                    Require(index <= present && !seen[index], "lds condxchg: invalid or duplicate returned contended dword");
                    seen[index] = true;
                }
                Require(seen[0], "lds condxchg: contended dword returns lost an exchange");
                std::uint32_t missing = 0u;
                std::uint32_t missingCount = 0u;
                for (std::uint32_t value = 1u; value <= present; ++value) {
                    if (!seen[value]) {
                        missing = value;
                        ++missingCount;
                    }
                }
                Require(missingCount == 1u && missing >= 1u, "lds condxchg: contended dword returns lost an exchange");
                for (std::uint32_t lane = 0u; lane < present; ++lane) {
                    const std::uint32_t tid = wave * waveSize + lane;
                    const auto readback = Output[tid * Words + 2u + word];
                    Require(readback >= 1u && readback <= present, "lds condxchg: invalid final contended dword");
                }
            }
        }
        for (std::uint32_t lane = 0u; lane < present; ++lane) {
            const std::uint32_t tid = wave * waveSize + lane;
            for (std::uint32_t index = 4u; index < Words; ++index) Expect(tid, index, Input[tid * Words + 6u + index % 2u]);
        }
    }
}

void RunPackedWaves(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    if (target.subgroupSize != 32u) return;
    constexpr std::uint32_t waveSize = 64u;
    constexpr std::uint32_t threads = 128u;
    constexpr std::uint32_t offset = 0x120u;
    for (std::uint32_t tid = 0u; tid < threads; ++tid) {
        auto* in = &Input[tid * Words];
        const std::uint32_t wave = tid / waveSize;
        const std::uint32_t lane = tid % waveSize;
        const std::uint32_t base = wave * 0x400u;
        const bool enabled = wave == 0u || lane == 63u;
        const std::uint32_t value = (wave == 0u ? 0x1000u : 0x2000u) + lane;
        in[0] = 0xffffffffu;
        in[1] = 0xfffffffeu;
        in[2] = enabled ? Sign | value : 0u;
        in[3] = enabled ? Sign | value : 0u;
        in[4] = base;
        in[5] = base - offset;
        in[6] = 0xa5a5a5a5u;
        in[7] = 0x5a5a5a5au;
    }
    Output.fill(Sentinel);
    alignas(256) const auto code = Code(waveSize, offset, 12u, false, true, true);
    Translate(code, waveSize, target, [&](const auto& result) {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    }, threads);
    for (std::uint32_t wave = 0u; wave < 2u; ++wave) {
        for (std::uint32_t word = 0u; word < 2u; ++word) {
            const std::uint32_t initial = word == 0u ? 0xffffffffu : 0xfffffffeu;
            const std::uint32_t base = wave == 0u ? 0x1000u : 0x2000u;
            const auto legalOld = [&](std::uint32_t value) {
                if (value == initial) return true;
                if (wave == 1u) return value == base + 63u;
                return value >= base && value <= base + 63u;
            };
            const auto legalFinal = [&](std::uint32_t value) {
                if (wave == 1u) return value == base + 63u;
                return value >= base && value <= base + 63u;
            };
            std::array<bool, 65> seen{};
            for (std::uint32_t lane = 0u; lane < waveSize; ++lane) {
                const std::uint32_t tid = wave * waveSize + lane;
                const auto old = Output[tid * Words + word];
                Require(legalOld(old), "lds condxchg: packed wave returned another wave's data");
                const auto readback = Output[tid * Words + 2u + word];
                Require(legalFinal(readback), "lds condxchg: packed wave final value left its wave");
                if (wave == 0u) {
                    const std::uint32_t index = old == initial ? 0u : old - base + 1u;
                    Require(index <= waveSize && !seen[index], "lds condxchg: packed wave lost or duplicated a dword");
                    seen[index] = true;
                }
            }
            if (wave == 0u) {
                Require(seen[0], "lds condxchg: packed wave returned no initial dword");
                std::uint32_t missing = 0u;
                std::uint32_t missingCount = 0u;
                for (std::uint32_t index = 1u; index <= waveSize; ++index) {
                    if (!seen[index]) {
                        missing = base + index - 1u;
                        ++missingCount;
                    }
                }
                Require(missingCount == 1u, "lds condxchg: packed wave lost an exchanged dword");
                for (std::uint32_t lane = 0u; lane < waveSize; ++lane) {
                    const std::uint32_t tid = wave * waveSize + lane;
                    Require(Output[tid * Words + 2u + word] == missing, "lds condxchg: packed wave final dword is not the lost value");
                }
            } else {
                const std::uint32_t writer = wave * waveSize + 63u;
                Require(Output[writer * Words + word] == initial, "lds condxchg: packed wave writer lost the initial dword");
                for (std::uint32_t lane = 0u; lane < waveSize; ++lane) {
                    const std::uint32_t tid = wave * waveSize + lane;
                    Require(Output[tid * Words + 2u + word] == base + 63u, "lds condxchg: packed wave lost the written dword");
                }
            }
        }
    }
    for (std::uint32_t tid = 0u; tid < threads; ++tid) {
        const auto* in = &Input[tid * Words];
        for (std::uint32_t index = 4u; index < Words; ++index) Expect(tid, index, in[6u + index % 2u]);
    }
}

void RunWaveContention(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, std::uint32_t threads, const ShaderRecompiler::SpirvTarget& target) {
    constexpr std::uint32_t offset = 0x120u;
    FillWaveContended(threads, waveSize, offset);
    Output.fill(Sentinel);
    alignas(256) const auto code = Code(waveSize, offset, 12u, false, true, true);
    Translate(code, waveSize, target, [&](const auto& result) {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    }, threads);
    CheckWaveContended(threads, waveSize, OrderedExact(target, waveSize, threads));
}

std::vector<std::uint32_t> LoopCode(std::uint32_t waveSize, std::uint32_t offset, std::uint32_t destination, std::uint32_t iterations) {
    const std::uint32_t saveExec = waveSize == 32u ? 0xbe943c6au : 0xbe94246au;
    const std::uint32_t restoreExec = waveSize == 32u ? 0xbefe0314u : 0xbefe0414u;
    std::vector<std::uint32_t> words{
        0x34020085u, 0xe0381000u, 0x80000201u, 0xe0381010u, 0x80000601u, 0xbf8c3f70u,
        0x7e160304u, 0x7e180305u, 0x7e1a02ffu, Sentinel, 0x7e140280u,
        0x7d841480u, saveExec,
        0xd9340000u, 0x00000206u, 0xd9340008u, 0x00000806u, 0xd9340010u, 0x00000806u,
        0xbf8cc07fu, restoreExec, 0xbf8a0000u,
        0x7e1c0304u, 0x7e1e0305u,
        0xbe8a0380u,
    };
    const std::uint32_t loopLabel = static_cast<std::uint32_t>(words.size());
    words.insert(words.end(), {
        0x7e16030eu, 0x7e18030fu, 0x7e140280u, 0x7d841480u, saveExec,
        0xd9f80000u | offset, (destination << 24u) | 0x00000b07u,
        0xbf8cc07fu, restoreExec, 0xbf8a0000u,
        0x800a810au,
        0xbf0aff0au, iterations,
    });
    const std::uint32_t branchWord = static_cast<std::uint32_t>(words.size());
    const auto delta = static_cast<std::int64_t>(loopLabel) - static_cast<std::int64_t>(branchWord + 1u);
    const auto immediate = static_cast<std::uint32_t>(static_cast<std::int16_t>(delta)) & 0xffffu;
    words.push_back(0xbf850000u | immediate);
    words.insert(words.end(), {
        0x7e280300u | destination, 0x7e2a0300u | (destination + 1u),
        0xd9d80000u, 0x16000006u, 0xd9d80008u, 0x18000006u, 0xd9d80010u, 0x1a000006u,
        0xbf8cc07fu, 0xe0781000u, 0x80011401u, 0xe0781010u, 0x80011801u, 0xbf810000u,
    });
    return words;
}

void RunLoop(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target, std::uint32_t iterations) {
    constexpr std::uint32_t offset = 0x120u;
    Fill(waveSize, offset, true);
    Output.fill(Sentinel);
    alignas(256) const auto code = LoopCode(waveSize, offset, 12u, iterations);
    Translate(code, waveSize, target, [&](const auto& result) {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    });
    const bool ordered = OrderedExact(target, waveSize, waveSize);
    for (std::uint32_t tid = 0u; tid < waveSize; ++tid) {
        for (std::uint32_t word = 0u; word < 2u; ++word) {
            if (ordered) {
                Expect(tid, 2u + word, waveSize);
                Expect(tid, word, tid == 0u ? waveSize : tid);
            } else {
                const auto finalValue = Output[2u + word];
                Require(finalValue >= 1u && finalValue <= waveSize, "lds condxchg: invalid loop final dword");
                Expect(tid, 2u + word, finalValue);
                const auto old = Output[tid * Words + word];
                Require(old >= 1u && old <= waveSize, "lds condxchg: invalid loop returned dword");
            }
        }
        for (std::uint32_t index = 4u; index < Words; ++index) Expect(tid, index, Input[tid * Words + 6u + index % 2u]);
    }
}

void CheckExecution(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target) {
    for (const auto offset : {0u, 0x120u, 0xfff8u}) Run(device, waveSize, target, offset, 12u, false, false);
    Run(device, waveSize, target, 0x120u, 12u, true, false);
    Run(device, waveSize, target, 0xfff8u, 7u, true, false);
    Run(device, waveSize, target, 0x120u, 12u, false, true);
    for (const auto pattern : {Pattern::Mixed, Pattern::LowHalf, Pattern::HighHalf, Pattern::OddEnabled, Pattern::ThreeEnabled}) RunPattern(device, waveSize, target, pattern);
    RunWaveContention(device, waveSize, 48u, target);
    RunWaveContention(device, waveSize, waveSize * 2u, target);
    RunLoop(device, waveSize, target, 3u);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        CheckRejections(*device);
        RunBranch(*device, device->Target());
        RunPackedWaves(*device, device->ComputeTarget(32u));
        CheckExecution(*device, 32u, device->Target());
        CheckExecution(*device, 64u, device->Target());
        CheckExecution(*device, 64u, device->ComputeTarget(32u));
        if (device->Target().sharedInt64Atomics) {
            NativeAdd64 = true;
            CheckExecution(*device, 32u, device->Target());
            CheckExecution(*device, 64u, device->Target());
            NativeAdd64 = false;
        }
        std::puts("lds condxchg tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
