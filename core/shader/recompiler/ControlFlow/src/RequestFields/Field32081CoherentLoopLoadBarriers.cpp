#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field32081CoherentLoopLoadBarriers{
    [](const RecompileRequest& request) { return request.target.coherentLoopLoadBarriers; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.target.coherentLoopLoadBarriers); },
    [](RequestReader& reader, DeserializedRequest& result) { result.request.target.coherentLoopLoadBarriers = reader.ReadBool(); }};

}
