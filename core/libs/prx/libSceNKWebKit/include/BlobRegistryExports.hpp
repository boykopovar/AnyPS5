#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/BlobRegistryAbi.hpp"

extern "C" {

void* APS5_VABI _ZN7WebCore12blobRegistryEv();
void APS5_VABI _ZN7WebCore16BlobRegistryImplC1Ev(void* self);
void APS5_VABI _ZN7WebCore16BlobRegistryImplC2Ev(void* self);
void APS5_VABI _ZN7WebCore16BlobRegistryImplC1ERKS0_(void* self, const void* other);
void APS5_VABI _ZN7WebCore16BlobRegistryImplC2ERKS0_(void* self, const void* other);
void APS5_VABI _ZN7WebCore16BlobRegistryImplD0Ev(void* self);
void APS5_VABI _ZN7WebCore16BlobRegistryImplD1Ev(void* self);
void APS5_VABI _ZN7WebCore16BlobRegistryImplD2Ev(void* self);
void* APS5_VABI _ZNK7WebCore16BlobRegistryImpl18getBlobDataFromURLERKN3WTF3URLE(const void* self, const NKWebKit::WtfAbi::URL* url);
unsigned long long APS5_VABI _ZN7WebCore16BlobRegistryImpl8blobSizeERKN3WTF3URLE(void* self, const NKWebKit::WtfAbi::URL* url);
void APS5_VABI _ZN7WebCore16BlobRegistryImpl17unregisterBlobURLERKN3WTF3URLE(void* self, const NKWebKit::WtfAbi::URL* url);
void APS5_VABI _ZN7WebCore16BlobRegistryImpl15registerBlobURLERKN3WTF3URLES4_(void* self, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::URL* sourceURL);
void APS5_VABI _ZN7WebCore16BlobRegistryImpl23registerBlobURLForSliceERKN3WTF3URLES4_xx(void* self, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::URL* sourceURL, long long start, long long end);
void APS5_VABI _ZN7WebCore16BlobRegistryImpl15registerBlobURLERKN3WTF3URLEONS1_6VectorINS_8BlobPartELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_6StringE(
    void* self, const NKWebKit::WtfAbi::URL* url, NKWebKit::WtfAbi::GrowableVector<NKWebKit::BlobAbi::BlobPart>* blobParts, const NKWebKit::WtfAbi::String* contentType);
void APS5_VABI _ZN7WebCore16BlobRegistryImpl18appendStorageItemsEPNS_8BlobDataERKN3WTF6VectorINS_12BlobDataItemELm0ENS3_15CrashOnOverflowELm16ENS3_10FastMallocEEExx(
    void* self, void* blobData, const NKWebKit::BlobAbi::BlobItems* items, long long offset, long long length);
bool APS5_VABI _ZN7WebCore16BlobRegistryImpl27populateBlobsForFileWritingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERNS2_INS0_18BlobForFileWritingELm0ES4_Lm16ES5_EE(
    void* self, const NKWebKit::WtfAbi::GrowableVector<NKWebKit::WtfAbi::String>* blobURLs, NKWebKit::WtfAbi::GrowableVector<NKWebKit::BlobAbi::BlobForFileWriting>* blobsForWriting);
void APS5_VABI _ZN7WebCore16BlobRegistryImpl19writeBlobToFilePathERKN3WTF3URLERKNS1_6StringEONS1_8FunctionIFvbEEE(
    void* self, const NKWebKit::WtfAbi::URL* blobURL, const NKWebKit::WtfAbi::String* path, NKWebKit::BlobAbi::WriteFunction* completionHandler);

}
