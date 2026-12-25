#include "prx/libSceAgcDriver/Graphics/include/PlaceholderImages.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include <array>
#include <cstdint>
#include <exception>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

using namespace ShaderRecompiler;

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

VkImageViewType ViewType(RdnaImageDimension dimension) {
    switch (dimension) {
        case RdnaImageDimension::Dim1D: return VK_IMAGE_VIEW_TYPE_1D;
        case RdnaImageDimension::Dim1DArray: return VK_IMAGE_VIEW_TYPE_1D_ARRAY;
        case RdnaImageDimension::Dim2D:
        case RdnaImageDimension::Dim2DMsaa: return VK_IMAGE_VIEW_TYPE_2D;
        case RdnaImageDimension::Dim2DArray:
        case RdnaImageDimension::Dim2DMsaaArray: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        case RdnaImageDimension::Dim3D: return VK_IMAGE_VIEW_TYPE_3D;
        default: throw std::runtime_error("unknown image dimension");
    }
}

VkFormat Format(const ImageResource& image) {
    if (image.depthCompare) return VK_FORMAT_D16_UNORM;
    if (image.atomic64) return VK_FORMAT_R64_UINT;
    switch (image.numericClass) {
        case IrTextureNumericClass::Float: return VK_FORMAT_R8G8B8A8_UNORM;
        case IrTextureNumericClass::Uint: return VK_FORMAT_R32_UINT;
        case IrTextureNumericClass::Sint: return VK_FORMAT_R32_SINT;
        default: throw std::runtime_error("unknown numeric class");
    }
}

