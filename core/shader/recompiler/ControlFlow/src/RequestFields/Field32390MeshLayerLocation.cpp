#include <stdexcept>
#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field32390MeshLayerLocation{
    [](const RecompileRequest& request) { return request.graphics.has_value() && request.graphics->meshLayerLocation != 0xffffffffu; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteU32(request.graphics->meshLayerLocation); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.graphics.has_value()) throw std::runtime_error("RequestSerializer: mesh layer location without a graphics context");
        result.request.graphics->meshLayerLocation = reader.ReadU32();
    }};

}
