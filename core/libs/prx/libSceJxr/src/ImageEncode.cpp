#include "prx/libSceJxr/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int64_t Success = 0;
constexpr std::int64_t NotYetImplemented = -2;
constexpr std::int64_t AbstractMethod = -3;
constexpr std::int64_t OutOfMemory = -101;

template <typename T>
T LoadGuest(const T* source, const char* function, const char* message) {
    T value{};
    const int savedErrno = errno;
    const bool copied = source && GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + message);
    return value;
}

template <typename T>
void StoreGuest(T* destination, const T& value, const char* function, const char* message) {
    const int savedErrno = errno;
    const bool copied = destination && GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + message);
}

Jxr::ImageEncode LoadEncoder(const Jxr::ImageEncode* encoder, const char* function) {
    return LoadGuest(encoder, function, " requires an encoder");
}

void StoreEncoder(Jxr::ImageEncode* encoder, const Jxr::ImageEncode& value, const char* function) {
    StoreGuest(encoder, value, function, " requires an encoder");
}

std::int64_t APS5_VABI WritePixelsBandedBegin(Jxr::ImageEncode*, Jxr::Stream*) {
    return AbstractMethod;
}

std::int64_t APS5_VABI WritePixelsBanded(Jxr::ImageEncode*, std::uint32_t, std::uint8_t*, std::uint32_t, std::int32_t) {
    return AbstractMethod;
}

std::int64_t APS5_VABI WritePixelsBandedEnd(Jxr::ImageEncode*) {
    return AbstractMethod;
}

}

extern "C" {

std::int64_t APS5_VABI PKImageEncode_SetPixelFormat_nid_postfix(Jxr::ImageEncode* encoder, JxrGuestGuid format) {
    auto local = LoadEncoder(encoder, __func__);
    local.pixelFormat = format;
    StoreEncoder(encoder, local, __func__);
    return Success;
}

std::int64_t APS5_VABI PKImageEncode_SetSize_nid_postfix(Jxr::ImageEncode* encoder, std::int32_t width, std::int32_t height) {
    auto local = LoadEncoder(encoder, __func__);
    local.width = static_cast<std::uint32_t>(width);
    local.height = static_cast<std::uint32_t>(height);
    StoreEncoder(encoder, local, __func__);
    return Success;
}

std::int64_t APS5_VABI PKImageEncode_SetResolution_nid_postfix(Jxr::ImageEncode* encoder, float horizontal, float vertical) {
    auto local = LoadEncoder(encoder, __func__);
    local.resolutionX = horizontal;
    local.resolutionY = vertical;
    StoreEncoder(encoder, local, __func__);
    return Success;
}

std::int64_t APS5_VABI PKImageEncode_SetColorContext_nid_postfix(Jxr::ImageEncode*, const std::uint8_t*, std::uint32_t) {
    return NotYetImplemented;
}

std::int64_t APS5_VABI PKImageEncode_SetDescriptiveMetadata_nid_postfix(Jxr::ImageEncode*, const void*) {
    return NotYetImplemented;
}

std::int64_t APS5_VABI PKImageEncode_WritePixels_nid_postfix(Jxr::ImageEncode*, std::uint32_t, std::uint8_t*, std::uint32_t) {
    return AbstractMethod;
}

std::int64_t APS5_VABI PKImageEncode_Initialize_nid_postfix(Jxr::ImageEncode* encoder, Jxr::Stream* stream, void*, std::size_t) {
    auto local = LoadEncoder(encoder, __func__);
    local.stream = stream;
    local.pixelFormat = GUID_PKPixelFormatDontCare_nid_no_patch;
    local.resolutionX = 96;
    local.resolutionY = 96;
    local.frames = 1;
    StoreEncoder(encoder, local, __func__);
    if (!stream) throw std::invalid_argument("PKImageEncode_Initialize requires a stream with GetPos");
    const auto localStream = LoadGuest(stream, __func__, " requires a stream with GetPos");
    if (!localStream.getPosition) throw std::invalid_argument("PKImageEncode_Initialize requires a stream with GetPos");
    return localStream.getPosition(stream, reinterpret_cast<std::size_t*>(reinterpret_cast<std::uint8_t*>(encoder) + offsetof(Jxr::ImageEncode, start)));
}

std::int64_t APS5_VABI PKImageEncode_Release_nid_postfix(Jxr::ImageEncode** encoder) {
    if (!encoder) throw std::invalid_argument("PKImageEncode_Release requires an encoder with a stream");
    Jxr::ImageEncode* guestEncoder = LoadGuest(encoder, __func__, " requires an encoder with a stream");
    if (!guestEncoder) throw std::invalid_argument("PKImageEncode_Release requires an encoder with a stream");
    const auto local = LoadEncoder(guestEncoder, __func__);
    if (!local.stream) throw std::invalid_argument("PKImageEncode_Release requires an encoder with a stream");
    const auto localStream = LoadGuest(local.stream, __func__, " requires an encoder with a stream");
    if (!localStream.close) throw std::invalid_argument("PKImageEncode_Release requires an encoder with a stream");
    localStream.close(reinterpret_cast<Jxr::Stream**>(reinterpret_cast<std::uint8_t*>(guestEncoder) + offsetof(Jxr::ImageEncode, stream)));
    return PKFree_nid_postfix(reinterpret_cast<void**>(encoder));
}

std::int64_t APS5_VABI PKImageEncode_Create_nid_postfix(Jxr::ImageEncode** encoder) {
    if (!encoder) throw std::invalid_argument("PKImageEncode_Create requires an output");
    StoreGuest(encoder, static_cast<Jxr::ImageEncode*>(nullptr), __func__, " requires a writable output");
    auto* created = static_cast<Jxr::ImageEncode*>(calloc_nid_postfix(1, sizeof(Jxr::ImageEncode)));
    if (!created) return OutOfMemory;
    created->initialize = &PKImageEncode_Initialize_nid_postfix;
    created->terminate = reinterpret_cast<decltype(created->terminate)>(&PKImageEncode_Terminate_nid_postfix);
    created->setPixelFormat = &PKImageEncode_SetPixelFormat_nid_postfix;
    created->setSize = &PKImageEncode_SetSize_nid_postfix;
    created->setResolution = &PKImageEncode_SetResolution_nid_postfix;
    created->setColorContext = &PKImageEncode_SetColorContext_nid_postfix;
    created->setDescriptiveMetadata = &PKImageEncode_SetDescriptiveMetadata_nid_postfix;
    created->writePixels = &PKImageEncode_WritePixels_nid_postfix;
    created->writePixelsBandedBegin = &WritePixelsBandedBegin;
    created->writePixelsBanded = &WritePixelsBanded;
    created->writePixelsBandedEnd = &WritePixelsBandedEnd;
    created->createNewFrame = reinterpret_cast<decltype(created->createNewFrame)>(&PKImageEncode_CreateNewFrame_nid_postfix);
    created->release = &PKImageEncode_Release_nid_postfix;
    created->wmp = 0;
    const int savedErrno = errno;
    const bool stored = GuestCopyOut_nid_no_patch(encoder, &created, sizeof(created));
    errno = savedErrno;
    if (!stored) {
        free_nid_postfix(created);
        throw std::invalid_argument("PKImageEncode_Create requires a writable output");
    }
    return Success;
}

}