void CheckEveryHeap() {
    constexpr std::array dimensions{RdnaImageDimension::Dim1D, RdnaImageDimension::Dim1DArray, RdnaImageDimension::Dim2D, RdnaImageDimension::Dim2DArray,
                                    RdnaImageDimension::Dim2DMsaa, RdnaImageDimension::Dim2DMsaaArray, RdnaImageDimension::Dim3D};
    std::set<std::uint32_t> heaps;
    for (const auto resourceClass : {ImageResourceClass::Sampled, ImageResourceClass::Storage}) {
        for (const auto numericClass : {IrTextureNumericClass::Float, IrTextureNumericClass::Uint, IrTextureNumericClass::Sint}) {
            for (const bool depthCompare : {false, true}) {
                for (const bool atomic : {false, true}) {
                    for (const bool atomic64 : {false, true}) {
                        if ((depthCompare && resourceClass == ImageResourceClass::Storage) || (atomic64 && !atomic)) continue;
                        for (const auto dimension : dimensions) {
                            ImageResource image;
                            image.resourceClass = resourceClass;
                            image.numericClass = numericClass;
                            image.dimension = dimension;
                            image.depthCompare = depthCompare;
                            image.atomic = atomic;
                            image.atomic64 = atomic64;
                            std::uint32_t heap = 0;
                            try {
                                heap = static_cast<std::uint32_t>(DescriptorBindingForImage(image));
                            } catch (const std::exception&) {
                                continue;
                            }
                            const auto shape = AgcDriver::Graphics::PlaceholderImageShapeOf(heap);
                            const auto withoutStorageMsaa = AgcDriver::Graphics::PlaceholderImageShapeForDevice(heap, false, true, true);
                            const auto withStorageMsaa = AgcDriver::Graphics::PlaceholderImageShapeForDevice(heap, true, true, true);
                            const auto withoutImageInt64 = AgcDriver::Graphics::PlaceholderImageShapeForDevice(heap, true, false, true);
                            const auto where = " for heap " + std::to_string(heap);
                            const bool storage = resourceClass == ImageResourceClass::Storage;
                            const bool multisampled = dimension == RdnaImageDimension::Dim2DMsaa || dimension == RdnaImageDimension::Dim2DMsaaArray;
                            Require(((shape.usage & VK_IMAGE_USAGE_STORAGE_BIT) != 0) == storage && ((shape.usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0) == !storage, "placeholder usage disagrees with the resource class" + where);
                            Require((shape.aspect == VK_IMAGE_ASPECT_DEPTH_BIT) == depthCompare, "placeholder aspect disagrees with depth comparison" + where);
                            Require(shape.format == Format(image), "placeholder format disagrees with the numeric class" + where);
                            Require(shape.viewType == ViewType(dimension), "placeholder view type disagrees with the dimension" + where);
                            Require((shape.samples != VK_SAMPLE_COUNT_1_BIT) == multisampled, "placeholder sample count disagrees with multisampling" + where);
                            Require(withStorageMsaa.has_value(), "an enabled device lost a placeholder image shape" + where);
                            Require(withoutStorageMsaa.has_value() == !(storage && multisampled), "a device without storage-image MSAA exposes an unsupported placeholder" + where);
                            if (withoutStorageMsaa) Require(withoutStorageMsaa->samples == shape.samples && withoutStorageMsaa->viewType == shape.viewType && withoutStorageMsaa->usage == shape.usage,
                                                             "a device-specific placeholder changed the typed heap shape" + where);
                            Require(((shape.features & VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT) != 0) == atomic, "placeholder format features disagree with atomics" + where);
                            Require(withoutImageInt64.has_value() && withoutImageInt64->format == (atomic64 ? VK_FORMAT_R32G32_UINT : shape.format) && ((withoutImageInt64->features & VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT) != 0) == (atomic && !atomic64) && withoutImageInt64->usage == shape.usage,
                                    "a device without 64-bit image atomics does not hold a 64-bit atomic heap in two 32-bit components" + where);
                            heaps.insert(heap);
                        }
                    }
                }
            }
        }
    }
    ImageResource cube;
    cube.resourceClass = ImageResourceClass::Sampled;
    cube.numericClass = IrTextureNumericClass::Float;
    cube.dimension = RdnaImageDimension::Dim2DArray;
    cube.cube = true;
    const auto cubeHeap = static_cast<std::uint32_t>(DescriptorBindingForImage(cube));
    const auto cubeShape = AgcDriver::Graphics::PlaceholderImageShapeOf(cubeHeap);
    Require(cubeHeap == RuntimeAbi::CubeImageBinding && heaps.insert(cubeHeap).second, "a cube view shares its heap with another image type");
    Require(cubeShape.viewType == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY && cubeShape.layers == 6u && cubeShape.flags == VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT && cubeShape.samples == VK_SAMPLE_COUNT_1_BIT,
            "the placeholder of the cube heap cannot be viewed as a cube");
    Require(!AgcDriver::Graphics::PlaceholderImageShapeForDevice(cubeHeap, true, true, false), "a device without cube arrays exposes a cube placeholder");
    constexpr std::uint32_t comparedMultisampleHeaps = 2u;
    Require(heaps.size() == RuntimeAbi::ImageBindingCount - comparedMultisampleHeaps + 1u, "not every typed image heap is reachable from an image resource: " + std::to_string(heaps.size()));
}

void CheckMissingPlaceholders() {
    using AgcDriver::Graphics::MissingPlaceholderHeaps;
    using AgcDriver::Graphics::PlaceholderImageShape;
    const auto every = [](const PlaceholderImageShape&) { return true; };
    const auto withoutSignedMultisample = [](const PlaceholderImageShape& shape) { return !(shape.format == VK_FORMAT_R32_SINT && shape.samples == VK_SAMPLE_COUNT_4_BIT); };
    Require(MissingPlaceholderHeaps(true, false, false, false, [](const PlaceholderImageShape&) { return false; }) == 0u, "a device with nullDescriptor misses a placeholder image");
    Require(MissingPlaceholderHeaps(false, true, true, true, every) == 0u, "a device that creates every placeholder image misses one");
    std::uint64_t signedMultisample = 0;
    std::uint64_t storageMultisample = 0;
    for (std::uint32_t index = 0; index < RuntimeAbi::ImageBindingCount; ++index) {
        const auto shape = AgcDriver::Graphics::PlaceholderImageShapeOf(RuntimeAbi::FirstImageBinding + index);
        if (shape.format == VK_FORMAT_R32_SINT && shape.samples == VK_SAMPLE_COUNT_4_BIT) signedMultisample |= std::uint64_t{1} << index;
        if ((shape.usage & VK_IMAGE_USAGE_STORAGE_BIT) != 0 && shape.samples == VK_SAMPLE_COUNT_4_BIT) storageMultisample |= std::uint64_t{1} << index;
    }
    ImageResource image;
    image.resourceClass = ImageResourceClass::Sampled;
    image.numericClass = IrTextureNumericClass::Sint;
    image.dimension = RdnaImageDimension::Dim2DMsaa;
    const auto sampledSigned = static_cast<std::uint32_t>(DescriptorBindingForImage(image)) - RuntimeAbi::FirstImageBinding;
    Require(signedMultisample != 0u && ((signedMultisample >> sampledSigned) & 1u) != 0u, "the sampled signed multisampled heap has no R32_SINT 4-sample placeholder");
    Require(MissingPlaceholderHeaps(false, true, true, true, withoutSignedMultisample) == signedMultisample, "a device without nullDescriptor or 4-sample R32_SINT images does not miss exactly the signed multisampled placeholders");
    Require(MissingPlaceholderHeaps(false, false, true, true, every) == storageMultisample, "a device without nullDescriptor or storage-image multisampling does not miss exactly the multisampled storage placeholders");
    Require(MissingPlaceholderHeaps(false, true, true, false, every) == std::uint64_t{1} << (RuntimeAbi::CubeImageBinding - RuntimeAbi::FirstImageBinding), "a device without nullDescriptor or cube arrays does not miss exactly the cube placeholder");
    Require(MissingPlaceholderHeaps(true, false, true, true, withoutSignedMultisample) == 0u, "a device with nullDescriptor misses a placeholder its formats cannot create");
}

}

int main() {
    try {
        CheckEveryHeap();
        CheckMissingPlaceholders();
        std::cout << "placeholder image tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
