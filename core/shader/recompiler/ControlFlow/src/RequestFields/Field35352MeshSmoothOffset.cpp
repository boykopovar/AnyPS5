#include <stdexcept>
#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field35352MeshSmoothOffset{
    [](const RecompileRequest& request) { return request.graphics.has_value() && request.graphics->meshBarycentrics.has_value() && request.graphics->meshBarycentrics->emulation.smoothOffset; },
    [](RequestWriter& writer, const RecompileRequest&) { writer.WriteBool(true); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.graphics.has_value() || !result.request.graphics->meshBarycentrics.has_value()) throw std::runtime_error("RequestSerializer: an offset barycentric without a mesh barycentric layout");
        result.request.graphics->meshBarycentrics->emulation.smoothOffset = reader.ReadBool();
    }};

}
