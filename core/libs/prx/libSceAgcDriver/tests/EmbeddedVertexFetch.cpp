#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Translation/EmbeddedVertexFetch.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <span>
#include <vector>

using namespace ShaderRecompiler;

namespace {

constexpr std::uint32_t AttributeTable = 0;
constexpr std::uint32_t BufferTable = 2;

std::int32_t FetchedAttribute(std::uint32_t source, std::uint32_t field) {
    const std::array<std::uint32_t, 11> code{
        0xbe9403ffu, source,
        0xbe9503ffu, field,
        0x93961514u,
        0xf4080405u, 0x2c000000u,
        0x02140b08u,
        0xe00c2000u, 0x80040b0au,
        0xbf810000u,
    };
    const auto program = RdnaInstructionDecoder{}.Decode(code);
    const auto plan = EmbeddedVertexFetchAnalyzer{}.Analyze(program, AttributeTable, BufferTable, 0, 16, 64);
    return plan.loads.size() == 1 ? plan.loads.front().attributeId : -1;
}

int Expect(const char* name, std::uint32_t source, std::uint32_t field, std::uint32_t offset) {
    const auto expected = static_cast<std::int32_t>(offset / 16u);
    const auto actual = FetchedAttribute(source, field);
    if (actual == expected) return 0;
    std::fprintf(stderr, "%s: s_bfe_u32 0x%08x, 0x%08x gives buffer slot %d, expected %d\n", name, source, field, actual, expected);
    return 1;
}

int NoCarryOffsets() {
    const std::array<std::uint32_t, 10> code{
        0x4a0a0a10u, 0x4a101011u,
        0xf4080506u, 0xfa000000u,
        0x02060b08u,
        0xbf8cc07fu,
        0xe0002000u, 0x80050a03u,
        0xbf8c3f70u, 0xbf810000u,
    };
    const auto decoded = RdnaInstructionDecoder{}.Decode(code);
    int failures = 0;
    for (const auto wave : {32u, 64u}) {
        const auto analyze = [&](const RdnaProgram& program) { return EmbeddedVertexFetchAnalyzer{}.Analyze(program, 6, 4, 8, 16, wave); };
        const auto plan = analyze(decoded);
        if (plan.loads.size() != 1 || plan.vertexOffsetSgpr != 16 || plan.instanceOffsetSgpr != 17 || plan.vertexOffsetShared || plan.instanceOffsetShared || plan.vertexIndexObserved || plan.instanceIndexObserved) {
            std::fprintf(stderr, "wave%u: no-carry offsets: loads=%zu vertex=%d instance=%d shared=%d/%d observed=%d/%d\n", wave, plan.loads.size(), plan.vertexOffsetSgpr, plan.instanceOffsetSgpr, plan.vertexOffsetShared, plan.instanceOffsetShared, plan.vertexIndexObserved, plan.instanceIndexObserved);
            ++failures;
        }
        const auto rejected = [&](const char* label, std::initializer_list<std::uint32_t> instruction) {
            std::vector<std::uint32_t> words(instruction);
            words.insert(words.end(), code.begin() + 1, code.end());
            if (analyze(RdnaInstructionDecoder{}.Decode(words)).vertexOffsetSgpr == -1) return;
            std::fprintf(stderr, "wave%u: %s was admitted as a no-carry offset\n", wave, label);
            ++failures;
        };
        rejected("VOP3 saturation", {0xd5258005u, 0x00020a10u});
        rejected("SDWA byte source", {0x4a0a0af9u, 0x06800610u});
        rejected("vector offset", {0x4a0a0b10u});
        rejected("different index source", {0x4a0a0c10u});
        rejected("non-user scalar", {0x4a0a0a1fu});
        rejected("subtraction", {0x4c0a0a10u});
        const auto prefixed = [&](std::initializer_list<std::uint32_t> prefix) {
            std::vector<std::uint32_t> words(prefix);
            words.insert(words.end(), code.begin(), code.end());
            return analyze(RdnaInstructionDecoder{}.Decode(words));
        };
        const auto expect = [&](const char* label, std::initializer_list<std::uint32_t> prefix, std::size_t loads, std::int32_t vertex, std::int32_t instance, bool vertexConflict = false) {
            const auto plan = prefixed(prefix);
            if (plan.loads.size() == loads && plan.vertexOffsetSgpr == vertex && plan.instanceOffsetSgpr == instance && plan.vertexOffsetConflict == vertexConflict) return;
            std::fprintf(stderr, "wave%u: %s: loads=%zu vertex=%d instance=%d conflict=%d, expected loads=%zu vertex=%d instance=%d conflict=%d\n", wave, label, plan.loads.size(), plan.vertexOffsetSgpr, plan.instanceOffsetSgpr, plan.vertexOffsetConflict, loads, vertex, instance, vertexConflict);
            ++failures;
        };
        expect("offset registers an earlier s_load_dwordx8 reloaded", {0xf40c0401u, 0xfa000000u}, 0, -1, -1);
        expect("an offset register an earlier s_mov_b32 overwrote", {0xbe900380u}, 0, -1, -1);
        expect("offset registers an earlier s_mov_b64 overwrote", {0xbe900480u}, 0, -1, -1);
        expect("an offset register an earlier s_cmov_b32 may have overwritten", {0xbe900580u}, 0, -1, -1);
        expect("an earlier s_movrelsd_2_b32", {0xbea84900u}, 0, -1, -1);
        expect("an offset register an earlier add's carry-out overwrote", {0xd70f1102u, 0x00020100u}, 0, -1, -1);
        expect("an earlier carry-out to s15", {0xd70f0f02u, 0x00020100u}, wave == 64u ? 0u : 1u, wave == 64u ? -1 : 16, wave == 64u ? -1 : 17);
        expect("an earlier v_readfirstlane_b32 s15", {0x7e1e0500u}, 1, 16, 17);
        expect("a second vertex add of a register written in between", {0x4a0a0a10u, 0xbe920381u, 0x4a0a0a12u}, 0, -1, -1);
        expect("a second vertex add of another untouched user register", {0x4a0a0a12u}, 1, -1, 17, true);
        expect("an earlier write to another user register", {0xbe920380u}, 1, 16, 17);
        for (const auto timer : {0xf4900400u, 0xf4940400u}) {
            std::vector<std::uint32_t> words{timer, 0x00000000u, 0x4a0a0a11u};
            words.insert(words.end(), code.begin() + 1, code.end());
            const auto timed = analyze(RdnaInstructionDecoder{}.Decode(words));
            if (timed.loads.empty() && timed.vertexOffsetSgpr == -1 && timed.instanceOffsetSgpr == -1) continue;
            std::fprintf(stderr, "wave%u: s17 offset after an earlier %s s[16:17]: loads=%zu vertex=%d instance=%d\n", wave, timer == 0xf4900400u ? "s_memtime" : "s_memrealtime", timed.loads.size(), timed.vertexOffsetSgpr, timed.instanceOffsetSgpr);
            ++failures;
        }
        auto sharedCode = std::vector<std::uint32_t>(code.begin(), code.end());
        sharedCode.insert(sharedCode.end() - 1, 0x7e080210u);
        const auto shared = analyze(RdnaInstructionDecoder{}.Decode(sharedCode));
        if (shared.vertexOffsetSgpr != 16 || !shared.vertexOffsetShared) {
            std::fprintf(stderr, "wave%u: a second reader of the offset was not marked shared\n", wave);
            ++failures;
        }
        auto observedCode = std::vector<std::uint32_t>(code.begin(), code.end());
        observedCode.insert(observedCode.begin(), 0x7e020305u);
        if (!analyze(RdnaInstructionDecoder{}.Decode(observedCode)).vertexIndexObserved) {
            std::fprintf(stderr, "wave%u: a read before the offset add was not preserved\n", wave);
            ++failures;
        }
        const auto observedAfter = [&](std::initializer_list<std::uint32_t> words, bool vertex, bool instance) {
            auto laterCode = std::vector<std::uint32_t>(code.begin(), code.end());
            laterCode.insert(laterCode.end() - 1, words);
            const auto plan = analyze(RdnaInstructionDecoder{}.Decode(laterCode));
            if (plan.vertexIndexObserved == vertex && plan.instanceIndexObserved == instance) return;
            std::fprintf(stderr, "wave%u: a later write of s16 (0x%08x): vertex observed %d instance observed %d, expected %d %d\n", wave, *words.begin(), plan.vertexIndexObserved, plan.instanceIndexObserved, vertex, instance);
            ++failures;
        };
        observedAfter({0x7e200500u}, true, false);
        observedAfter({0xd70f1002u, 0x00020100u}, true, wave == 64u);
    }
    return failures;
}

}

int main() {
    int failures = 0;
    failures += Expect("width 30 at offset 0", 0x9e000000u, 0x001e0000u, 0x1e000000u);
    failures += Expect("width 8 at offset 4", 0xfff00320u, 0x00080004u, 0x32u);
    failures += Expect("width 0", 0x00000320u, 0x00000000u, 0u);
    failures += Expect("width above 32", 0x00000320u, 0x007f0000u, 0x320u);
    failures += NoCarryOffsets();
    return failures == 0 ? 0 : 1;
}
