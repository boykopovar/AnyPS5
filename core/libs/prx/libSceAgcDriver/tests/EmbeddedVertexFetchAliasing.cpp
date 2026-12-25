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
                 AluWrite{0x94010101u, false, "s_lshr_b32 s1, s1, s1"}, AluWrite{0x94020202u, false, "s_lshr_b32 s2, s2, s2"},
                 AluWrite{0x94030303u, false, "s_lshr_b32 s3, s3, s3"}}) {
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
    }
    return failures == 0 ? 0 : 1;
}
