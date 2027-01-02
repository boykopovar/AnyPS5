#include "ControlFlow/RequestFields.hpp"
#include <algorithm>
#include <array>

namespace ShaderRecompiler {

extern const RequestField Field20010PackedBlendConstants{
    [](const RecompileRequest& request) {
        return request.context.pixel.has_value() && std::ranges::any_of(request.context.pixel->targetMerges, [](const TargetMerge& merge) { return merge.mask != 0u && merge.blendConstants != std::array<std::uint32_t, 4>{}; });
    },
    [](RequestWriter& writer, const RecompileRequest& request) {
        for (const auto& merge : request.context.pixel->targetMerges) {
            if (merge.mask == 0u) continue;
            for (const std::uint32_t word : merge.blendConstants) writer.WriteU32(word);
        }
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.context.pixel.has_value()) throw std::runtime_error("RequestSerializer: blend constants without pixel info");
        for (auto& merge : result.request.context.pixel->targetMerges) {
            if (merge.mask == 0u) continue;
            for (std::uint32_t& word : merge.blendConstants) word = reader.ReadU32();
        }
        result.pixel = *result.request.context.pixel;
    }};

}
