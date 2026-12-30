// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/BlobRegistryImpl.cpp
/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2013-2020 Apple Inc. All rights reserved.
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
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/BlobData.cpp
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
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/BlobRegistry.cpp
/*
 * Copyright (C) 2013 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/BlobDataFileReferenceExports.hpp"
#include "prx/libSceNKWebKit/include/BlobRegistryExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreRegistrationSlotsExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSystemExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/BlobRegistry.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libSceNKWebKit/src/WtfFileSystem.hpp"
#include "prx/libSceNKWebKit/src/WtfScalarKey.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadAbi.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace {

using namespace NKWebKit::BlobAbi;

using NKWebKit::CheckedGuest;
using NKWebKit::NetworkAbi::SharedPointer;
using NKWebKit::WtfAbi::GrowableVector;
using NKWebKit::WtfAbi::RunLoop;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::URL;

const void* const Vtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<const void*>(&_ZN7WebCore16BlobRegistryImplD1Ev),
    reinterpret_cast<const void*>(&_ZN7WebCore16BlobRegistryImplD0Ev),
};

template<typename TOperation>
decltype(auto) WithRegistry(void* self, const char* function, TOperation operation) {
    NKWebKit::RequireWebKitBefore616(function);
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610) return operation(CheckedGuest(static_cast<LegacyBlobRegistryImpl*>(self), function));
    return operation(CheckedGuest(static_cast<BlobRegistryImpl*>(self), function));
}

LegacyBlobRegistryImpl& LegacyRegistry(void* self, const char* function) {
    NKWebKit::RequireWebKit610(function);
    return CheckedGuest(static_cast<LegacyBlobRegistryImpl*>(self), function);
}

template<typename TOperation>
decltype(auto) WithProgramRegistry(const char* function, TOperation operation) {
    auto& registry = CheckedGuest(static_cast<ProgramRegistry*>(_ZN7WebCore12blobRegistryEv()), function);
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610) return operation(registry, *static_cast<const ProgramRegistryVtable<6>*>(registry.vtable));
    return operation(registry, *static_cast<const ProgramRegistryVtable<8>*>(registry.vtable));
}

template<typename T>
SharedPointer<T> Adopt(T* object) {
    SharedPointer<T> pointer;
    pointer.data = object;
    return pointer;
}

const String& StringOf(const URL& url) {
    return reinterpret_cast<const String&>(url.impl);
}

long long LengthOf(const BlobItem& item) {
    return _ZNK7WebCore12BlobDataItem6lengthEv(reinterpret_cast<const NKWebKit::WebCoreAbi::BlobDataItem*>(&item));
}

template<typename TRegistry>
typename TRegistry::Blob* Find(const TRegistry& registry, const URL& url) {
    constexpr unsigned IsValid = 1;
    constexpr bool ignoresFragment = std::is_same_v<TRegistry, BlobRegistryImpl>;
    const bool hasFragment = (url.bits & IsValid) && url.impl->length > url.queryEnd;
    const auto* const entry = registry.blobs.Find(ignoresFragment && hasFragment ? _ZN3WTF10StringImpl9substringEjj(url.impl, 0, url.queryEnd) : StringOf(url));
    return entry ? entry->blob.data : nullptr;
}

template<typename TRegistry>
void Store(TRegistry& registry, const URL& url, SharedPointer<typename TRegistry::Blob> blob) {
    const auto added = registry.blobs.Add(StringOf(url));
    added.entry->blob = std::move(blob);
    if constexpr (requires { registry.references; }) {
        if (added.isNewEntry) ++registry.references.Add(StringOf(url)).entry->count;
    }
}

template<typename TRegistry>
void Remove(TRegistry& registry, const URL& url) {
    if constexpr (requires { registry.references; }) {
        auto* const reference = registry.references.Find(StringOf(url));
        if (!reference || --reference->count) return;
        registry.references.Remove(reference);
    }
    if (auto* const entry = registry.blobs.Find(StringOf(url))) registry.blobs.Remove(entry);
}

template<typename TBlob>
SharedPointer<TBlob> CreateBlob(const String& contentType) {
    auto blob = Adopt(new TBlob);
    blob.data->contentType = contentType;
    return blob;
}

unsigned long long SizeOf(const BlobItems& items) {
    unsigned long long size = 0;
    for (const BlobItem& item : items) size += static_cast<unsigned long long>(LengthOf(item));
    return size;
}

void AppendRange(BlobItems& target, const BlobItems& source, long long offset, long long length) {
    const std::uint32_t count = source.Size();
    std::uint32_t index = 0;
    if (offset) {
        for (; index < count && offset >= LengthOf(source[index]); ++index) offset -= LengthOf(source[index]);
    }
    for (; index < count && length > 0; ++index) {
        BlobItem part = source[index];
        part.offset += offset;
        part.length = std::min(LengthOf(part) - offset, length);
        length -= part.length;
        offset = 0;
        target.Append(std::move(part));
    }
}

template<typename TRegistry>
void AppendPart(const TRegistry& registry, BlobItems& items, BlobPart& part) {
    if (part.type == BlobPartType::Blob) {
        const auto* const entry = registry.blobs.Find(StringOf(part.url.value));
        if (!entry) return;
        for (const BlobItem& item : entry->blob.data->items) items.Append(item);
        return;
    }
    BlobItem item;
    item.data = Adopt(new DataBuffer);
    item.data.data->bytes.Swap(part.data);
    item.length = item.data.data->bytes.Size();
    items.Append(std::move(item));
}

void AppendParts(GrowableVector<FilePathOrData>& parts, const BlobItems& items) {
    for (const BlobItem& item : items) {
        const bool isFile = item.type == NKWebKit::WebCoreAbi::kBlobDataItemFile;
        parts.Append({isFile ? _ZNKR3WTF6String12isolatedCopyEv(_ZN7WebCore21BlobDataFileReference4pathEv(item.file.data)) : String{}, item.data});
    }
}

template<typename TRegistry>
bool Describe(const TRegistry& registry, const String& address, BlobForFileWriting& description) {
    const URL base{};
    NKWebKit::NetworkAbi::URL url;
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url.value, &base, &address, nullptr);
    const auto* const blob = Find(registry, url.value);
    if (!blob) return false;
    AppendParts(description.parts, blob->items);
    return true;
}

struct DeleteCallable {
    void operator()(WriteCallable* callable) const { callable->vtable->deletingDestructor(callable); }
};

struct FileWrite {
    String path;
    GrowableVector<FilePathOrData> parts;
    std::unique_ptr<WriteCallable, DeleteCallable> completion;
};

bool WriteFile(const FileWrite& write) {
    constexpr int WriteMode = 1;
    constexpr int InvalidHandle = -1;
    int handle = _ZN3WTF14FileSystemImpl8openFileERKNS_6StringENS0_12FileOpenModeENS0_20FileAccessPermissionEb(write.path, WriteMode, true, false);
    if (handle == InvalidHandle) return false;
    const bool isWritten = std::ranges::all_of(write.parts, [&handle](const FilePathOrData& part) {
        if (!part.data.data) return _ZN3WTF14FileSystemImpl30appendFileContentsToFileHandleERKNS_6StringERi(part.path, handle);
        const int length = static_cast<int>(part.data.data->bytes.Size());
        return NKWebKit::WtfAbi::WriteOnce(handle, reinterpret_cast<const char*>(part.data.data->bytes.begin()), length) == length;
    });
    _ZN3WTF14FileSystemImpl9closeFileERi(handle);
    return isWritten;
}

RunLoop& FileWritingRunLoop() {
    static RunLoop& loop = []() -> RunLoop& {
        const auto started = std::make_shared<std::promise<RunLoop*>>();
        auto& thread = NKWebKit::WtfAbi::CreateThread("org.webkit.BlobUtility", [started] {
            started->set_value(_ZN3WTF7RunLoop7currentEv());
            _ZN3WTF7RunLoop3runEv();
        }, NKWebKit::WtfAbi::ThreadType::Unknown);
        NKWebKit::WtfAbi::DetachThread(thread);
        NKWebKit::WtfAbi::DerefThread(thread);
        return *started->get_future().get();
    }();
    return loop;
}

}  // namespace

namespace NKWebKit {

std::uint64_t SizeOfProgramBlob(const URL& url, const char* function) {
    return WithProgramRegistry(function, [&](ProgramRegistry& registry, const auto& vtable) { return vtable.blobSize(&registry, &url); });
}

void VisitBlobData(void* registry, const URL& url, const std::function<void(const BlobItem& item, std::int64_t length)>& visit, const char* function) {
    if (!registry) registry = WithProgramRegistry(function, [](ProgramRegistry& program, const auto& vtable) { return vtable.blobRegistryImpl(&program); });
    if (!registry) return;
    WithRegistry(registry, function, [&](const auto& blobs) {
        const auto* const blob = Find(blobs, url);
        if (!blob) return;
        for (const BlobItem& item : blob->items) visit(item, LengthOf(item));
    });
}

}  // namespace NKWebKit

extern "C" {

void* APS5_VABI _ZN7WebCore12blobRegistryEv() {
    auto& strategies = CheckedGuest(_ZN7WebCore18platformStrategiesEv(), __func__);
    if (!strategies.blobRegistry) strategies.blobRegistry = strategies.vtable->createBlobRegistry(&strategies);
    return strategies.blobRegistry;
}

void APS5_VABI _ZN7WebCore16BlobRegistryImplC1Ev(void* self) {
    WithRegistry(self, __func__, []<typename TRegistry>(TRegistry& registry) { new (&registry) TRegistry{.vtable = &Vtable[2]}; });
}

void APS5_VABI _ZN7WebCore16BlobRegistryImplC2Ev(void* self) {
    _ZN7WebCore16BlobRegistryImplC1Ev(self);
}

void APS5_VABI _ZN7WebCore16BlobRegistryImplC1ERKS0_(void* self, const void* other) {
    WithRegistry(self, __func__, [other, function = __func__]<typename TRegistry>(TRegistry& registry) {
        const TRegistry& source = CheckedGuest(static_cast<const TRegistry*>(other), function);
        new (&registry) TRegistry{.vtable = &Vtable[2]};
        if constexpr (requires { registry.references; }) registry.references = NKWebKit::WtfAbi::CopyTable(source.references);
        registry.blobs = NKWebKit::WtfAbi::CopyTable(source.blobs);
    });
}

void APS5_VABI _ZN7WebCore16BlobRegistryImplC2ERKS0_(void* self, const void* other) {
    _ZN7WebCore16BlobRegistryImplC1ERKS0_(self, other);
}

void APS5_VABI _ZN7WebCore16BlobRegistryImplD1Ev(void* self) {
    WithRegistry(self, __func__, [](auto& registry) {
        registry.blobs.Destroy();
        if constexpr (requires { registry.references; }) registry.references.Destroy();
    });
}

void APS5_VABI _ZN7WebCore16BlobRegistryImplD2Ev(void* self) {
    _ZN7WebCore16BlobRegistryImplD1Ev(self);
}

void APS5_VABI _ZN7WebCore16BlobRegistryImplD0Ev(void* self) {
    _ZN7WebCore16BlobRegistryImplD1Ev(self);
    _ZN3WTF8fastFreeEPv(self);
}

void* APS5_VABI _ZNK7WebCore16BlobRegistryImpl18getBlobDataFromURLERKN3WTF3URLE(const void* self, const URL* url) {
    const URL& address = CheckedGuest(url, __func__);
    return WithRegistry(const_cast<void*>(self), __func__, [&](const auto& registry) -> void* { return Find(registry, address); });
}

unsigned long long APS5_VABI _ZN7WebCore16BlobRegistryImpl8blobSizeERKN3WTF3URLE(void* self, const URL* url) {
    const URL& address = CheckedGuest(url, __func__);
    return WithRegistry(self, __func__, [&](const auto& registry) {
        const auto* const blob = Find(registry, address);
        return blob ? SizeOf(blob->items) : 0;
    });
}

void APS5_VABI _ZN7WebCore16BlobRegistryImpl17unregisterBlobURLERKN3WTF3URLE(void* self, const URL* url) {
    const URL& address = CheckedGuest(url, __func__);
    WithRegistry(self, __func__, [&](auto& registry) { Remove(registry, address); });
}

void APS5_VABI _ZN7WebCore16BlobRegistryImpl15registerBlobURLERKN3WTF3URLES4_(void* self, const URL* url, const URL* sourceURL) {
    LegacyBlobRegistryImpl& registry = LegacyRegistry(self, __func__);
    const URL& address = CheckedGuest(url, __func__);
    const auto* const source = registry.blobs.Find(StringOf(CheckedGuest(sourceURL, __func__)));
    if (source) Store(registry, address, source->blob);
}

void APS5_VABI _ZN7WebCore16BlobRegistryImpl23registerBlobURLForSliceERKN3WTF3URLES4_xx(void* self, const URL* url, const URL* sourceURL, long long start, long long end) {
    LegacyBlobRegistryImpl& registry = LegacyRegistry(self, __func__);
    const URL& address = CheckedGuest(url, __func__);
    const auto* const source = Find(registry, CheckedGuest(sourceURL, __func__));
    if (!source) return;
    const auto size = static_cast<long long>(SizeOf(source->items));
    const auto positionOf = [size](long long position) { return std::clamp(position < 0 ? position + size : position, 0LL, size); };
    const long long first = positionOf(start);
    auto slice = CreateBlob<LegacyBlobData>(source->contentType);
    AppendRange(slice.data->items, source->items, first, positionOf(end) - first);
    Store(registry, address, std::move(slice));
}

void APS5_VABI _ZN7WebCore16BlobRegistryImpl15registerBlobURLERKN3WTF3URLEONS1_6VectorINS_8BlobPartELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_6StringE(
    void* self, const URL* url, GrowableVector<BlobPart>* blobParts, const String* contentType) {
    const URL& address = CheckedGuest(url, __func__);
    auto& parts = CheckedGuest(blobParts, __func__);
    const String& type = CheckedGuest(contentType, __func__);
    WithRegistry(self, __func__, [&]<typename TRegistry>(TRegistry& registry) {
        auto blob = CreateBlob<typename TRegistry::Blob>(type);
        for (BlobPart& part : parts) AppendPart(registry, blob.data->items, part);
        Store(registry, address, std::move(blob));
    });
}

void APS5_VABI _ZN7WebCore16BlobRegistryImpl18appendStorageItemsEPNS_8BlobDataERKN3WTF6VectorINS_12BlobDataItemELm0ENS3_15CrashOnOverflowELm16ENS3_10FastMallocEEExx(
    void* self, void* blobData, const BlobItems* items, long long offset, long long length) {
    const BlobItems& source = CheckedGuest(items, __func__);
    WithRegistry(self, __func__, [&, function = __func__]<typename TRegistry>(const TRegistry&) {
        AppendRange(CheckedGuest(static_cast<typename TRegistry::Blob*>(blobData), function).items, source, offset, length);
    });
}

bool APS5_VABI _ZN7WebCore16BlobRegistryImpl27populateBlobsForFileWritingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERNS2_INS0_18BlobForFileWritingELm0ES4_Lm16ES5_EE(
    void* self, const GrowableVector<String>* blobURLs, GrowableVector<BlobForFileWriting>* blobsForWriting) {
    const auto& addresses = CheckedGuest(blobURLs, __func__);
    auto& descriptions = CheckedGuest(blobsForWriting, __func__);
    return WithRegistry(self, __func__, [&](const auto& registry) {
        return std::ranges::all_of(addresses, [&](const String& address) {
            descriptions.Append({_ZNKR3WTF6String12isolatedCopyEv(&address), {}});
            return Describe(registry, address, descriptions.end()[-1]);
        });
    });
}

void APS5_VABI _ZN7WebCore16BlobRegistryImpl19writeBlobToFilePathERKN3WTF3URLERKNS1_6StringEONS1_8FunctionIFvbEEE(void* self, const URL* blobURL, const String* path, WriteFunction* completionHandler) {
    const URL& address = CheckedGuest(blobURL, __func__);
    const String& target = CheckedGuest(path, __func__);
    WriteCallable*& completion = CheckedGuest(completionHandler, __func__).callable;
    if (!completion) GuestFault_nid_no_patch(__func__);
    WithRegistry(self, __func__, [&](const auto& registry) {
        const auto* const blob = Find(registry, address);
        if (!blob) return completion->vtable->call(completion, false);
        auto write = std::make_shared<FileWrite>();
        write->path = _ZNKR3WTF6String12isolatedCopyEv(&target);
        AppendParts(write->parts, blob->items);
        RunLoop& loop = FileWritingRunLoop();
        write->completion.reset(std::exchange(completion, nullptr));
        NKWebKit::DispatchOnRunLoop(loop, [write = std::move(write)]() mutable {
            const bool isWritten = WriteFile(*write);
            NKWebKit::DispatchOnMainRunLoop([write = std::move(write), isWritten] { write->completion->vtable->call(write->completion.get(), isWritten); });
        });
    });
}

}
