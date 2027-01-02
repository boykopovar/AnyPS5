#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field35256SharedBdaSpanLookupReads{
    [](const RecompileRequest& request) { return request.target.sharedBdaSpanLookupReads != 0u; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteU32(request.target.sharedBdaSpanLookupReads); },
    [](RequestReader& reader, DeserializedRequest& result) { result.request.target.sharedBdaSpanLookupReads = reader.ReadU32(); }};

}
