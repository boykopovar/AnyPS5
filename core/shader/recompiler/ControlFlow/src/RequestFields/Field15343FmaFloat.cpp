#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field15343FmaFloat{
    [](const RecompileRequest& request) { return request.target.fmaFloat16 || request.target.fmaFloat32; },
    [](RequestWriter& writer, const RecompileRequest& request) {
        writer.WriteBool(request.target.fmaFloat16);
        writer.WriteBool(request.target.fmaFloat32);
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        result.request.target.fmaFloat16 = reader.ReadBool();
        result.request.target.fmaFloat32 = reader.ReadBool();
    }};

}
