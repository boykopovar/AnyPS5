#include "Decoder/Jpeg.hpp"

#include <algorithm>
#include <climits>
#include <csetjmp>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "stb_image.h"
#include "turbojpeg.h"
extern "C" {
#include "jpeglib.h"
}

namespace Decoder::Jpeg {

namespace {

constexpr std::uint32_t MAX_DIMENSION = 0xFFFF;

class Handle {
public:
    explicit Handle(int type) : handle(tj3Init(type)) {
        if (!handle) throw std::runtime_error(type == TJINIT_COMPRESS ? "Jpeg::Encode: encoder initialization failed" : "Jpeg::DecodeScaled: decoder initialization failed");
    }
    ~Handle() { tj3Destroy(handle); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    operator tjhandle() const { return handle; }

private:
    tjhandle handle;
};

class Buffer {
public:
    ~Buffer() { tj3Free(data); }
    unsigned char* data = nullptr;
};

int toSubsampling(Sampling sampling) {
    switch (sampling) {
    case Sampling::Yuv444: return TJSAMP_444;
    case Sampling::Yuv422: return TJSAMP_422;
    case Sampling::Yuv420: return TJSAMP_420;
    }
    throw std::invalid_argument("Jpeg::Encode: invalid sampling");
}

void validateEncodeOptions(std::uint32_t width, std::uint32_t height, int quality,
                           std::uint32_t restartBlocks, std::uint32_t restartRows) {
    if (width == 0 || height == 0 || width > MAX_DIMENSION || height > MAX_DIMENSION) {
        throw std::invalid_argument("Jpeg::Encode: unsupported image size");
    }
    if (quality < 1 || quality > 100) throw std::invalid_argument("Jpeg::Encode: quality must be 1-100");
    if (restartBlocks > MAX_DIMENSION || restartRows > MAX_DIMENSION || (restartBlocks != 0 && restartRows != 0)) {
        throw std::invalid_argument("Jpeg::Encode: invalid restart interval");
    }
}

void configureEncoder(tjhandle handle, int quality, int subsampling, std::uint32_t restartBlocks, std::uint32_t restartRows) {
    if (tj3Set(handle, TJPARAM_QUALITY, quality) < 0 || tj3Set(handle, TJPARAM_SUBSAMP, subsampling) < 0 ||
        (restartBlocks != 0 && tj3Set(handle, TJPARAM_RESTARTBLOCKS, static_cast<int>(restartBlocks)) < 0) ||
        (restartRows != 0 && tj3Set(handle, TJPARAM_RESTARTROWS, static_cast<int>(restartRows)) < 0)) {
        throw std::runtime_error("Jpeg::Encode: encoder configuration failed");
    }
}

void toTurboFormat(PixelFormat format, int& pixelFormat, std::size_t& bytesPerPixel) {
    switch (format) {
    case PixelFormat::Gray:
        pixelFormat = TJPF_GRAY;
        bytesPerPixel = 1;
        return;
    case PixelFormat::Rgb:
        pixelFormat = TJPF_RGB;
        bytesPerPixel = 3;
        return;
    case PixelFormat::Rgba:
        pixelFormat = TJPF_RGBA;
        bytesPerPixel = 4;
        return;
    case PixelFormat::Bgra:
        pixelFormat = TJPF_BGRA;
        bytesPerPixel = 4;
        return;
    }
    throw std::invalid_argument("Jpeg: invalid pixel format");
}

bool convertInto(const std::uint8_t* src, int width, int height, int channels, PixelFormat format,
                 std::span<std::uint8_t> output, std::uint32_t pitch, std::uint32_t& outWidth, std::uint32_t& outHeight,
                 std::uint32_t& outSourceChannels) {
    int unusedTjFormat = 0;
    std::size_t dstBpp = 0;
    toTurboFormat(format, unusedTjFormat, dstBpp);
    const std::size_t rowBytes = static_cast<std::size_t>(width) * dstBpp;
    const std::size_t effectivePitch = pitch == 0 ? rowBytes : pitch;
    if (effectivePitch < rowBytes || output.size() < effectivePitch * static_cast<std::size_t>(height)) return false;

    for (int y = 0; y < height; ++y) {
        const std::uint8_t* srcRow = src + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * channels;
        std::uint8_t* dstRow = output.data() + static_cast<std::size_t>(y) * effectivePitch;
        if (format == PixelFormat::Gray) {
            if (channels == 1) {
                std::memcpy(dstRow, srcRow, rowBytes);
            } else {
                for (int x = 0; x < width; ++x) {
                    const std::uint8_t* px = srcRow + static_cast<std::size_t>(x) * channels;
                    dstRow[x] = static_cast<std::uint8_t>((77u * px[0] + 150u * px[1] + 29u * px[2] + 128u) >> 8);
                }
            }
        } else if (format == PixelFormat::Rgb) {
            if (channels == 3) {
                std::memcpy(dstRow, srcRow, rowBytes);
            } else {
                for (int x = 0; x < width; ++x) {
                    const std::uint8_t* px = srcRow + static_cast<std::size_t>(x) * channels;
                    dstRow[x * 3 + 0] = px[0];
                    dstRow[x * 3 + 1] = channels == 1 ? px[0] : px[1];
                    dstRow[x * 3 + 2] = channels == 1 ? px[0] : px[2];
                }
            }
        } else {
            const bool swapRb = format == PixelFormat::Bgra;
            for (int x = 0; x < width; ++x) {
                const std::uint8_t* px = srcRow + static_cast<std::size_t>(x) * channels;
                const std::uint8_t r = px[0];
                const std::uint8_t g = channels == 1 ? px[0] : px[1];
                const std::uint8_t b = channels == 1 ? px[0] : px[2];
                dstRow[x * 4 + 0] = swapRb ? b : r;
                dstRow[x * 4 + 1] = g;
                dstRow[x * 4 + 2] = swapRb ? r : b;
                dstRow[x * 4 + 3] = 0xFF;
            }
        }
    }

    outWidth = static_cast<std::uint32_t>(width);
    outHeight = static_cast<std::uint32_t>(height);
    outSourceChannels = static_cast<std::uint32_t>(channels);
    return true;
}

bool decodeStbiInto(std::span<const std::uint8_t> jpeg, PixelFormat format, std::span<std::uint8_t> output,
                    std::uint32_t pitch, std::uint32_t& outWidth, std::uint32_t& outHeight,
                    std::uint32_t& outSourceChannels) {
    int width = 0;
    int height = 0;
    int channels = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> decoded(
        stbi_load_from_memory(jpeg.data(), static_cast<int>(jpeg.size()), &width, &height, &channels, 0),
        stbi_image_free);
    if (!decoded || width <= 0 || height <= 0 || (channels != 1 && channels != 3 && channels != 4)) return false;
    return convertInto(decoded.get(), width, height, channels, format, output, pitch, outWidth, outHeight, outSourceChannels);
}

bool readTurboHeader(Handle& handle, std::span<const std::uint8_t> jpeg, const char* context, int& colorspace, int& width,
                     int& height) {
    if (tj3Set(handle, TJPARAM_STOPONWARNING, 1) < 0) {
        throw std::runtime_error(std::string(context) + ": decoder configuration failed");
    }
    if (tj3DecompressHeader(handle, jpeg.data(), jpeg.size()) < 0) return false;
    colorspace = tj3Get(handle, TJPARAM_COLORSPACE);
    width = tj3Get(handle, TJPARAM_JPEGWIDTH);
    height = tj3Get(handle, TJPARAM_JPEGHEIGHT);
    return true;
}

bool needsAvi1Tables(std::span<const std::uint8_t> jpeg) {
    if (jpeg.size() < 4 || jpeg[0] != 0xFF || jpeg[1] != 0xD8) return false;
    std::size_t offset = 2;
    while (offset < jpeg.size()) {
        const bool first = offset == 2;
        if (jpeg[offset++] != 0xFF) return false;
        while (offset < jpeg.size() && jpeg[offset] == 0xFF) ++offset;
        if (offset == jpeg.size()) return false;
        const auto marker = jpeg[offset++];
        if (first && marker != 0xE0) return false;
        if (marker == 0xC4 || marker == 0xD9) return false;
        if (marker == 0xDA) return true;
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) continue;
        if (jpeg.size() - offset < 2) return false;
        const std::size_t length = (static_cast<std::size_t>(jpeg[offset]) << 8) | jpeg[offset + 1];
        if (length < 2 || length > jpeg.size() - offset) return false;
        if (first && (length < 6 || std::memcmp(jpeg.data() + offset + 2, "AVI1", 4) != 0)) return false;
        offset += length;
    }
    return false;
}

bool hasHalfWidthComponent(std::span<const std::uint8_t> jpeg, int sampling) {
    if (sampling != TJSAMP_UNKNOWN) return sampling == TJSAMP_422;
    const auto header = ParseHeader(jpeg);
    if (!header || header->channels != 3) return false;
    const auto& factors = header->samplingFactors;
    const int horizontal = std::max({factors[0] >> 4, factors[1] >> 4, factors[2] >> 4});
    const int vertical = std::max({factors[0] & 15, factors[1] & 15, factors[2] & 15});
    for (std::uint32_t i = 0; i < header->channels; ++i) {
        if ((factors[i] >> 4) * 2 == horizontal && (factors[i] & 15) == vertical) return true;
    }
    return false;
}

std::optional<Image> decodeFullSizeTurbo(std::span<const std::uint8_t> jpeg, bool needsTables) {
    try {
        Handle handle(TJINIT_DECOMPRESS);
        int colorspace = 0;
        int width = 0;
        int height = 0;
        if (!readTurboHeader(handle, jpeg, "Jpeg::Decode", colorspace, width, height)) return std::nullopt;
        if (!needsTables && (colorspace != TJCS_YCbCr || !hasHalfWidthComponent(jpeg, tj3Get(handle, TJPARAM_SUBSAMP)))) return std::nullopt;
        if (width <= 0 || height <= 0 || static_cast<std::int64_t>(width) * height > INT_MAX / 3) return std::nullopt;
        return DecodeScaled(jpeg, 1);
    } catch (const std::bad_alloc&) {
        return std::nullopt;
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

}  // namespace

std::vector<std::uint8_t> Encode(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height,
                                 PixelFormat format, int quality, Sampling sampling, std::uint32_t restartBlocks,
                                 std::uint32_t restartRows) {
    validateEncodeOptions(width, height, quality, restartBlocks, restartRows);
    const int subsampling = toSubsampling(sampling);
    int pixelFormat = TJPF_RGB;
    std::size_t bpp = 3;
    toTurboFormat(format, pixelFormat, bpp);
    if (pixels.size() < static_cast<std::size_t>(width) * height * bpp) {
        throw std::invalid_argument("Jpeg::Encode: pixel buffer is too small");
    }
    Handle handle(TJINIT_COMPRESS);
    configureEncoder(handle, quality, format == PixelFormat::Gray ? TJSAMP_GRAY : subsampling, restartBlocks, restartRows);
    Buffer buffer;
    std::size_t size = 0;
    if (tj3Compress8(handle, pixels.data(), static_cast<int>(width), 0, static_cast<int>(height), pixelFormat, &buffer.data, &size) < 0) {
        throw std::runtime_error("Jpeg::Encode: encoding failed");
    }
    return {buffer.data, buffer.data + size};
}

std::vector<std::uint8_t> Encode(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height,
                                 std::uint32_t channels, int quality, Sampling sampling, std::uint32_t restartBlocks,
                                 std::uint32_t restartRows) {
    validateEncodeOptions(width, height, quality, restartBlocks, restartRows);
    if (channels != 1 && channels != 3) throw std::invalid_argument("Jpeg::Encode: channels must be 1 or 3");
    return Encode(pixels, width, height, channels == 1 ? PixelFormat::Gray : PixelFormat::Rgb, quality, sampling,
                  restartBlocks, restartRows);
}

std::vector<std::uint8_t> EncodePlanarYuv(std::span<const std::uint8_t> pixels, std::uint32_t width, std::uint32_t height,
                                          int quality, Sampling sampling, std::uint32_t restartBlocks, std::uint32_t restartRows) {
    validateEncodeOptions(width, height, quality, restartBlocks, restartRows);
    const int subsampling = toSubsampling(sampling);
    const int cols = static_cast<int>(width);
    const int rows = static_cast<int>(height);
    const auto required = tj3YUVBufSize(cols, 1, rows, subsampling);
    if (required == 0 || pixels.size() < required) throw std::invalid_argument("Jpeg::EncodePlanarYuv: pixel buffer is too small");
    Handle handle(TJINIT_COMPRESS);
    configureEncoder(handle, quality, subsampling, restartBlocks, restartRows);
    Buffer buffer;
    std::size_t size = 0;
    if (tj3CompressFromYUV8(handle, pixels.data(), cols, 1, rows, &buffer.data, &size) < 0) {
        throw std::runtime_error("Jpeg::EncodePlanarYuv: encoding failed");
    }
    return {buffer.data, buffer.data + size};
}

std::uint32_t ScaledDimension(std::uint32_t dimension, std::uint32_t denominator) {
    if (denominator != 1 && denominator != 2 && denominator != 4 && denominator != 8) {
        throw std::invalid_argument("Jpeg::ScaledDimension: the scale must be 1/1, 1/2, 1/4 or 1/8");
    }
    const tjscalingfactor factor{1, static_cast<int>(denominator)};
    return static_cast<std::uint32_t>(TJSCALED(static_cast<std::uint64_t>(dimension), factor));
}

bool DecodeInto(std::span<const std::uint8_t> jpeg, std::uint32_t denominator, PixelFormat format,
                std::span<std::uint8_t> output, std::uint32_t pitch, std::uint32_t& outWidth,
                std::uint32_t& outHeight, std::uint32_t& outSourceChannels) {
    if (denominator != 1 && denominator != 2 && denominator != 4 && denominator != 8) {
        throw std::invalid_argument("Jpeg::DecodeScaled: the scale must be 1/1, 1/2, 1/4 or 1/8");
    }
    if (jpeg.empty() || jpeg.size() > INT_MAX) return false;
    if (denominator == 1) {
        const bool needsTables = needsAvi1Tables(jpeg);
        if (const auto image = decodeFullSizeTurbo(jpeg, needsTables)) {
            return convertInto(image->pixels.data(), static_cast<int>(image->width), static_cast<int>(image->height),
                               static_cast<int>(image->channels), format, output, pitch, outWidth, outHeight, outSourceChannels);
        }
        if (needsTables) return false;
        return decodeStbiInto(jpeg, format, output, pitch, outWidth, outHeight, outSourceChannels);
    }

    Handle handle(TJINIT_DECOMPRESS);
    int colorspace = 0;
    int width = 0;
    int height = 0;
    if (!readTurboHeader(handle, jpeg, "Jpeg::DecodeScaled", colorspace, width, height)) return false;
    if (colorspace == TJCS_CMYK || colorspace == TJCS_YCCK) {
        throw std::runtime_error("Jpeg::DecodeScaled: scaled decoding of a CMYK or YCCK image is not implemented");
    }
    if (width <= 0 || height <= 0) return false;
    if (tj3SetScalingFactor(handle, tjscalingfactor{1, static_cast<int>(denominator)}) < 0) {
        throw std::runtime_error("Jpeg::DecodeScaled: the decoder refused the scaling factor");
    }

    const std::uint32_t decodedWidth = ScaledDimension(static_cast<std::uint32_t>(width), denominator);
    const std::uint32_t decodedHeight = ScaledDimension(static_cast<std::uint32_t>(height), denominator);
    const std::uint32_t decodedSourceChannels = colorspace == TJCS_GRAY ? 1u : 3u;

    int pixelFormat = TJPF_RGB;
    std::size_t bpp = 3;
    toTurboFormat(format, pixelFormat, bpp);
    const std::size_t rowBytes = static_cast<std::size_t>(decodedWidth) * bpp;
    const std::size_t effectivePitch = pitch == 0 ? rowBytes : pitch;
    if (effectivePitch < rowBytes || effectivePitch > INT_MAX || output.size() < effectivePitch * decodedHeight) return false;

    if (tj3Decompress8(handle, jpeg.data(), jpeg.size(), output.data(), static_cast<int>(pitch), pixelFormat) != 0) return false;
    outWidth = decodedWidth;
    outHeight = decodedHeight;
    outSourceChannels = decodedSourceChannels;
    return true;
}

std::optional<Image> DecodeScaled(std::span<const std::uint8_t> jpeg, std::uint32_t denominator) {
    if (denominator != 1 && denominator != 2 && denominator != 4 && denominator != 8) {
        throw std::invalid_argument("Jpeg::DecodeScaled: the scale must be 1/1, 1/2, 1/4 or 1/8");
    }
    if (jpeg.empty() || jpeg.size() > INT_MAX) return std::nullopt;

    Handle handle(TJINIT_DECOMPRESS);
    int colorspace = 0;
    int width = 0;
    int height = 0;
    if (!readTurboHeader(handle, jpeg, "Jpeg::DecodeScaled", colorspace, width, height)) return std::nullopt;
    if (colorspace == TJCS_CMYK || colorspace == TJCS_YCCK) {
        throw std::runtime_error("Jpeg::DecodeScaled: scaled decoding of a CMYK or YCCK image is not implemented");
    }
    if (width <= 0 || height <= 0) return std::nullopt;
    if (tj3SetScalingFactor(handle, tjscalingfactor{1, static_cast<int>(denominator)}) < 0) {
        throw std::runtime_error("Jpeg::DecodeScaled: the decoder refused the scaling factor");
    }

    const std::uint32_t channels = colorspace == TJCS_GRAY ? 1 : 3;
    Image image{ScaledDimension(static_cast<std::uint32_t>(width), denominator), ScaledDimension(static_cast<std::uint32_t>(height), denominator), channels, {}};
    image.pixels.resize(static_cast<std::size_t>(image.width) * image.height * channels);
    if (tj3Decompress8(handle, jpeg.data(), jpeg.size(), image.pixels.data(), 0, channels == 1 ? TJPF_GRAY : TJPF_RGB) < 0) {
        return std::nullopt;
    }
    return image;
}

bool HasScanHeader(std::span<const std::uint8_t> jpeg) {
    Handle handle(TJINIT_DECOMPRESS);
    if (tj3Set(handle, TJPARAM_STOPONWARNING, 1) < 0) throw std::runtime_error("Jpeg::HasScanHeader: decoder configuration failed");
    return tj3DecompressHeader(handle, jpeg.data(), jpeg.size()) == 0 && tj3Get(handle, TJPARAM_JPEGWIDTH) > 0;
}

std::optional<Header> ParseHeader(std::span<const std::uint8_t> jpeg) {
    if (jpeg.empty() || jpeg.size() > INT_MAX) return std::nullopt;

    int width = 0;
    int height = 0;
    int channels = 0;
    if (!stbi_info_from_memory(jpeg.data(), static_cast<int>(jpeg.size()), &width, &height, &channels)) return std::nullopt;
    if (width <= 0 || height <= 0 || channels <= 0) return std::nullopt;
    Header header{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), static_cast<std::uint32_t>(channels)};
    std::size_t offset = 2;
    while (offset < jpeg.size()) {
        if (jpeg[offset++] != 0xFF) return std::nullopt;
        while (offset < jpeg.size() && jpeg[offset] == 0xFF) ++offset;
        if (offset == jpeg.size()) return std::nullopt;
        const std::uint8_t marker = jpeg[offset++];
        if (marker == 0xD9 || marker == 0xDA) return std::nullopt;
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) continue;
        if (jpeg.size() - offset < 2) return std::nullopt;
        const std::size_t length = (static_cast<std::size_t>(jpeg[offset]) << 8) | jpeg[offset + 1];
        if (length < 2 || length > jpeg.size() - offset) return std::nullopt;
        if (marker == 0xE0) header.app0BeforeFrame = true;
        if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) {
            if (length < 8) return std::nullopt;
            header.channels = jpeg[offset + 7];
            if (header.channels == 0 || header.channels > 4 || length != 8 + 3 * header.channels) return std::nullopt;
            header.progressive = marker == 0xC2;
            for (std::uint32_t i = 0; i < header.channels; ++i) {
                header.componentIds[i] = jpeg[offset + 8 + 3 * i];
                header.samplingFactors[i] = jpeg[offset + 9 + 3 * i];
            }
            return header;
        }
        offset += length;
    }
    return std::nullopt;
}

