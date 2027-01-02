#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field22328TessellationConstants{
    [](const RecompileRequest& request) { return request.graphics.has_value() && request.graphics->tessellationConstants.has_value(); },
    [](RequestWriter& writer, const RecompileRequest& request) {
        for (const auto word : *request.graphics->tessellationConstants) writer.WriteU32(word);
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.graphics.has_value()) throw std::runtime_error("RequestSerializer: tessellation constants without a graphics context");
        for (auto& word : result.request.graphics->tessellationConstants.emplace()) word = reader.ReadU32();
    }};

}
