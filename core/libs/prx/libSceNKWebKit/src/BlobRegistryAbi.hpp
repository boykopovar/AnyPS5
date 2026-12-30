// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/BlobRegistryImpl.h
/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2013, 2014, 2016 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/BlobData.h
/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/BlobPart.h
/*
 * Copyright (C) 2014-2020 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/PlatformStrategies.h
/*
 * Copyright (C) 2010, 2011, 2012 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/BlobDataItemExports.hpp"
#include "prx/libSceNKWebKit/src/FastAllocated.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfGrowableVector.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfStringKey.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace NKWebKit::WebCoreAbi {

struct PlatformStrategies;

struct PlatformStrategiesVtable {
    const void* destructors[2];
    const void* createLoaderStrategy;
    const void* createPasteboardStrategy;
    const void* createMediaStrategy;
    void* (APS5_VABI* createBlobRegistry)(PlatformStrategies* self);
};

struct PlatformStrategies {
    const PlatformStrategiesVtable* vtable;
    void* loaderStrategy;
    void* pasteboardStrategy;
    void* mediaStrategy;
    void* blobRegistry;
};

static_assert(offsetof(PlatformStrategies, blobRegistry) == 32);

}  // namespace NKWebKit::WebCoreAbi

namespace NKWebKit::BlobAbi {

struct ProgramRegistry;

template<std::size_t RegistrationCount>
struct ProgramRegistryVtable {
    const void* registrations[RegistrationCount];
    unsigned long long (APS5_VABI* blobSize)(ProgramRegistry* self, const WtfAbi::URL* url);
    const void* writeBlobsToTemporaryFiles;
    void* (APS5_VABI* blobRegistryImpl)(ProgramRegistry* self);
};

struct ProgramRegistry {
    const void* vtable;
};

struct DataBuffer : WtfAbi::FastAllocated {
    std::atomic<unsigned> refCount{1};
    WtfAbi::GrowableVector<std::uint8_t> bytes;
};

struct FileReferenceVtable {
    const void* completeDestructor;
    void (APS5_VABI* deletingDestructor)(WebCoreAbi::BlobDataFileReference* self);
};

struct FileReference {
    WebCoreAbi::BlobDataFileReference* data{nullptr};

    FileReference() = default;
    FileReference(const FileReference& other) : data(other.data) {
        if (data) ++data->refCount;
    }
    ~FileReference() {
        if (data && !--data->refCount) reinterpret_cast<const FileReferenceVtable*>(data->vtable)->deletingDestructor(data);
    }
    FileReference& operator=(FileReference other) noexcept {
        std::swap(data, other.data);
        return *this;
    }
};

struct BlobItem {
    std::int32_t type{WebCoreAbi::kBlobDataItemData};
    NetworkAbi::SharedPointer<DataBuffer> data;
    FileReference file;
    std::int64_t offset{0};
    std::int64_t length{0};
};

using BlobItems = WtfAbi::GrowableVector<BlobItem>;

struct LegacyBlobData : WtfAbi::FastAllocated {
    std::atomic<unsigned> refCount{1};
    WtfAbi::String contentType;
    BlobItems items;
};

struct ReportingPolicy {
    std::uint8_t value{0};
    WtfAbi::String reportingEndpoint;
    std::uint8_t reportOnlyValue{0};
    WtfAbi::String reportOnlyReportingEndpoint;
};

struct BlobData : WtfAbi::FastAllocated {
    std::atomic<unsigned> refCount{1};
    WtfAbi::String contentType;
    ReportingPolicy embedderPolicy;
    ReportingPolicy openerPolicy;
    BlobItems items;
};

template<typename TBlob>
struct BlobEntry {
    WtfAbi::String url;
    NetworkAbi::SharedPointer<TBlob> blob;
};

struct ReferenceEntry {
    WtfAbi::String url;
    unsigned count{0};
};

template<typename TBlob>
using BlobTable = WtfAbi::HashTable<WtfAbi::StringKeyTraits<BlobEntry<TBlob>, &BlobEntry<TBlob>::url>>;
using ReferenceTable = WtfAbi::HashTable<WtfAbi::StringKeyTraits<ReferenceEntry, &ReferenceEntry::url>>;

struct LegacyBlobRegistryImpl {
    using Blob = LegacyBlobData;

    const void* const* vtable{nullptr};
    BlobTable<Blob> blobs{};
};

struct BlobRegistryImpl {
    using Blob = BlobData;

    const void* const* vtable{nullptr};
    ReferenceTable references{};
    BlobTable<Blob> blobs{};
};

enum class BlobPartType : std::uint8_t { Data, Blob };

struct BlobPart {
    BlobPartType type{BlobPartType::Data};
    WtfAbi::GrowableVector<std::uint8_t> data;
    NetworkAbi::URL url;
};

struct FilePathOrData {
    WtfAbi::String path;
    NetworkAbi::SharedPointer<DataBuffer> data;
};

struct BlobForFileWriting {
    WtfAbi::String blobURL;
    WtfAbi::GrowableVector<FilePathOrData> parts;
};

struct WriteCallable;

struct WriteCallableVtable {
    void (APS5_VABI* completeDestructor)(WriteCallable* self);
    void (APS5_VABI* deletingDestructor)(WriteCallable* self);
    void (APS5_VABI* call)(WriteCallable* self, std::uint32_t success);
};

struct WriteCallable {
    const WriteCallableVtable* vtable;
};

struct WriteFunction {
    WriteCallable* callable;
};

static_assert(offsetof(ProgramRegistryVtable<6>, blobRegistryImpl) == 64);
static_assert(offsetof(ProgramRegistryVtable<8>, blobRegistryImpl) == 80);
static_assert(sizeof(DataBuffer) == 24);
static_assert(offsetof(DataBuffer, bytes) == 8);
static_assert(sizeof(BlobItem) == sizeof(WebCoreAbi::BlobDataItem));
static_assert(offsetof(BlobItem, data) == offsetof(WebCoreAbi::BlobDataItem, data));
static_assert(offsetof(BlobItem, file) == offsetof(WebCoreAbi::BlobDataItem, file));
static_assert(offsetof(BlobItem, offset) == offsetof(WebCoreAbi::BlobDataItem, offset));
static_assert(offsetof(BlobItem, length) == offsetof(WebCoreAbi::BlobDataItem, length));
static_assert(sizeof(LegacyBlobData) == 32);
static_assert(offsetof(LegacyBlobData, contentType) == 8);
static_assert(offsetof(LegacyBlobData, items) == 16);
static_assert(sizeof(ReportingPolicy) == 32);
static_assert(sizeof(BlobData) == 96);
static_assert(offsetof(BlobData, embedderPolicy) == 16);
static_assert(offsetof(BlobData, items) == 80);
static_assert(sizeof(LegacyBlobRegistryImpl) == 16);
static_assert(sizeof(BlobRegistryImpl) == 24);
static_assert(offsetof(BlobRegistryImpl, blobs) == 16);
static_assert(sizeof(BlobPart) == 64);
static_assert(offsetof(BlobPart, data) == 8);
static_assert(offsetof(BlobPart, url) == 24);
static_assert(sizeof(FilePathOrData) == 16);
static_assert(sizeof(BlobForFileWriting) == 24);

}  // namespace NKWebKit::BlobAbi
