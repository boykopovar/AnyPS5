#include "Recompiler.hpp"
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

using namespace ShaderRecompiler;

namespace {

using Words = std::vector<std::uint32_t>;

constexpr std::uint32_t Readable = 0u;
constexpr std::uint32_t Discarded = 2u;

constexpr const char* DomainRefusal = "tessellation lowering: the domain program uses its relative patch index as data in an instanced draw whose instances share hull threadgroups";
constexpr const char* HullRefusal = "tessellation lowering: the hull program reads its own bit of a whole-quad lane mask";
constexpr const char* HullObservedStore = "writes, exports or orders memory with a value that differs on a quad-helper lane";
constexpr const char* TypeRefusal = "buffer descriptor uses an unsupported type for a load that does not keep its destination";

struct Outcome {
    bool compiled = false;
    std::string reason;
};

Outcome Compile(ShaderStage stage, const Words& code, std::uint32_t type) {
    alignas(256) static constexpr std::array<std::uint32_t, 64> data{};
    const auto address = reinterpret_cast<std::uintptr_t>(data.data());
    const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 256u, 0x3104dfacu | (type << 30u)};
    const bool hull = stage == ShaderStage::TessellationControl;
    std::vector<std::uint32_t> userData(hull ? 16u : 8u);
    if (hull) userData[0] = 0x1000u;
    std::copy(descriptor.begin(), descriptor.end(), userData.begin() + (hull ? 12 : 0));
    const std::array<MemoryRegion, 2> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}, {address, std::as_bytes(std::span(data))}}};
    static constexpr std::array<std::uint32_t, 5> capabilities{spv::CapabilityClipDistance, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityGroupNonUniformArithmetic};
    RecompileRequest request{};
    request.shader = {stage, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}};
    request.context.waveSize = 64u;
    request.context.userDataBaseRegister = hull ? 0u : 8u;
    request.context.userData = userData;
    request.context.vertex = ShaderVertexStageInfo{};
    request.context.memory = memory;
    request.target.vulkanVersion = 0x00401000u;
    request.target.spirvVersion = 0x00010300u;
    request.target.subgroupSize = 32u;
    request.target.supportedCapabilities = capabilities;
    request.layout.pushConstantSizeBytes = 128u;
    request.graphics = GraphicsCompileContext{hull ? 0u : 8u, {}, std::nullopt, TessellationConfiguration{3u, 3u, 1u, 2u, 2u, 4u, 8u}, {0u, 9u, 2u, 2u}};
    request.useCache = false;
    Outcome outcome;
    try {
        outcome.compiled = !Recompile(request).spirv.empty();
    } catch (const std::exception& error) {
        outcome.reason = error.what();
    }
    return outcome;
}

Words Join(std::initializer_list<Words> parts) {
    Words code;
    for (const auto& part : parts) code.insert(code.end(), part.begin(), part.end());
    return code;
}

Words Domain(const Words& load) {
    return Join({{0xf8000941u, 0x00000000u, 0x34020e84u, 0x16020283u, 0xe0341000u, 0x04030a01u, 0xe0341010u, 0x04030c01u, 0xe0341020u, 0x04030e01u, 0xbf8c3f70u,
                  0x08040af2u, 0x08040d02u, 0x10201505u, 0x3e201906u, 0x3e201d02u, 0x10221705u, 0x3e221b06u, 0x3e221f02u, 0xd5510012u, 0x040a0d05u, 0x102424ffu, 0x40400000u, 0x7e260280u, 0x7e2802f2u},
                 load,
                 {0xbf8c3f70u, 0xf80008cfu, 0x14131110u, 0xf800020fu, 0x14071214u, 0xbf810000u}});
}

Words Hull(const Words& load) {
    return Join({{0xd7650000u, 0x000100c1u, 0xd7660000u, 0x000200c1u, 0xbf8a0000u, 0x7da206f9u, 0x81060000u, 0xd5480014u, 0x02151101u, 0x362402ffu, 0x000000ffu, 0x160028a0u, 0xd5430015u, 0x040224ffu, 0x00000060u,
                  0xdbfc0000u, 0x02000015u, 0x162c2890u, 0xd5430016u, 0x045a24ffu, 0x00000030u, 0xbf8cc07fu, 0xd4c40018u, 0x00022882u, 0xbe980a18u, 0xd5010005u, 0x0061ecf4u},
                 load,
                 {0xbf8c3f70u, 0xe0781000u, 0x02020216u, 0x7da82881u, 0xbe94047eu, 0xb06a0060u, 0x162602f9u, 0x0086066au, 0xd8d80008u, 0x06000013u, 0xd8dc1008u, 0x07000013u, 0xbf8cc07fu, 0x7e300306u, 0x7e320306u, 0x7e340306u, 0x7e360306u,
                  0x34142484u, 0xbefe0414u, 0xe0781000u, 0x0403180au, 0x4a162481u, 0x16161690u, 0x4c1616ffu, 0x00008000u, 0xe0741000u, 0x0202070bu, 0xbf810000u}});
}

