#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawRegisterKey.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <tuple>
#include <type_traits>

namespace AgcDriver::DriverDetail {
struct DriverTestAccess {
    static bool SameDecode(const DrawDecode& a, const DrawDecode& b) { return Driver::sameDecode(a, b); }
};
}

using namespace AgcDriver;
using namespace AgcDriver::DriverDetail;

namespace {

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint64_t baselineRegisterStateKey(const QueueState& queue, bool allUserWords = false) {
    std::uint64_t key = 0xcbf29ce484222325ull;
    const auto mix = [&](std::uint64_t value) {
        key ^= value;
        key *= 0x100000001b3ull;
    };
    const auto userEnd = [&](std::uint32_t base, std::uint32_t limit) {
        if (allUserWords) return base + limit;
        const auto resources = queue.shader.find(base - 1);
        if (resources == queue.shader.end()) return base;
        const auto count = ((resources->second >> 1u) & 0x1fu) | (((resources->second >> 27u) & 1u) << 5u);
        return base + std::min(count, limit);
    };
    const std::array<std::array<std::uint32_t, 3>, 4> users{{{0x00cu, userEnd(0x00cu, 32u), 32u}, {0x04cu, userEnd(0x04cu, 16u), 16u}, {0x08cu, userEnd(0x08cu, 32u), 32u}, {0x10cu, userEnd(0x10cu, 32u), 32u}}};
    const auto unread = [&](std::uint32_t offset) {
        return std::any_of(users.begin(), users.end(), [&](const auto& user) { return offset >= user[1] && offset < user[0] + user[2]; });
    };
    for (const auto& range : Graphics::DrawKeyRegisters) {
        const auto& bank = range.bank == Graphics::RegisterBank::Context ? queue.context : range.bank == Graphics::RegisterBank::Shader ? queue.shader : queue.userConfig;
        mix((static_cast<std::uint64_t>(range.bank) << 32u) | range.first);
        const auto end = range.first + range.count;
        const bool shader = range.bank == Graphics::RegisterBank::Shader;
        for (auto it = bank.lower_bound(range.first); it != bank.end() && it->first < end; ++it) {
            if (shader && unread(it->first)) continue;
            mix(it->first);
            mix(it->second);
        }
    }
    return key;
}

void testFingerprints() {
    static_assert(!std::is_convertible_v<Registers::Reference, std::uint32_t&>);
    std::mt19937 random(42);
    QueueState queue;
    RegisterStateKeyParts parts;
    const auto initialKey = RegisterStateKey(queue, false, true, nullptr, &parts);
    const auto initialParts = parts;
    queue.context[0x000] = 1;
    check(RegisterStateKey(queue, false, true, nullptr, &parts) != initialKey, "stable register mutation did not change the key");
    check(parts.userDataRegisters == initialParts.userDataRegisters && parts.auxiliaryRegisters == initialParts.auxiliaryRegisters, "stable register change altered a dynamic-register fingerprint");
    check(parts.stableRegisters != initialParts.stableRegisters, "stable register change was not attributed");
    queue = QueueState{};
    queue.shader[0x00b] = 2;
    queue.shader[0x00c] = 1;
    const auto beforeRuntimeKey = RegisterStateKey(queue, false, true, nullptr, &parts);
    const auto beforeRuntimeMutation = parts;
    queue.shader[0x00c] = 2;
    check(RegisterStateKey(queue, false, true, nullptr, &parts) != beforeRuntimeKey, "runtime-register mutation did not change the key");
    check(parts.userDataRegisters != beforeRuntimeMutation.userDataRegisters && parts.auxiliaryRegisters == beforeRuntimeMutation.auxiliaryRegisters && parts.stableRegisters == beforeRuntimeMutation.stableRegisters, "user-data register change was not isolated");
    queue = QueueState{};
    queue.shader[0x14b] = 0x1fu << 1u | 1u << 27u;
    for (std::uint32_t offset = 0x14cu; offset < 0x16cu; ++offset) {
        const auto beforeLocalKey = RegisterStateKey(queue, false, true, nullptr, &parts);
        const auto beforeLocal = parts;
        queue.shader[offset] = offset;
        check(RegisterStateKey(queue, false, true, nullptr, &parts) != beforeLocalKey, "a GCN local-stage user data word change did not change the draw register key");
        check(parts.stableRegisters != beforeLocal.stableRegisters, "a GCN local-stage user data word change was not attributed to the stable registers");
    }
    queue = QueueState{};
    for (const auto& [offset, first, second, message] : {
             std::tuple{0x2d3u, 64u, 32u, "a changed GE_NGG_SUBGRP_CNTL kept the draw key"},
             std::tuple{0x280u, 0x00080008u, 0x00200020u, "a changed PA_SU_POINT_SIZE kept the draw key"},
             std::tuple{0x281u, 0xffff0000u, 0x00100004u, "a changed PA_SU_POINT_MINMAX kept the draw key"},
             std::tuple{0x1b5u, 0x4869u, 0x486bu, "a changed SPI_INTERP_CONTROL_0 kept the draw key"},
         }) {
        queue.context[offset] = first;
        const auto before = RegisterStateKey(queue);
        queue.context[offset] = second;
        check(RegisterStateKey(queue) != before, message);
        queue = QueueState{};
    }
    auto reference = baselineRegisterStateKey(queue);
    auto tracked = RegisterStateKey(queue);
    const auto compare = [&] {
        const auto expected = baselineRegisterStateKey(queue);
        const auto actual = RegisterStateKey(queue);
        check(actual == RegisterStateKey(queue, false, false), "incremental fingerprint missed a mutation");
        check(RegisterStateKey(queue, true) == RegisterStateKey(queue, true, false), "all-user fingerprint missed a mutation");
        check((expected == reference) == (actual == tracked), "exact key changed its dependency set");
        reference = expected;
        tracked = actual;
    };
    for (const auto& range : Graphics::DrawKeyRegisters) {
        auto& bank = range.bank == Graphics::RegisterBank::Context ? queue.context : range.bank == Graphics::RegisterBank::Shader ? queue.shader : queue.userConfig;
        for (auto offset = range.first; offset < range.first + range.count; ++offset) {
            bank.erase(offset); compare();
            bank.emplace(offset, 0); compare();
            bank.insert_or_assign(offset, 0); compare();
            bank[offset] = random(); compare();
            bank.at(offset) ^= 1; compare();
        }
    }
    for (std::uint32_t i = 0; i < 30000; ++i) {
        auto& bank = i % 3 == 0 ? queue.context : i % 3 == 1 ? queue.shader : queue.userConfig;
        const auto offset = random() % 0x500;
        switch (i % 11) {
            case 0: bank.erase(offset); break;
            case 1: bank.emplace(offset, random()); break;
            case 2: bank[offset] |= random(); break;
            case 3: bank[offset] &= random(); break;
            case 6: bank[offset] += random(); break;
            case 4: {
                auto retained = bank[offset];
                bank.insert_or_assign(0x1000, random());
                compare();
                retained = random();
                break;
            }
            case 5: {
                auto copy = bank;
                copy.insert_or_assign(offset, random());
                compare();
                bank = copy;
                break;
            }
            default: bank.insert_or_assign(offset, random()); break;
        }
        compare();
    }
    queue.shader[0x8b] = 0; compare();
    queue.shader[0x8c] = random(); compare();
    queue.shader[0x8b] = 2; compare();
    queue.shader[0x8b] = 1u << 27u; compare();
    queue.shader.erase(0x8b); compare();
    queue.savedContext = queue.context;
    queue.ClearContext(); compare();
    queue.context = *queue.savedContext; compare();
    auto moved = std::move(queue.context);
    check(queue.context.empty(), "moved register bank retained its population");
    queue.context.emplace(0x200, 1); compare();
    queue.context = std::move(moved); compare();
    queue.context = queue.context; compare();
    queue.context.clear(); compare();
    queue.context.emplace(0x200, 0); compare();
    queue = QueueState{}; compare();
    Registers registers{{0, 7}, {64, 9}};
    auto low = std::make_shared<const Registers::Mask>(std::vector<std::uint64_t>{1});
    auto high = std::make_shared<const Registers::Mask>(std::vector<std::uint64_t>{0, 1});
    const auto lowHash = registers.Fingerprint(low);
    check(registers.Fingerprint(high) != lowHash && registers.Fingerprint(low) == lowHash, "projection switch reused another mask's hash");
    registers[64] = 8;
    check(registers.Fingerprint(low) == lowHash && registers.Fingerprint(high) == registers.RecomputeFingerprint(*high), "projection switch lost a masked write");
}

void testDecodeComparison() {
    DrawDecode decode{};
    decode.state.depth.emplace();
    decode.state.colors.emplace_back();
    check(DriverTestAccess::SameDecode(decode, decode), "a decode differed from itself");
    const auto differs = [&](auto&& change, const char* message) {
        auto changed = decode;
        change(changed.state);
        check(!DriverTestAccess::SameDecode(decode, changed), message);
    };
    differs([](Graphics::State& state) { state.depthWrite = true; }, "two decodes that differ in the depth write compared equal");
    differs([](Graphics::State& state) { state.depth->clearDepth = 1.0f; }, "two decodes that differ in the depth clear value compared equal");
    differs([](Graphics::State& state) { state.stencilBack.reference = 1; }, "two decodes that differ in the stencil reference compared equal");
    differs([](Graphics::State& state) { state.colors.front().mip = 1; }, "two decodes that differ in the color target's mip level compared equal");
    differs([](Graphics::State& state) { state.colors.front().cmaskSlice = 1; }, "two decodes that differ in the color target's CMASK slice compared equal");
    differs([](Graphics::State& state) { state.colors.front().cmaskSliceBytes = 256; }, "two decodes that differ in the size of the color target's CMASK slice compared equal");
    differs([](Graphics::State& state) { state.depthBiasUnits = Graphics::DepthBiasUnits::Float; }, "two decodes that differ in the units of the depth bias compared equal");
    differs([](Graphics::State& state) { state.pointSize = 4.0f; }, "two decodes that differ in the point size compared equal");
    differs([](Graphics::State& state) { state.renderLayers = 2; }, "two decodes that differ in the layer count compared equal");
    differs([](Graphics::State& state) { state.stencilOperandExported = true; }, "two decodes that differ in the exported stencil operand compared equal");
    auto combined = decode;
    combined.pixel.stencilOperationValueCombines = true;
    check(!DriverTestAccess::SameDecode(decode, combined), "two decodes that differ in how the stencil takes the exported operation value compared equal");
}

void testShaderSetKey() {
    QueueState queue;
    queue.shader[0x008] = 1;
    queue.shader[0x009] = 0;
    ShaderRegistry first;
    ShaderRegistry second;
    first[0x100].push_back(std::make_shared<ShaderSnapshot>());
    second[0x100].push_back(std::make_shared<ShaderSnapshot>());
    check(DrawShaderSetKey(queue, first) != DrawShaderSetKey(queue, second), "different shader snapshots shared a shader-set key");
}


}

int main() {
    try {
        testFingerprints();
        testDecodeComparison();
        testShaderSetKey();
        std::puts("Register fingerprint dependencies and mutations passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
