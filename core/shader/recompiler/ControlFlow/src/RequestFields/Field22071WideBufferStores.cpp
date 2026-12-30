#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field22071WideBufferStores{
    [](const RecompileRequest& request) { return request.target.wideBufferStores; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.target.wideBufferStores); },
    [](RequestReader& reader, DeserializedRequest& result) { result.request.target.wideBufferStores = reader.ReadBool(); }};

}