std::optional<Image> Decode(std::span<const std::uint8_t> jpeg) {
    if (jpeg.empty() || jpeg.size() > INT_MAX) return std::nullopt;
    const bool needsTables = needsAvi1Tables(jpeg);
    if (auto image = decodeFullSizeTurbo(jpeg, needsTables); image || needsTables) return image;

    int width = 0;
    int height = 0;
    int channels = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> decoded(
        stbi_load_from_memory(jpeg.data(), static_cast<int>(jpeg.size()), &width, &height, &channels, 0), stbi_image_free);
    if (!decoded) return std::nullopt;

    Image image{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), static_cast<std::uint32_t>(channels), {}};
    image.pixels.assign(decoded.get(), decoded.get() + static_cast<std::size_t>(image.width) * image.height * image.channels);
    return image;
}

namespace {

struct DecodeErrors {
    jpeg_error_mgr manager{};
    std::jmp_buf failed{};
};

void failDecode(j_common_ptr info) {
    std::longjmp(reinterpret_cast<DecodeErrors*>(info->err)->failed, 1);
}

void failOnWarning(j_common_ptr info, int level) {
    if (level < 0) failDecode(info);
}

std::uint8_t downsampleComponent(JSAMPARRAY rows, std::uint32_t x, std::uint32_t y, std::uint32_t factor) {
    if (factor == 1) return rows[y][x];
    std::uint32_t sum = 0;
    for (std::uint32_t dy = 0; dy < factor; ++dy) {
        for (std::uint32_t dx = 0; dx < factor; ++dx) sum += rows[y * factor + dy][x * factor + dx];
    }
    return static_cast<std::uint8_t>((sum + factor * factor / 2) / (factor * factor));
}

bool readScaledPlanes(jpeg_decompress_struct& info, DecodeErrors& errors, std::span<const std::uint8_t> jpeg,
                      std::uint32_t denominator, PlanarImage& image) {
    if (setjmp(errors.failed)) return false;
    jpeg_create_decompress(&info);
    jpeg_mem_src(&info, jpeg.data(), static_cast<unsigned long>(jpeg.size()));
    if (jpeg_read_header(&info, TRUE) != JPEG_HEADER_OK) return false;
    info.raw_data_out = TRUE;
    info.scale_num = 1;
    info.scale_denom = denominator;
    jpeg_start_decompress(&info);
    image.width = info.output_width;
    image.height = info.output_height;
    image.components = 3;
    JSAMPARRAY planes[3]{};
    for (std::uint32_t c = 0; c < image.components; ++c) {
        const auto& component = info.comp_info[c];
        const auto blockSize = component.DCT_scaled_size;
        planes[c] = info.mem->alloc_sarray(reinterpret_cast<j_common_ptr>(&info), JPOOL_IMAGE,
                                           component.width_in_blocks * blockSize, component.v_samp_factor * blockSize);
        image.planeWidths[c] = image.width;
        image.planeHeights[c] = image.height;
        image.planes[c].resize(static_cast<std::size_t>(image.width) * image.height);
    }

    const std::uint32_t groupHeight = info.max_v_samp_factor * info.min_DCT_scaled_size;
    while (info.output_scanline < image.height) {
        const std::uint32_t top = info.output_scanline;
        if (!jpeg_read_raw_data(&info, planes, groupHeight)) return false;
        const std::uint32_t rows = std::min(groupHeight, image.height - top);
        for (std::uint32_t c = 0; c < image.components; ++c) {
            const auto& component = info.comp_info[c];
            const std::uint32_t horizontal = info.max_h_samp_factor / component.h_samp_factor;
            const std::uint32_t vertical = info.max_v_samp_factor / component.v_samp_factor;
            const std::uint32_t factor = component.DCT_scaled_size / info.min_DCT_scaled_size;
            for (std::uint32_t y = 0; y < rows; y += vertical) {
                auto* row = image.planes[c].data() + static_cast<std::size_t>(top + y) * image.width;
                if (horizontal == 1) {
                    std::memcpy(row, planes[c][y / vertical], image.width);
                } else {
                    for (std::uint32_t x = 0, sample = 0; x < image.width; x += horizontal, ++sample) {
                        const auto value = downsampleComponent(planes[c], sample, y / vertical, factor);
                        std::fill_n(row + x, std::min(horizontal, image.width - x), value);
                    }
                }
                for (std::uint32_t i = 1; i < vertical && y + i < rows; ++i) std::memcpy(row + i * image.width, row, image.width);
            }
        }
    }
    jpeg_finish_decompress(&info);
    return true;
}

std::optional<PlanarImage> decodeUpsampledYuv(std::span<const std::uint8_t> jpeg, std::uint32_t denominator) {
    jpeg_decompress_struct info{};
    DecodeErrors errors;
    info.err = jpeg_std_error(&errors.manager);
    errors.manager.error_exit = failDecode;
    errors.manager.emit_message = failOnWarning;
    PlanarImage image{};
    const bool decoded = readScaledPlanes(info, errors, jpeg, denominator, image);
    jpeg_destroy_decompress(&info);
    if (!decoded) return std::nullopt;
    return image;
}

bool upsamplesByWholeFactors(std::span<const std::uint8_t> jpeg) {
    const auto header = ParseHeader(jpeg);
    if (!header || header->channels != 3) return false;
    std::uint32_t horizontal = 0;
    std::uint32_t vertical = 0;
    for (std::uint32_t component = 0; component < 3; ++component) {
        horizontal = std::max(horizontal, static_cast<std::uint32_t>(header->samplingFactors[component] >> 4));
        vertical = std::max(vertical, static_cast<std::uint32_t>(header->samplingFactors[component] & 15));
    }
    for (std::uint32_t component = 0; component < 3; ++component) {
        const std::uint32_t across = header->samplingFactors[component] >> 4;
        const std::uint32_t down = header->samplingFactors[component] & 15;
        if (across == 0 || down == 0 || horizontal % across != 0 || vertical % down != 0) return false;
    }
    return true;
}

}

