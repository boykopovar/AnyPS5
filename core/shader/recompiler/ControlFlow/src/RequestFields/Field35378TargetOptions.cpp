#include "ControlFlow/RequestFields.hpp"

#include <algorithm>
#include <array>

namespace ShaderRecompiler {

namespace {

constexpr std::array targetOptions{
    &SpirvTarget::barycentricBuiltinsReadFragCoord,
    &SpirvTarget::nullDescriptor,
    &SpirvTarget::float16FusedFma,
    &SpirvTarget::spannedUnreachableStays,
    &SpirvTarget::spannedUnreachableVerify,
    &SpirvTarget::twoLaneSpanReadInline,
    &SpirvTarget::laneReadShuffle,
    &SpirvTarget::runtimeBufferDescriptors,
    &SpirvTarget::allowBdaLookupUnroll,
    &SpirvTarget::inlineNanRepairs};

}

extern const RequestField Field35378TargetOptions{
    [](const RecompileRequest& request) {
        return request.target.storageReadFormats != decltype(request.target.storageReadFormats){} || std::ranges::any_of(targetOptions, [&](const auto option) { return request.target.*option; });
    },
    [](RequestWriter& writer, const RecompileRequest& request) {
        for (const auto formats : request.target.storageReadFormats) writer.WriteU64(formats);
        for (const auto option : targetOptions) writer.WriteBool(request.target.*option);
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        for (auto& formats : result.request.target.storageReadFormats) formats = reader.ReadU64();
        for (const auto option : targetOptions) result.request.target.*option = reader.ReadBool();
    }};

}
