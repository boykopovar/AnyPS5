#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field35256SharedBdaSpanLookup{
    [](const RecompileRequest& request) { return request.target.sharedBdaSpanLookup; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.target.sharedBdaSpanLookup); },
    [](RequestReader& reader, DeserializedRequest& result) { result.request.target.sharedBdaSpanLookup = reader.ReadBool(); }};

}
