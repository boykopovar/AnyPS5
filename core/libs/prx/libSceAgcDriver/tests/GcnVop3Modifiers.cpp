#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <span>

using namespace ShaderRecompiler;

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", what);
    ++failures;
}

struct Modifiers {
    std::uint32_t absolute = 0;
    bool clamp = false;
    std::uint32_t outputModifier = 0;
    std::uint32_t negate = 0;
};

RdnaInstruction DecodeVop3(std::uint32_t op, const Modifiers& modifiers) {
    const std::array<std::uint32_t, 3> words{
        (0x34u << 26u) | (op << 17u) | ((modifiers.clamp ? 1u : 0u) << 11u) | (modifiers.absolute << 8u) | 1u,
        (256u + 2u) | ((256u + 3u) << 9u) | ((256u + 4u) << 18u) | (modifiers.outputModifier << 27u) | (modifiers.negate << 29u),
        0xbf810000u,
    };
    return DecodeGcnInstruction(0u, words, 0u);
}

void ClampMovesToTheRdnaBit() {
    const auto plain = DecodeVop3(0x141u, {});
    Check(plain.op == RdnaOpcode::VMadF32 && plain.wordCount == 2u, "GCN VOP3 v_mad_f32 did not decode as a two-word v_mad_f32");
    Check(!plain.destination.clamp, "v_mad_f32 without the clamp bit was decoded as clamped");
    const auto clamped = DecodeVop3(0x141u, {.clamp = true});
    Check(clamped.destination.clamp, "v_mad_f32 lost the clamp bit (GCN bit 11, RDNA bit 15)");
    const auto added = DecodeVop3(0x103u, {.clamp = true});
    Check(added.op == RdnaOpcode::VAddF32 && added.destination.clamp, "VOP3 v_add_f32 lost the clamp bit");
}

void OutputAndSourceModifiersStayWithTheirOperands() {
    const auto modified = DecodeVop3(0x141u, {.absolute = 2u, .outputModifier = 1u, .negate = 4u});
    Check(modified.op == RdnaOpcode::VMadF32, "a modified GCN v_mad_f32 did not decode as v_mad_f32");
    Check(modified.destination.omod == 1u && !modified.destination.clamp, "v_mad_f32 lost its output modifier");
    Check(!modified.source0.absolute && modified.source1.absolute && !modified.source2.absolute, "v_mad_f32's abs bit did not stay with its second source");
    Check(!modified.source0.negate && !modified.source1.negate && modified.source2.negate, "v_mad_f32's neg bit did not stay with its third source");
    for (std::uint32_t source = 0u; source < 3u; ++source) {
        const auto absolute = DecodeVop3(0x141u, {.absolute = 1u << source});
        const auto negated = DecodeVop3(0x141u, {.negate = 1u << source});
        const std::array<const RdnaOperand*, 3> absolutes{&absolute.source0, &absolute.source1, &absolute.source2};
        const std::array<const RdnaOperand*, 3> negations{&negated.source0, &negated.source1, &negated.source2};
        for (std::uint32_t other = 0u; other < 3u; ++other) {
            Check(absolutes[other]->absolute == (other == source), "a GCN VOP3 abs bit reached the wrong source");
            Check(negations[other]->negate == (other == source), "a GCN VOP3 neg bit reached the wrong source");
        }
    }
}

}

int main() {
    try {
        ClampMovesToTheRdnaBit();
        OutputAndSourceModifiersStayWithTheirOperands();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN VOP3 modifier tests passed");
    return failures == 0 ? 0 : 1;
}
