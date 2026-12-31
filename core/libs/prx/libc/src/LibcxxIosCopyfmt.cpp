//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// https://github.com/llvm/llvm-project/blob/6009708b4367171ccdbf4b5905cb6a803753fe18/libcxx/src/ios.cpp

#include "prx/libc/include/LibcxxIosCopyfmt.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/LibcxxIosInit.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace {

using GuestLocale::LibcxxLocale;
using Callback = GuestLocale::LibcxxIosCallback;
using IosBase = GuestLocale::LibcxxIosBase;
using Allocation = std::unique_ptr<void, decltype(&free_nid_postfix)>;

constexpr int EraseEvent = 0;
constexpr int CopyFormatEvent = 2;

struct BasicIos {
    IosBase base;
    void* tie;
    int fill;
};

static_assert(offsetof(BasicIos, tie) == 0x88);
static_assert(offsetof(BasicIos, fill) == 0x90);

[[noreturn]] void Inaccessible() {
    throw std::invalid_argument("libc++ copyfmt: inaccessible guest object");
}

template <typename T>
T Read(const T* address) {
    T value{};
    if (!GuestPtr<const T>(address).CopyIn(value)) Inaccessible();
    return value;
}

template <typename T>
void Write(T* address, const T& value) {
    if (!GuestPtr<T>(address).CopyOut(value)) Inaccessible();
}

struct Storage {
    Allocation grown;
    void* active;
};

Storage Reserve(void* current, std::uint64_t capacity, std::uint64_t count, std::size_t size) {
    Storage storage{{nullptr, &free_nid_postfix}, current};
    if (capacity >= count) return storage;
    if (count > SIZE_MAX / size) _ZSt11_Xbad_allocv_nid_postfix();
    storage.grown.reset(malloc_nid_postfix(count * size));
    if (storage.grown == nullptr) _ZSt11_Xbad_allocv_nid_postfix();
    storage.active = storage.grown.get();
    return storage;
}

void CopyArray(const Storage& storage, const void* source, std::uint64_t size) {
    std::array<std::byte, 1024> block{};
    for (std::uint64_t copied = 0; copied < size;) {
        const auto step = std::min<std::uint64_t>(block.size(), size - copied);
        if (!GuestCopyIn_nid_no_patch(block.data(), static_cast<const std::byte*>(source) + copied, step) ||
            !GuestCopyOut_nid_no_patch(static_cast<std::byte*>(storage.active) + copied, block.data(), step))
            Inaccessible();
        copied += step;
    }
}

void Commit(Storage& storage, void* previous) {
    if (storage.grown == nullptr) return;
    storage.grown.release();
    free_nid_postfix(previous);
}

template <typename T>
void* Mutable(const T* array) {
    return const_cast<T*>(array);
}

void CopyFormat(IosBase* ios, const IosBase* other) {
    const auto source = Read(other);
    const auto previous = Read(ios);
    if (previous.locale.imp == nullptr || source.locale.imp == nullptr) Inaccessible();
    auto callbacks = Reserve(Mutable(previous.callbacks), previous.callbackCapacity, source.callbackCount, sizeof(Callback));
    auto indexes = Reserve(Mutable(previous.callbackIndexes), previous.callbackCapacity, source.callbackCount, sizeof(int));
    auto integers = Reserve(previous.integers, previous.integerCapacity, source.integerCount, sizeof(std::int64_t));
    auto pointers = Reserve(previous.pointers, previous.pointerCapacity, source.pointerCount, sizeof(void*));
    CopyArray(callbacks, source.callbacks, source.callbackCount * sizeof(Callback));
    CopyArray(indexes, source.callbackIndexes, source.callbackCount * sizeof(int));
    CopyArray(integers, source.integers, source.integerCount * sizeof(std::int64_t));
    CopyArray(pointers, source.pointers, source.pointerCount * sizeof(void*));

    auto copy = source;
    copy.vtable = previous.vtable;
    copy.state = previous.state;
    copy.exceptions = previous.exceptions;
    copy.buffer = previous.buffer;
    copy.callbacks = static_cast<const Callback*>(callbacks.active);
    copy.callbackIndexes = static_cast<const int*>(indexes.active);
    copy.callbackCapacity = std::max(previous.callbackCapacity, source.callbackCount);
    copy.integers = integers.active;
    copy.integerCapacity = std::max(previous.integerCapacity, source.integerCount);
    copy.pointers = pointers.active;
    copy.pointerCapacity = std::max(previous.pointerCapacity, source.pointerCount);
    Write(ios, copy);
    Commit(callbacks, Mutable(previous.callbacks));
    Commit(indexes, Mutable(previous.callbackIndexes));
    Commit(integers, previous.integers);
    Commit(pointers, previous.pointers);
    LibcxxLocale shared{};
    _ZNSt3__16localeC1ERKS0__nid_postfix(&shared, &source.locale);
    auto released = previous.locale;
    _ZNSt3__16localeD1Ev_nid_postfix(&released);
}

void Notify(IosBase* ios, int event) {
    for (auto index = Read(&ios->callbackCount); index != 0;) {
        --index;
        const auto callback = Read(Read(&ios->callbacks) + index);
        if (callback == nullptr) Inaccessible();
        callback(event, ios, Read(Read(&ios->callbackIndexes) + index));
    }
}

}

extern "C" {

void APS5_VABI _ZNSt3__18ios_base7copyfmtERKS0__nid_postfix(void* self, const void* other) {
    CopyFormat(static_cast<IosBase*>(self), static_cast<const IosBase*>(other));
}

void* APS5_VABI _ZNSt3__19basic_iosIcNS_11char_traitsIcEEE7copyfmtERKS3__nid_postfix(void* self, const void* other) {
    if (self == other) return self;
    if (self == nullptr || other == nullptr) Inaccessible();
    auto* const target = static_cast<BasicIos*>(self);
    const auto* const source = static_cast<const BasicIos*>(other);
    Notify(&target->base, EraseEvent);
    auto* const tie = Read(&source->tie);
    const auto fill = Read(&source->fill);
    CopyFormat(&target->base, &source->base);
    Write(&target->tie, tie);
    Write(&target->fill, fill);
    Notify(&target->base, CopyFormatEvent);
    Write(&target->base.exceptions, Read(&source->base.exceptions));
    _ZNSt3__18ios_base5clearEj_nid_postfix(self, Read(&target->base.state));
    return self;
}

}
