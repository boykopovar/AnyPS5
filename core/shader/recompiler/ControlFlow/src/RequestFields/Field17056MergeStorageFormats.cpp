#include "ControlFlow/RequestFields.hpp"
#include "StorageImageFormat.hpp"
#include <algorithm>

namespace ShaderRecompiler {

extern const RequestField Field17056MergeStorageFormats{
    [](const RecompileRequest& request) {
        return request.context.pixel.has_value() && std::ranges::any_of(request.context.pixel->targetMerges, [](const auto& merge) { return merge.storageFormat != StorageImageFormat::Unknown; });
    },
    [](RequestWriter& writer, const RecompileRequest& request) {
        const auto& merges = request.context.pixel->targetMerges;
        writer.WriteU32(static_cast<std::uint32_t>(merges.size()));
        for (const auto& merge : merges) writer.WriteU8(static_cast<std::uint8_t>(merge.storageFormat));
    },
    [](RequestReader& reader, DeserializedRequest& result) {
        if (!result.request.context.pixel.has_value()) throw std::runtime_error("RequestSerializer: target merge storage formats without a pixel stage");
        auto& merges = result.request.context.pixel->targetMerges;
        if (reader.ReadU32() != merges.size()) throw std::runtime_error("RequestSerializer: target merge storage formats do not match the target merges");
        for (auto& merge : merges) {
            const auto format = reader.ReadU8();
            if (format >= StorageImageFormatCount) throw std::runtime_error("invalid recompile request target merge storage format");
            merge.storageFormat = static_cast<StorageImageFormat>(format);
        }
        result.pixel = *result.request.context.pixel;
    }};

}
