#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/BlobDataFileReferenceAbi.hpp"
#include "prx/libSceNKWebKit/src/FormDataAbi.hpp"
#include "prx/libSceNKWebKit/src/MediaTypes.hpp"
#include "prx/libSceNKWebKit/src/SharedBufferAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"
#include <cstddef>
#include <cstdint>

extern "C" {

WebCore::Ref<NKWebKit::WebCoreAbi::FormData> APS5_VABI _ZN7WebCore8FormData6createEv();
WebCore::Ref<NKWebKit::WebCoreAbi::FormData> APS5_VABI _ZN7WebCore8FormData6createEPKvm(const void* data, std::size_t size);
void APS5_VABI _ZN7WebCore8FormData10appendDataEPKvm(NKWebKit::WebCoreAbi::FormData* self, const void* data, std::size_t size);
void APS5_VABI _ZN7WebCore8FormData10appendBlobERKN3WTF3URLE(NKWebKit::WebCoreAbi::FormData* self, const NKWebKit::WtfAbi::URL* blobURL);
void APS5_VABI _ZN7WebCore8FormData15appendFileRangeERKN3WTF6StringExxNS1_8OptionalINS1_8WallTimeEEE(
    NKWebKit::WebCoreAbi::FormData* self, const NKWebKit::WtfAbi::String* filename, long long start, long long length, const NKWebKit::WebCoreAbi::OptionalWallTime* expectedModificationTime);
WebCore::Ref<NKWebKit::WebCoreAbi::FormData> APS5_VABI _ZN7WebCore8FormData21resolveBlobReferencesEPNS_16BlobRegistryImplE(NKWebKit::WebCoreAbi::FormData* self, void* blobRegistry);
void APS5_VABI _ZN7WebCore8FormDataD1Ev(NKWebKit::WebCoreAbi::FormData* self);
void APS5_VABI _ZN7WebCore8FormDataD2Ev(NKWebKit::WebCoreAbi::FormData* self);
WebCore::Ref<NKWebKit::WebCoreAbi::FormData> APS5_VABI _ZNK7WebCore8FormData12isolatedCopyEv(const NKWebKit::WebCoreAbi::FormData* self);
NKWebKit::WtfAbi::Vector<std::uint8_t> APS5_VABI _ZNK7WebCore8FormData7flattenEv(const NKWebKit::WebCoreAbi::FormData* self);
NKWebKit::NetworkAbi::SharedPointer<NKWebKit::SharedBufferAbi::SharedBuffer> APS5_VABI _ZNK7WebCore8FormData14asSharedBufferEv(const NKWebKit::WebCoreAbi::FormData* self);
NKWebKit::WtfAbi::URL APS5_VABI _ZNK7WebCore8FormData9asBlobURLEv(const NKWebKit::WebCoreAbi::FormData* self);
std::uint64_t APS5_VABI _ZNK7WebCore8FormData13lengthInBytesEv(const NKWebKit::WebCoreAbi::FormData* self);

}
