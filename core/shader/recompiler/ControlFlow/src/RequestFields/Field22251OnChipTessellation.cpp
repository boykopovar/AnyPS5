#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field22251OnChipTessellation{
    [](const RecompileRequest& request) { return request.graphics.has_value() && request.graphics->tessellation.has_value() && request.graphics->tessellation->onChip; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.graphics->tessellation->onChip); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.graphics.has_value() || !result.request.graphics->tessellation.has_value()) throw std::runtime_error("RequestSerializer: on-chip tessellation without a tessellation configuration");
        if (!reader.ReadBool()) throw std::runtime_error("RequestSerializer: a written on-chip tessellation flag is clear");
        result.request.graphics->tessellation->onChip = true;
    }};

}
