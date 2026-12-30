#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Translation/EmbeddedVertexFetch.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace ShaderRecompiler;

int main() {
    int failures = 0;
    for (const std::uint32_t waveSize : {32u, 64u}) {
        for (const std::uint32_t indexRegister : {0u, 1u, 2u, 3u, 16u}) {
            const std::array<std::uint32_t, 8> code{
                0xf4000004u | (indexRegister << 6u), 0xfa00000cu,
                0xf4080005u, indexRegister << 25u,
                0x02140b08u,
                0xe00c2000u, 0x80000b0au,
                0xbf810000u,
            };
            const auto decoded = RdnaInstructionDecoder{}.Decode(code);
            const auto plan = EmbeddedVertexFetchAnalyzer{}.Analyze(decoded, 0, 2, 0, 16, waveSize);
            if (plan.loads.size() != 1 || plan.loads.front().attributeId != 3 || plan.loads.front().componentCount != 4 ||
                plan.loads.front().programCounter != 20 || plan.loads.front().prologLoads != std::vector<std::uint32_t>{0, 8}) {
                std::fprintf(stderr, "wave%u descriptor offset s%u lost its attribute or load provenance\n", waveSize, indexRegister);
                ++failures;
            }
        }
        struct DescriptorWrite {
            std::uint32_t word;
            bool kept;
            const char* name;
        };
        for (const DescriptorWrite& write : {DescriptorWrite{0xbe850380u, true, "s_mov_b32 s5, 0"}, DescriptorWrite{0xbe810380u, false, "s_mov_b32 s1, 0"},
                 DescriptorWrite{0xbe820380u, false, "s_mov_b32 s2, 0"}, DescriptorWrite{0xbe830380u, false, "s_mov_b32 s3, 0"},
                 DescriptorWrite{0xbe820301u, false, "s_mov_b32 s2, s1"}}) {
            const std::array<std::uint32_t, 9> code{
                0xf4000404u, 0xfa00000cu,
                0xf4080005u, 16u << 25u,
                write.word,
                0x02140b08u,
                0xe00c2000u, 0x80000b0au,
                0xbf810000u,
            };
            const auto decoded = RdnaInstructionDecoder{}.Decode(code);
            const auto plan = EmbeddedVertexFetchAnalyzer{}.Analyze(decoded, 0, 2, 0, 16, waveSize);
            if (plan.loads.empty() == write.kept) {
                std::fprintf(stderr, "wave%u %s %s the planned fetch\n", waveSize, write.name, write.kept ? "dropped" : "kept");
                ++failures;
            }
        }
        struct AluWrite {
            std::uint32_t word;
            bool kept;
            const char* name;
        };
        for (const AluWrite& write : {AluWrite{0x88010101u, false, "s_or_b32 s1, s1, s1"}, AluWrite{0x88020202u, false, "s_or_b32 s2, s2, s2"},
                 AluWrite{0x88030303u, false, "s_or_b32 s3, s3, s3"}, AluWrite{0x80010101u, false, "s_add_u32 s1, s1, s1"},
                 AluWrite{0x80020202u, false, "s_add_u32 s2, s2, s2"}, AluWrite{0x80030303u, false, "s_add_u32 s3, s3, s3"},
                 AluWrite{0x88810101u, false, "s_or_b64 s[1:2], s[1:2], s[1:2]"},
                 AluWrite{0x88820202u, false, "s_or_b64 s[2:3], s[2:3], s[2:3]"},
                 AluWrite{0x88830303u, false, "s_or_b64 s[3:4], s[3:4], s[3:4]"},
                 AluWrite{0x90010101u, false, "s_lshr_b32 s1, s1, s1"}, AluWrite{0x90020202u, false, "s_lshr_b32 s2, s2, s2"},
                 AluWrite{0x90030303u, false, "s_lshr_b32 s3, s3, s3"}}) {
            const std::array<std::uint32_t, 9> code{
                0xf4000404u, 0xfa00000cu,
                0xf4080005u, 16u << 25u,
                write.word,
                0x02140b08u,
                0xe00c2000u, 0x80000b0au,
                0xbf810000u,
            };
            const auto decoded = RdnaInstructionDecoder{}.Decode(code);
            const auto plan = EmbeddedVertexFetchAnalyzer{}.Analyze(decoded, 0, 2, 0, 16, waveSize);
            if (plan.loads.empty() == write.kept) {
                std::fprintf(stderr, "wave%u %s %s the planned fetch\n", waveSize, write.name, write.kept ? "dropped" : "kept");
                ++failures;
            }
        }
        const std::vector<std::uint32_t> storeCode{
            0xf4000404u, 0xfa00000cu,
            0xf4080005u, 16u << 25u,
            0xf4400060u, 0x00000000u,
            0x02140b08u,
            0xe00c2000u, 0x80000b0au,
            0xbf810000u,
        };
        const auto storePlan = EmbeddedVertexFetchAnalyzer{}.Analyze(RdnaInstructionDecoder{}.Decode(storeCode), 0, 2, 0, 16, waveSize);
        if (storePlan.loads.size() != 1 || storePlan.loads.front().attributeId != 3) {
            std::fprintf(stderr, "wave%u s_store_dword of a descriptor word dropped the planned fetch\n", waveSize);
            ++failures;
        }
        struct SelectCase {
            std::vector<std::uint32_t> words;
            bool kept;
            const char* name;
        };
        for (const SelectCase& select : {
                 SelectCase{{0x8f118c10u, 0x85030311u}, true, "s_cselect_b32 s3, s17, s3 of an attribute-derived format"},
                 SelectCase{{0x8f118c10u, 0x85031103u}, true, "s_cselect_b32 s3, s3, s17 of an attribute-derived format"},
                 SelectCase{{0x85031003u}, true, "s_cselect_b32 s3, s3, s16 of the attribute word"},
                 SelectCase{{0xbe920303u, 0x8f118c10u, 0x85031211u}, true, "s_cselect_b32 s3, s17, s18 of a copied word 3"},
                 SelectCase{{0x85000011u}, false, "s_cselect_b32 s0 of an attribute-derived format"},
                 SelectCase{{0x85010111u}, false, "s_cselect_b32 s1 of an attribute-derived format"},
                 SelectCase{{0x85020211u}, false, "s_cselect_b32 s2 of an attribute-derived format"},
                 SelectCase{{0xb0111234u, 0x85030311u}, false, "s_cselect_b32 s3 of a constant"},
                 SelectCase{{0x85030303u}, false, "s_cselect_b32 s3, s3, s3"},
                 SelectCase{{0xf4000412u, 0xfa000010u, 0x8f118c12u, 0x85030311u}, false, "s_cselect_b32 s3 of another attribute load"},
                 SelectCase{{0x85821002u}, false, "s_cselect_b64 s[2:3] of attribute-derived words"},
                 SelectCase{{0xbe8403ffu, 0x0fac03acu, 0xbe8503ffu, 0x022c0204u, 0x9394ff10u, 0x00070007u, 0x8f148c14u,
                             0x9395ff10u, 0x00020005u, 0x9895ff15u, 0x000c0000u, 0x94961504u, 0x8718ff03u, 0xfff80000u,
                             0x88181418u, 0x88181618u, 0x85031803u},
                            true, "s_cselect_b32 s3, s3, s24 of a format word folded from word 3, the attribute word and a constant table"},
                 SelectCase{{0xbe8403ffu, 0x0fac03acu, 0xbe8503ffu, 0x022c0204u, 0x9394ff10u, 0x00070007u, 0x8f148c14u,
                             0x9395ff10u, 0x00020005u, 0x9895ff15u, 0x000c0000u, 0x94961504u, 0x8718ff03u, 0xfff80000u,
                             0x88181418u, 0x88181618u, 0x85030318u},
                            true, "s_cselect_b32 s3, s24, s3 of a format word folded from word 3, the attribute word and a constant table"},
                 SelectCase{{0xbe8403ffu, 0x0fac03acu, 0x8718ff03u, 0xfff80000u, 0x85031803u}, false,
                            "s_cselect_b32 s3, s3, s24 of a constant-masked word 3 without the attribute word"},
                 SelectCase{{0xbe8403ffu, 0x0fac03acu, 0xbe8503ffu, 0x022c0204u, 0x9394ff10u, 0x00070007u, 0x8f148c14u,
                             0x9395ff10u, 0x00020005u, 0x9895ff15u, 0x000c0000u, 0x94961504u, 0x8718ff03u, 0xfff80000u,
                             0x88181418u, 0x88181618u, 0x88181918u, 0x85031803u},
                            false, "s_cselect_b32 s3, s3, s24 of a format word combined with an unrelated register"},
                 SelectCase{{0xbe8403ffu, 0x0fac03acu, 0xbe8503ffu, 0x022c0204u, 0x9394ff10u, 0x00070007u, 0x8f148c14u,
                             0x9395ff10u, 0x00020005u, 0x9895ff15u, 0x000c0000u, 0x94961504u, 0x8718ff03u, 0xfff80000u,
                             0x88181418u, 0x88181618u, 0x88180218u, 0x85031803u},
                            false, "s_cselect_b32 s3, s3, s24 of a format word combined with word 2 of the same descriptor"},
                 SelectCase{{0xbe8403ffu, 0x0fac03acu, 0xbe8503ffu, 0x022c0204u, 0x9394ff10u, 0x00070007u, 0x8f148c14u,
                             0x9395ff10u, 0x00020005u, 0x9895ff15u, 0x000c0000u, 0x94961504u, 0x8718ff03u, 0xfff80000u,
                             0x88181418u, 0x88181618u, 0x88181118u, 0x85031803u},
                            false, "s_cselect_b32 s3, s3, s24 of a format word combined with another attribute word"},
             }) {
            std::vector<std::uint32_t> code{
                0xf4000404u, 0xfa00000cu,
                0xf4080005u, 16u << 25u,
            };
            code.insert(code.end(), select.words.begin(), select.words.end());
            code.insert(code.end(), {0x02140b08u, 0xe00c2000u, 0x80000b0au, 0xbf810000u});
            const auto plan = EmbeddedVertexFetchAnalyzer{}.Analyze(RdnaInstructionDecoder{}.Decode(code), 0, 2, 0, 16, waveSize);
            if (plan.loads.empty() == select.kept) {
                std::fprintf(stderr, "wave%u %s %s the planned fetch\n", waveSize, select.name, select.kept ? "dropped" : "kept");
                ++failures;
            }
        }
    }
    for (const bool glc : {false, true}) {
        const std::array<std::uint32_t, 10> code{
            0xf4000004u, 0xfa00000cu,
            0xf4080005u, 0u,
            glc ? 0xf6010006u : 0xf6000006u, 0xfa000000u,
            0x02140b08u,
            0xe00c2000u, 0x80000b0au,
            0xbf810000u,
        };
        const auto plan = EmbeddedVertexFetchAnalyzer{}.Analyze(RdnaInstructionDecoder{}.Decode(code), 0, 2, 0, 16, 64u);
        if (plan.loads.size() != (glc ? 0u : 1u)) {
            std::fprintf(stderr, "s_atomic_swap glc=%d into the descriptor left %zu planned loads\n", glc, plan.loads.size());
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}