struct Case {
    const char* name;
    ShaderStage stage;
    Words code;
    std::uint32_t type;
    std::vector<const char*> refusal;
};

bool Passes(const Case& test) {
    const auto outcome = Compile(test.stage, test.code, test.type);
    if (test.refusal.empty()) {
        if (!outcome.compiled) std::fprintf(stderr, "%s: refused: %s\n", test.name, outcome.reason.c_str());
        return outcome.compiled;
    }
    bool named = !outcome.compiled;
    for (const auto* reason : test.refusal) named = named && outcome.reason.find(reason) != std::string::npos;
    if (!named) std::fprintf(stderr, "%s: %s\n", test.name, outcome.compiled ? "compiled instead of being refused" : outcome.reason.c_str());
    return named;
}

}

int main() {
    constexpr auto Evaluation = ShaderStage::TessellationEvaluation;
    constexpr auto Control = ShaderStage::TessellationControl;
    const Words domainDword = Domain({0xe0300000u, 0x80020700u});
    const Words hullDword = Hull({0xe0300000u, 0x80030500u});
    const std::vector<Case> cases{
        {"domain dword load over the relative patch index", Evaluation, domainDword, Readable, {}},
        {"domain four dword load over the relative patch index", Evaluation, Domain({0xe0380000u, 0x80020700u}), Readable, {}},
        {"domain formatted load over the relative patch index", Evaluation, Domain({0xe00c0000u, 0x80020700u}), Readable, {}},
        {"domain unsigned byte load over the relative patch index", Evaluation, Domain({0xe0200000u, 0x80020700u}), Readable, {}},
        {"domain signed short load over the relative patch index", Evaluation, Domain({0xe02c0000u, 0x80020700u}), Readable, {}},
        {"domain two component D16 load over the relative patch index", Evaluation, Domain({0xe2040000u, 0x80020700u}), Readable, {}},
        {"hull dword load over a value of the whole-quad mask", Control, hullDword, Readable, {}},
        {"hull three dword load over a value of the whole-quad mask", Control, Hull({0xe03c0000u, 0x80030300u}), Readable, {}},
        {"hull signed byte load over a value of the whole-quad mask", Control, Hull({0xe0240000u, 0x80030500u}), Readable, {}},
        {"domain use of the relative patch index", Evaluation, Domain({}), Readable, {DomainRefusal}},
        {"domain low half load that keeps the high half of the relative patch index", Evaluation, Domain({0xe0900000u, 0x80020700u}), Readable, {DomainRefusal}},
        {"domain load that keeps the relative patch index on inactive lanes", Evaluation, Domain({0xbe94047eu, 0x7c280af0u, 0xe0300000u, 0x80020700u, 0xbefe0414u}), Readable, {DomainRefusal}},
        {"hull use of a value of the whole-quad mask", Control, Hull({}), Readable, {HullRefusal, HullObservedStore}},
        {"hull low half load that keeps the high half of a value of the whole-quad mask", Control, Hull({0xe0900000u, 0x80030500u}), Readable, {HullRefusal, HullObservedStore}},
        {"hull load that keeps a value of the whole-quad mask on inactive lanes", Control, Hull({0xbe94047eu, 0x7da82881u, 0xe0300000u, 0x80030500u, 0xbefe0414u}), Readable, {HullRefusal, HullObservedStore}},
        {"domain load through a TYPE 2 V# over the relative patch index", Evaluation, domainDword, Discarded, {TypeRefusal}},
        {"domain byte load through a TYPE 2 V# over the relative patch index", Evaluation, Domain({0xe0200000u, 0x80020700u}), Discarded, {TypeRefusal}},
        {"hull load through a TYPE 2 V# over a value of the whole-quad mask", Control, hullDword, Discarded, {TypeRefusal}},
        {"domain load through a TYPE 2 V# over another value", Evaluation, Domain({0x7e3c0280u, 0xe0300000u, 0x80021e00u, 0x7e0e031eu}), Discarded, {}},
        {"hull load through a TYPE 2 V# over another value", Control, Hull({0x7e0a0280u, 0xe0300000u, 0x80030500u}), Discarded, {}},
    };
    std::size_t failed = 0;
    for (const auto& test : cases) failed += Passes(test) ? 0u : 1u;
    std::fprintf(stderr, "%zu of %zu cases passed\n", cases.size() - failed, cases.size());
    return failed == 0u ? 0 : 1;
}
