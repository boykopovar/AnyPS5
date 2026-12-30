#include "ControlFlow/RequestFields.hpp"
#include <stdexcept>

namespace ShaderRecompiler {

extern const RequestField Field34551HostInterpolationInexactConstants{
    [](const RecompileRequest& request) { return request.target.hostInterpolationInexactConstants; },
    [](RequestWriter& writer, const RecompileRequest& request) { writer.WriteBool(request.target.hostInterpolationInexactConstants); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!reader.ReadBool()) throw std::runtime_error("RequestSerializer: a written host interpolation inexact-constants flag is clear");
        result.request.target.hostInterpolationInexactConstants = true;
    }};

}
