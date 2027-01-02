#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field27744Float32FlushExcludesFloat16Modes{
    [](const RecompileRequest& request) { return request.target.float32FlushExcludesFloat16Modes; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.target.float32FlushExcludesFloat16Modes); },
    [](RequestReader& reader, DeserializedRequest& result) { result.request.target.float32FlushExcludesFloat16Modes = reader.ReadBool(); }};

}
