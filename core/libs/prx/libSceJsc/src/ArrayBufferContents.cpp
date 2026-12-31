// Derived from Source/JavaScriptCore/runtime/ArrayBuffer.cpp@c55364d53f971f63a709976f168d932d558b8909
/*
 * Copyright (C) 2009-2020 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from Source/JavaScriptCore/runtime/ArrayBuffer.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libSceJsc/include/ArrayBufferContentsExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

using Jsc::JscAbi::ArrayBuffer;
using Jsc::JscAbi::ArrayBufferContents;
using Jsc::JscAbi::PackedPtrStorage;
using Jsc::JscAbi::SharedArrayBufferContents;
using Jsc::JscAbi::SharedTask;

constexpr unsigned MaxArrayBufferSize = 0x7fffffffu;

template<typename T> T* LoadPacked(const PackedPtrStorage& storage) {
    std::uintptr_t value = 0;
    std::memcpy(&value, storage.data(), storage.size());
    return reinterpret_cast<T*>(value);
}

void StorePacked(PackedPtrStorage& storage, const void* pointer) {
    const auto value = reinterpret_cast<std::uintptr_t>(pointer);
    if (value >> (storage.size() * 8)) throw std::invalid_argument("JSC::ArrayBufferContents: pointer does not fit in 48 bits");
    std::memcpy(storage.data(), &value, storage.size());
}

template<typename T> T* ExchangePacked(PackedPtrStorage& storage, T* pointer) {
    T* old = LoadPacked<T>(storage);
    StorePacked(storage, pointer);
    return old;
}

void Deref(SharedTask* task) {
    if (!task || --task->refCount) return;
    task->refCount = 1;
    task->vptr->deletingDestructor(task);
}

void Ref(SharedArrayBufferContents* shared) {
    if (shared) ++shared->refCount;
}

void Deref(SharedArrayBufferContents* shared) {
    if (!shared || --shared->refCount) return;
    shared->refCount = 1;
    if (SharedTask* destructor = LoadPacked<SharedTask>(shared->destructor)) destructor->vptr->run(destructor, shared->data);
    Deref(ExchangePacked<SharedTask>(shared->destructor, nullptr));
    free_nid_postfix(shared);
}

ArrayBufferContents* Checked(ArrayBufferContents* self, const char* function) {
    if (!self) throw std::invalid_argument(std::string(function) + " requires an ArrayBufferContents");
    return self;
}

ArrayBufferContents LoadContents(const ArrayBufferContents* self, const char* function) {
    ArrayBufferContents local{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&local, self, sizeof(local));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(function) + " requires a readable ArrayBufferContents");
    return local;
}

void StoreContents(ArrayBufferContents* self, const ArrayBufferContents& local, const char* function) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(self, &local, sizeof(local));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(function) + " requires a writable ArrayBufferContents");
}

void Destroy(ArrayBufferContents& self) {
    if (SharedTask* destructor = LoadPacked<SharedTask>(self.destructor)) destructor->vptr->run(destructor, self.data);
}

void Reset(ArrayBufferContents& self) {
    self.data = nullptr;
    Deref(ExchangePacked<SharedTask>(self.destructor, nullptr));
    Deref(ExchangePacked<SharedArrayBufferContents>(self.shared, nullptr));
    self.sizeInBytes = 0;
}

void Clear(ArrayBufferContents* self, const char* function) {
    ArrayBufferContents local = LoadContents(self, function);
    Destroy(local);
    local.data = nullptr;
    SharedTask* destructor = ExchangePacked<SharedTask>(local.destructor, nullptr);
    SharedArrayBufferContents* shared = ExchangePacked<SharedArrayBufferContents>(local.shared, nullptr);
    local.sizeInBytes = 0;
    StoreContents(self, local, function);
    Deref(destructor);
    Deref(shared);
}

void TransferTo(ArrayBufferContents* self, ArrayBufferContents* other, const char* function) {
    Clear(other, function);
    ArrayBufferContents source = LoadContents(self, function);
    ArrayBufferContents target = LoadContents(other, function);
    target.data = source.data;
    target.sizeInBytes = source.sizeInBytes;
    if (target.sizeInBytes > MaxArrayBufferSize) {
        StoreContents(other, target, function);
        throw std::length_error("JSC::ArrayBufferContents: size exceeds MAX_ARRAY_BUFFER_SIZE");
    }
    SharedTask* moved = ExchangePacked<SharedTask>(source.destructor, nullptr);
    SharedTask* oldDestructor = ExchangePacked(target.destructor, moved);
    SharedArrayBufferContents* shared = LoadPacked<SharedArrayBufferContents>(source.shared);
    Ref(shared);
    SharedArrayBufferContents* oldShared = ExchangePacked(target.shared, shared);
    StoreContents(self, source, function);
    StoreContents(other, target, function);
    Deref(oldDestructor);
    Deref(oldShared);
    source = LoadContents(self, function);
    source.data = nullptr;
    SharedTask* resetDestructor = ExchangePacked<SharedTask>(source.destructor, nullptr);
    SharedArrayBufferContents* resetShared = ExchangePacked<SharedArrayBufferContents>(source.shared, nullptr);
    source.sizeInBytes = 0;
    StoreContents(self, source, function);
    Deref(resetDestructor);
    Deref(resetShared);
}

void Construct(ArrayBufferContents* self, const char* function) {
    ArrayBufferContents* contents = Checked(self, function);
    ArrayBufferContents local{};
    StoreContents(contents, local, function);
}

void MoveConstruct(ArrayBufferContents* self, ArrayBufferContents* other, const char* function) {
    ArrayBufferContents* target = Checked(self, function);
    ArrayBufferContents* source = Checked(other, function);
    LoadContents(source, function);
    Construct(target, function);
    TransferTo(source, target, function);
}

void Destruct(ArrayBufferContents* self, const char* function) {
    ArrayBufferContents* contents = Checked(self, function);
    ArrayBufferContents local = LoadContents(contents, function);
    Destroy(local);
    SharedArrayBufferContents* shared = ExchangePacked<SharedArrayBufferContents>(local.shared, nullptr);
    SharedTask* destructor = ExchangePacked<SharedTask>(local.destructor, nullptr);
    StoreContents(contents, local, function);
    Deref(shared);
    Deref(destructor);
}

} // namespace

extern "C" {

void APS5_VABI _ZN3JSC19ArrayBufferContentsC1Ev(ArrayBufferContents* self) {
    Construct(self, __func__);
}

void APS5_VABI _ZN3JSC19ArrayBufferContentsC2Ev(ArrayBufferContents* self) {
    Construct(self, __func__);
}

void APS5_VABI _ZN3JSC19ArrayBufferContentsC1EOS0_(ArrayBufferContents* self, ArrayBufferContents* other) {
    MoveConstruct(self, other, __func__);
}

void APS5_VABI _ZN3JSC19ArrayBufferContentsC2EOS0_(ArrayBufferContents* self, ArrayBufferContents* other) {
    MoveConstruct(self, other, __func__);
}

ArrayBufferContents* APS5_VABI _ZN3JSC19ArrayBufferContentsaSEOS0_(ArrayBufferContents* self, ArrayBufferContents* other) {
    TransferTo(Checked(other, __func__), Checked(self, __func__), __func__);
    return self;
}

void APS5_VABI _ZN3JSC19ArrayBufferContentsD1Ev(ArrayBufferContents* self) {
    Destruct(self, __func__);
}

void APS5_VABI _ZN3JSC19ArrayBufferContentsD2Ev(ArrayBufferContents* self) {
    Destruct(self, __func__);
}

void APS5_VABI _ZN3JSC19ArrayBufferContents5clearEv(ArrayBufferContents* self) {
    Clear(Checked(self, __func__), __func__);
}

const char* APS5_VABI _ZN3JSC23errorMesasgeForTransferEPNS_11ArrayBufferE(ArrayBuffer* buffer) {
    if (!buffer) throw std::invalid_argument(std::string(__func__) + " requires an ArrayBuffer");
    const int savedErrno = errno;
    ArrayBuffer local{};
    if (!GuestCopyIn_nid_no_patch(&local, buffer, sizeof(local))) {
        errno = savedErrno;
        throw std::invalid_argument(std::string(__func__) + " requires a readable ArrayBuffer");
    }
    errno = savedErrno;
    if (LoadPacked<SharedArrayBufferContents>(local.contents.shared)) return "Cannot transfer a SharedArrayBuffer";
    if (local.isWasmMemory) return "Cannot transfer a WebAssembly.Memory";
    return "Cannot transfer an ArrayBuffer whose backing store has been accessed by the JavaScriptCore C API";
}

}
