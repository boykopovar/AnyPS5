// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
*****************************************************************************************
* Copyright (C) 2015, International Business Machines
* Corporation and others. All Rights Reserved.
*****************************************************************************************
*/
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/i18n/ufieldpositer.cpp

#include "prx/libSceIcu/FieldPositionIteratorInternal.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "fphdlimp.h"
#include "unicode/fpositer.h"
#include "unicode/ufieldpositer.h"
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <unordered_map>
#include <utility>

namespace {

struct IteratorSlot {
    UFieldPositionIterator* handle;
    std::mutex mutex;
    bool closed = false;
    explicit IteratorSlot(UFieldPositionIterator* iter) : handle(iter) {}
    ~IteratorSlot() {
        if (handle) ufieldpositer_close(handle);
    }
};

std::mutex iteratorMutex;
std::unordered_map<UFieldPositionIterator*, std::shared_ptr<IteratorSlot>> iterators;

std::shared_ptr<IteratorSlot> LookupIterator(UFieldPositionIterator* fpositer, const char* caller) {
    const std::lock_guard lock(iteratorMutex);
    const auto it = iterators.find(fpositer);
    if (it == iterators.end()) NotImplemented_nid_no_patch(caller);
    return it->second;
}

void WriteStatus(std::int32_t* destination, std::int32_t previous, std::int32_t value, const char* function) {
    if (value != previous && !GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) {
        NotImplemented_nid_no_patch(function);
    }
}

}

namespace Icu {

StagingFieldPositionIterator::~StagingFieldPositionIterator() {
    Reset();
}

StagingFieldPositionIterator::StagingFieldPositionIterator(StagingFieldPositionIterator&& other) noexcept
    : native(other.native) {
    other.native = nullptr;
}

StagingFieldPositionIterator& StagingFieldPositionIterator::operator=(StagingFieldPositionIterator&& other) noexcept {
    if (this != &other) {
        Reset(other.native);
        other.native = nullptr;
    }
    return *this;
}

void StagingFieldPositionIterator::Reset(void* replacement) noexcept {
    if (native) ufieldpositer_close(static_cast<UFieldPositionIterator*>(native));
    native = replacement;
}

FieldPositionIteratorLock AcquireFieldPositionIterator(UFieldPositionIterator* fpositer, const char* caller) {
    auto slot = LookupIterator(fpositer, caller);
    std::unique_lock<std::mutex> slotLock(slot->mutex);
    if (slot->closed) NotImplemented_nid_no_patch(caller);
    return FieldPositionIteratorLock{std::move(slot), std::move(slotLock)};
}

StagingFieldPositionIterator CreateStagingFieldPositionIterator(std::int32_t* status) {
    auto error = static_cast<UErrorCode>(*status);
    StagingFieldPositionIterator staging;
    staging.native = ufieldpositer_open(&error);
    *status = static_cast<std::int32_t>(error);
    return staging;
}

void CommitFieldPositionIterator(FieldPositionIteratorLock& locked, StagingFieldPositionIterator& staging) noexcept {
    auto* slot = static_cast<IteratorSlot*>(locked.owner.get());
    auto* target = reinterpret_cast<icu::FieldPositionIterator*>(slot->handle);
    auto* source = reinterpret_cast<icu::FieldPositionIterator*>(staging.native);
    UErrorCode status = U_ZERO_ERROR;
    {
        icu::FieldPositionIteratorHandler handler(target, status);
        icu::FieldPosition field;
        while (source->next(field)) {
            handler.addAttribute(field.getField(), field.getBeginIndex(), field.getEndIndex());
        }
        handler.getError(status);
    }
}

}

extern "C" {

void APS5_VABI ufieldpositer_close_nid_postfix(UFieldPositionIterator* fpositer) {
    if (!fpositer) return;
    std::shared_ptr<IteratorSlot> slot;
    {
        const std::lock_guard lock(iteratorMutex);
        const auto it = iterators.find(fpositer);
        if (it == iterators.end()) NotImplemented_nid_no_patch(__func__);
        slot = std::move(it->second);
        iterators.erase(it);
    }
    const std::lock_guard slotLock(slot->mutex);
    slot->closed = true;
}

UFieldPositionIterator* APS5_VABI ufieldpositer_open_nid_postfix(std::int32_t* status) {
    std::int32_t previous = 0;
    if (!GuestCopyIn_nid_no_patch(&previous, status, sizeof(previous))) NotImplemented_nid_no_patch(__func__);
    if (previous > 0) return nullptr;
    auto error = static_cast<UErrorCode>(previous);
    std::unique_ptr<UFieldPositionIterator, decltype(&ufieldpositer_close)> iterator(ufieldpositer_open(&error),
                                                                                 &ufieldpositer_close);
    WriteStatus(status, previous, error, __func__);
    if (!iterator) return nullptr;
    try {
        UFieldPositionIterator* raw = iterator.get();
        auto slot = std::make_shared<IteratorSlot>(raw);
        iterator.release();
        const std::lock_guard lock(iteratorMutex);
        iterators.emplace(raw, std::move(slot));
        return raw;
    } catch (const std::bad_alloc&) {
        WriteStatus(status, previous, U_MEMORY_ALLOCATION_ERROR, __func__);
        return nullptr;
    }
}

std::int32_t APS5_VABI ufieldpositer_next_nid_postfix(UFieldPositionIterator* fpositer, std::int32_t* beginIndex,
                                                    std::int32_t* endIndex) {
    const auto slot = LookupIterator(fpositer, __func__);
    const std::lock_guard slotLock(slot->mutex);
    if (slot->closed) NotImplemented_nid_no_patch(__func__);
    icu::FieldPosition field;
    if (!reinterpret_cast<icu::FieldPositionIterator*>(slot->handle)->next(field)) return -1;
    const GuestArena::HostWrite beginAccess(beginIndex, beginIndex ? sizeof(*beginIndex) : 0);
    const GuestArena::HostWrite endAccess(endIndex, endIndex ? sizeof(*endIndex) : 0);
    if (!beginAccess.Open() || !endAccess.Open() ||
        (beginIndex && !GuestWritable_nid_no_patch(beginIndex, sizeof(*beginIndex))) ||
        (endIndex && !GuestWritable_nid_no_patch(endIndex, sizeof(*endIndex)))) {
        NotImplemented_nid_no_patch(__func__);
    }
    const std::int32_t begin = field.getBeginIndex();
    const std::int32_t end = field.getEndIndex();
    if ((beginIndex && !GuestCopyOut_nid_no_patch(beginIndex, &begin, sizeof(begin))) ||
        (endIndex && !GuestCopyOut_nid_no_patch(endIndex, &end, sizeof(end)))) {
        NotImplemented_nid_no_patch(__func__);
    }
    return field.getField();
}

}
