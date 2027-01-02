#include "ControlFlow/RequestFields.hpp"
#include <algorithm>

namespace ShaderRecompiler {

extern const RequestField Field29280TargetBlendAlpha{
    [](const RecompileRequest& request) {
        return request.context.pixel.has_value() && std::ranges::any_of(request.context.pixel->targetMerges, [](const TargetMerge& merge) { return merge.blend.enabled && (merge.blend.alphaChannel != 3u || merge.blend.clampSource); });
    },
    [](RequestWriter& writer, const RecompileRequest& request) {
        for (const auto& merge : request.context.pixel->targetMerges) {
            writer.WriteU8(merge.blend.alphaChannel);
            writer.WriteBool(merge.blend.clampSource);
        }
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        auto& pixel = result.request.context.pixel;
        if (!pixel.has_value()) throw std::runtime_error("RequestSerializer: a target blend field without a pixel stage");
        for (auto& merge : pixel->targetMerges) {
            merge.blend.alphaChannel = reader.ReadU8();
            merge.blend.clampSource = reader.ReadBool();
        }
    }};

}
