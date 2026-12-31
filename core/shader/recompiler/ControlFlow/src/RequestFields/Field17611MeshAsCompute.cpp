#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field17611MeshAsCompute{
    [](const RecompileRequest& request) { return request.target.meshAsCompute; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.target.meshAsCompute); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!reader.ReadBool()) throw std::runtime_error("RequestSerializer: a written mesh as compute flag is clear");
        result.request.target.meshAsCompute = true;
    }};

}
