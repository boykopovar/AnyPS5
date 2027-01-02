#include <stdexcept>
#include "ControlFlow/RequestFields.hpp"

namespace ShaderRecompiler {

extern const RequestField Field35207HardwareStereo{
    [](const RecompileRequest& request) { return request.context.pixel.has_value() && request.context.pixel->hardwareStereo; },
    [](RequestWriter& writer, const RecompileRequest&) { writer.WriteBool(true); },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.context.pixel.has_value() || !reader.ReadBool()) throw std::runtime_error("RequestSerializer: invalid hardware stereo field");
        result.request.context.pixel->hardwareStereo = true;
    }};

}
