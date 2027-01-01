#include "ControlFlow/RequestFields.hpp"
#include <bit>

namespace ShaderRecompiler {

extern const RequestField Field32521TexelOffsetLimits{
    [](const RecompileRequest& request) { return request.target.texelOffsetLimits != TexelOffsetLimits{}; },
    [](RequestWriter& writer, const RecompileRequest& request) {
        const auto& limits = request.target.texelOffsetLimits;
        for (const auto limit : {limits.minSample, limits.maxSample, limits.minGather, limits.maxGather}) writer.WriteI32(limit);
        writer.WriteU32(std::bit_cast<std::uint32_t>(limits.maxLodBias));
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        auto& limits = result.request.target.texelOffsetLimits;
        for (auto* limit : {&limits.minSample, &limits.maxSample, &limits.minGather, &limits.maxGather}) *limit = reader.ReadI32();
        limits.maxLodBias = std::bit_cast<float>(reader.ReadU32());
        const TexelOffsetLimits guest{};
        if (limits.minSample < guest.minSample || limits.maxSample > guest.maxSample || limits.minGather < guest.minGather || limits.maxGather > guest.maxGather || limits.minSample > limits.maxSample || limits.minGather > limits.maxGather || !(limits.maxLodBias >= 0.0f)) throw std::runtime_error("RequestSerializer: invalid texel offset limits");
    }};

}