std::optional<PlanarImage> DecodePlanarYuv(std::span<const std::uint8_t> jpeg, std::uint32_t denominator) {
    if (denominator != 1 && denominator != 2 && denominator != 4 && denominator != 8) {
        throw std::invalid_argument("Jpeg::DecodePlanarYuv: the scale must be 1/1, 1/2, 1/4 or 1/8");
    }
    if (jpeg.empty() || jpeg.size() > INT_MAX) return std::nullopt;

    Handle handle(TJINIT_DECOMPRESS);
    if (tj3Set(handle, TJPARAM_STOPONWARNING, 1) < 0) throw std::runtime_error("Jpeg::DecodePlanarYuv: decoder configuration failed");
    if (tj3DecompressHeader(handle, jpeg.data(), jpeg.size()) < 0) return std::nullopt;
    const int colorspace = tj3Get(handle, TJPARAM_COLORSPACE);
    if (colorspace != TJCS_YCbCr && colorspace != TJCS_GRAY) {
        throw std::runtime_error("Jpeg::DecodePlanarYuv: planar decoding of an image that is not YCbCr or grayscale is not implemented");
    }
    const int subsampling = tj3Get(handle, TJPARAM_SUBSAMP);
    if (subsampling == TJSAMP_UNKNOWN) {
        if (!upsamplesByWholeFactors(jpeg)) throw std::runtime_error("Jpeg::DecodePlanarYuv: planar decoding of a fractional chroma subsampling is not implemented");
        return decodeUpsampledYuv(jpeg, denominator);
    }
    const int width = tj3Get(handle, TJPARAM_JPEGWIDTH);
    const int height = tj3Get(handle, TJPARAM_JPEGHEIGHT);
    if (width <= 0 || height <= 0) return std::nullopt;
    if (tj3SetScalingFactor(handle, tjscalingfactor{1, static_cast<int>(denominator)}) < 0) {
        throw std::runtime_error("Jpeg::DecodePlanarYuv: the decoder refused the scaling factor");
    }

    PlanarImage image{ScaledDimension(static_cast<std::uint32_t>(width), denominator), ScaledDimension(static_cast<std::uint32_t>(height), denominator),
                      subsampling == TJSAMP_GRAY ? 1u : 3u};
    unsigned char* planes[3]{};
    int strides[3]{};
    for (std::uint32_t component = 0; component < image.components; ++component) {
        const int planeWidth = tj3YUVPlaneWidth(static_cast<int>(component), static_cast<int>(image.width), subsampling);
        const int planeHeight = tj3YUVPlaneHeight(static_cast<int>(component), static_cast<int>(image.height), subsampling);
        if (planeWidth <= 0 || planeHeight <= 0) throw std::runtime_error("Jpeg::DecodePlanarYuv: the decoder reported no plane size");
        image.planeWidths[component] = static_cast<std::uint32_t>(planeWidth);
        image.planeHeights[component] = static_cast<std::uint32_t>(planeHeight);
        image.planes[component].resize(static_cast<std::size_t>(planeWidth) * static_cast<std::size_t>(planeHeight));
        planes[component] = image.planes[component].data();
        strides[component] = planeWidth;
    }
    if (tj3DecompressToYUVPlanes8(handle, jpeg.data(), jpeg.size(), planes, strides) < 0) return std::nullopt;
    return image;
}

}  // namespace Decoder::Jpeg
