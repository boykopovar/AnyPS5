#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field20111PrimitiveIdPerInstance{
    [](const RecompileRequest& request) { return !request.target.tessellationPrimitiveIdPerInstance; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.target.tessellationPrimitiveIdPerInstance); },
    [](RequestReader& reader, DeserializedRequest& result) { result.request.target.tessellationPrimitiveIdPerInstance = reader.ReadBool(); }};

}
