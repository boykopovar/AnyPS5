// Derived from icu4c/source/common/ulist.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ulist.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr std::int32_t MemoryAllocationError = 7;
constexpr int StringTooLong = 63;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

template <typename T>
T ReadObject(const T* source, const char* caller) {
    if (!source) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    T value{};
    const ErrnoGuard savedErrno;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(T)))
        NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    return value;
}

class CheckedWrite {
public:
    CheckedWrite(void* target, std::size_t bytes, const char* caller) : target_(target), bytes_(bytes) {
        if (!target_ || bytes_ == 0) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
        const ErrnoGuard savedErrno;
        guard_.emplace(target_, bytes_);
        if (!guard_->Open() || !GuestWritable_nid_no_patch(target_, bytes_))
            NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    }

    void CopyOut(const void* source, const char* caller) const {
        const ErrnoGuard savedErrno;
        if (!GuestCopyOut_nid_no_patch(target_, source, bytes_))
            NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    }

private:
    std::optional<GuestArena::HostWrite> guard_;
    void* target_{nullptr};
    std::size_t bytes_{0};
};

template <typename T>
void WriteObject(T* target, const T& value, const char* caller) {
    const CheckedWrite write(target, sizeof(T), caller);
    write.CopyOut(&value, caller);
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    Icu::RequireStatus(status);
    return ReadObject(status, caller);
}

void WriteStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    WriteObject(status, value, caller);
}

bool ReadBounded(const char* text, std::size_t maximum, std::string& copy, const char* caller) {
    const ErrnoGuard savedErrno;
    const int result = CopyGuestString_nid_no_patch(text, maximum, copy);
    if (result == StringTooLong) return false;
    if (result != 0) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    return true;
}

std::string ReadString(const char* text, const char* caller) {
    std::string copy;
    std::size_t maximum = 256;
    while (!ReadBounded(text, maximum, copy, caller)) maximum *= 2;
    return copy;
}

UList* ListOf(UEnumeration* enumeration, const char* caller) {
    if (!enumeration) APS5_INVALID_ARG_EX;
    return static_cast<UList*>(ReadObject(enumeration, caller).context);
}

struct AllocatedBlock {
    void* ptr{nullptr};

    ~AllocatedBlock() {
        if (ptr) IcuReleaseMemory_nid_no_patch(ptr);
    }

    void Release() noexcept { ptr = nullptr; }
};

void Remove(UList* list, UList& listCopy, UListNode* node, const UListNode& nodeCopy, const char* caller) {
    if (listCopy.size <= 0) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    if (nodeCopy.previous == node || nodeCopy.next == node) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    if (nodeCopy.previous && nodeCopy.previous == nodeCopy.next) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    const CheckedWrite listWrite(list, sizeof(UList), caller);
    UListNode prevCopy{};
    std::optional<CheckedWrite> prevWrite;
    if (nodeCopy.previous) {
        prevCopy = ReadObject(nodeCopy.previous, caller);
        if (prevCopy.next != node) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
        prevWrite.emplace(nodeCopy.previous, sizeof(UListNode), caller);
    } else if (listCopy.head != node) {
        NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    }
    UListNode nextCopy{};
    std::optional<CheckedWrite> nextWrite;
    if (nodeCopy.next) {
        nextCopy = ReadObject(nodeCopy.next, caller);
        if (nextCopy.previous != node) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
        nextWrite.emplace(nodeCopy.next, sizeof(UListNode), caller);
    } else if (listCopy.tail != node) {
        NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    }
    if (nodeCopy.previous) {
        prevCopy.next = nodeCopy.next;
        prevWrite->CopyOut(&prevCopy, caller);
    } else {
        listCopy.head = nodeCopy.next;
    }
    if (nodeCopy.next) {
        nextCopy.previous = nodeCopy.previous;
        nextWrite->CopyOut(&nextCopy, caller);
    } else {
        listCopy.tail = nodeCopy.previous;
    }
    if (node == listCopy.current) listCopy.current = nodeCopy.next;
    --listCopy.size;
    listWrite.CopyOut(&listCopy, caller);
    if (nodeCopy.forceDelete) IcuReleaseMemory_nid_no_patch(nodeCopy.data);
    IcuReleaseMemory_nid_no_patch(node);
}

}

extern "C" {

UList* APS5_VABI ulist_createEmptyList_nid_postfix(std::int32_t* status) {
    if (ReadStatus(status, __func__) > 0) return nullptr;
    auto* list = static_cast<UList*>(uprv_malloc_nid_postfix(sizeof(UList)));
    if (!list) {
        WriteStatus(status, MemoryAllocationError, __func__);
        return nullptr;
    }
    AllocatedBlock listGuard{list};
    const UList empty{nullptr, nullptr, nullptr, 0};
    WriteObject(list, empty, __func__);
    listGuard.Release();
    return list;
}

void APS5_VABI ulist_addItemEndList_nid_postfix(UList* list, const void* data, std::int8_t forceDelete, std::int32_t* status) {
    if (ReadStatus(status, __func__) > 0 || !list || !data) {
        if (forceDelete) IcuReleaseMemory_nid_no_patch(const_cast<void*>(data));
        return;
    }
    AllocatedBlock dataGuard{forceDelete ? const_cast<void*>(data) : nullptr};
    {
        const UList preList = ReadObject(list, __func__);
        if (preList.size < 0 || preList.size == std::numeric_limits<std::int32_t>::max())
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        const CheckedWrite preListWrite(list, sizeof(UList), __func__);
        if (preList.size == 0) {
            if (preList.head || preList.tail || preList.current) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        } else {
            if (!preList.head || !preList.tail) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            const UListNode preTail = ReadObject(preList.tail, __func__);
            if (preTail.next || (preList.size == 1 && (preList.head != preList.tail || preTail.previous)))
                NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            const CheckedWrite preTailWrite(preList.tail, sizeof(UListNode), __func__);
        }
    }
    auto* node = static_cast<UListNode*>(uprv_malloc_nid_postfix(sizeof(UListNode)));
    if (!node) {
        if (forceDelete) {
            dataGuard.Release();
            IcuReleaseMemory_nid_no_patch(const_cast<void*>(data));
        }
        WriteStatus(status, MemoryAllocationError, __func__);
        return;
    }
    AllocatedBlock nodeGuard{node};
    UList listCopy = ReadObject(list, __func__);
    if (listCopy.size < 0 || listCopy.size == std::numeric_limits<std::int32_t>::max())
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    const CheckedWrite listWrite(list, sizeof(UList), __func__);
    UListNode tailCopy{};
    UListNode originalTail{};
    UListNode* oldTail = nullptr;
    std::optional<CheckedWrite> tailWrite;
    if (listCopy.size == 0) {
        if (listCopy.head || listCopy.tail || listCopy.current) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    } else {
        if (!listCopy.head || !listCopy.tail) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        oldTail = listCopy.tail;
        tailCopy = ReadObject(oldTail, __func__);
        if (tailCopy.next || (listCopy.size == 1 && (listCopy.head != oldTail || tailCopy.previous)))
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        originalTail = tailCopy;
        tailWrite.emplace(oldTail, sizeof(UListNode), __func__);
    }
    const CheckedWrite nodeWrite(node, sizeof(UListNode), __func__);
    const UListNode nodeValue{const_cast<void*>(data), nullptr, oldTail, forceDelete};
    nodeWrite.CopyOut(&nodeValue, __func__);
    if (listCopy.size == 0) {
        listCopy.head = node;
    } else {
        tailCopy.next = node;
        tailWrite->CopyOut(&tailCopy, __func__);
    }
    listCopy.tail = node;
    ++listCopy.size;
    try {
        listWrite.CopyOut(&listCopy, __func__);
    } catch (...) {
        if (oldTail) {
            try {
                const ErrnoGuard savedErrno;
                if (!GuestCopyOut_nid_no_patch(oldTail, &originalTail, sizeof(UListNode))) {
                    nodeGuard.Release();
                    dataGuard.Release();
                }
            } catch (...) {
                nodeGuard.Release();
                dataGuard.Release();
            }
        }
        throw;
    }
    nodeGuard.Release();
    dataGuard.Release();
}

void APS5_VABI ulist_addItemBeginList_nid_postfix(UList* list, const void* data, std::int8_t forceDelete, std::int32_t* status) {
    if (ReadStatus(status, __func__) > 0 || !list || !data) {
        if (forceDelete) IcuReleaseMemory_nid_no_patch(const_cast<void*>(data));
        return;
    }
    AllocatedBlock dataGuard{forceDelete ? const_cast<void*>(data) : nullptr};
    {
        const UList preList = ReadObject(list, __func__);
        if (preList.size < 0 || preList.size == std::numeric_limits<std::int32_t>::max())
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        const CheckedWrite preListWrite(list, sizeof(UList), __func__);
        if (preList.size == 0) {
            if (preList.head || preList.tail || preList.current) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        } else {
            if (!preList.head || !preList.tail) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            const UListNode preHead = ReadObject(preList.head, __func__);
            if (preHead.previous || (preList.size == 1 && (preList.tail != preList.head || preHead.next)))
                NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            const CheckedWrite preHeadWrite(preList.head, sizeof(UListNode), __func__);
        }
    }
    auto* node = static_cast<UListNode*>(uprv_malloc_nid_postfix(sizeof(UListNode)));
    if (!node) {
        if (forceDelete) {
            dataGuard.Release();
            IcuReleaseMemory_nid_no_patch(const_cast<void*>(data));
        }
        WriteStatus(status, MemoryAllocationError, __func__);
        return;
    }
    AllocatedBlock nodeGuard{node};
    UList listCopy = ReadObject(list, __func__);
    if (listCopy.size < 0 || listCopy.size == std::numeric_limits<std::int32_t>::max())
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    const CheckedWrite listWrite(list, sizeof(UList), __func__);
    UListNode headCopy{};
    UListNode originalHead{};
    UListNode* oldHead = nullptr;
    std::optional<CheckedWrite> headWrite;
    if (listCopy.size == 0) {
        if (listCopy.head || listCopy.tail || listCopy.current) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    } else {
        if (!listCopy.head || !listCopy.tail) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        oldHead = listCopy.head;
        headCopy = ReadObject(oldHead, __func__);
        if (headCopy.previous || (listCopy.size == 1 && (listCopy.tail != oldHead || headCopy.next)))
            NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        originalHead = headCopy;
        headWrite.emplace(oldHead, sizeof(UListNode), __func__);
    }
    const CheckedWrite nodeWrite(node, sizeof(UListNode), __func__);
    const UListNode nodeValue{const_cast<void*>(data), oldHead, nullptr, forceDelete};
    nodeWrite.CopyOut(&nodeValue, __func__);
    if (listCopy.size == 0) {
        listCopy.tail = node;
    } else {
        headCopy.previous = node;
        headWrite->CopyOut(&headCopy, __func__);
    }
    listCopy.head = node;
    ++listCopy.size;
    try {
        listWrite.CopyOut(&listCopy, __func__);
    } catch (...) {
        if (oldHead) {
            try {
                const ErrnoGuard savedErrno;
                if (!GuestCopyOut_nid_no_patch(oldHead, &originalHead, sizeof(UListNode))) {
                    nodeGuard.Release();
                    dataGuard.Release();
                }
            } catch (...) {
                nodeGuard.Release();
                dataGuard.Release();
            }
        }
        throw;
    }
    nodeGuard.Release();
    dataGuard.Release();
}

std::int8_t APS5_VABI ulist_containsString_nid_postfix(const UList* list, const char* data, std::int32_t length) {
    if (!list || length < 0) return 0;
    const UList listCopy = ReadObject(list, __func__);
    const auto count = static_cast<std::size_t>(length);
    std::string text;
    bool copied = false;
    std::unordered_set<const UListNode*> visited;
    for (const UListNode* node = listCopy.head; node;) {
        if (!visited.insert(node).second) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        const UListNode nodeCopy = ReadObject(node, __func__);
        node = nodeCopy.next;
        std::string item;
        if (!ReadBounded(static_cast<const char*>(nodeCopy.data), count + 1, item, __func__) || item.size() != count) continue;
        if (count == 0) return 1;
        if (!data) APS5_INVALID_ARG_EX;
        if (!copied) {
            text.resize(count);
            const ErrnoGuard savedErrno;
            const bool readable = GuestCopyIn_nid_no_patch(text.data(), data, count);
            if (!readable) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            copied = true;
        }
        if (item == text) return 1;
    }
    return 0;
}

std::int8_t APS5_VABI ulist_removeString_nid_postfix(UList* list, const char* data) {
    if (!list) return 0;
    UList listCopy = ReadObject(list, __func__);
    if (!listCopy.head) return 0;
    if (!data) APS5_INVALID_ARG_EX;
    const std::string text = ReadString(data, __func__);
    std::unordered_set<const UListNode*> visited;
    UListNode* previous = nullptr;
    UListNode* match = nullptr;
    UListNode matchCopy{};
    for (UListNode* node = listCopy.head; node;) {
        if (!visited.insert(node).second) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        const UListNode nodeCopy = ReadObject(node, __func__);
        if (nodeCopy.previous != previous) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        if (!match) {
            std::string item;
            if (ReadBounded(static_cast<const char*>(nodeCopy.data), text.size() + 1, item, __func__) && item == text) {
                match = node;
                matchCopy = nodeCopy;
            }
        }
        previous = node;
        node = nodeCopy.next;
    }
    if (previous != listCopy.tail) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (!match) return 0;
    Remove(list, listCopy, match, matchCopy, __func__);
    return 1;
}

void* APS5_VABI ulist_getNext_nid_postfix(UList* list) {
    if (!list) return nullptr;
    UList listCopy = ReadObject(list, __func__);
    if (!listCopy.current) return nullptr;
    const UListNode nodeCopy = ReadObject(listCopy.current, __func__);
    const CheckedWrite listWrite(list, sizeof(UList), __func__);
    listCopy.current = nodeCopy.next;
    listWrite.CopyOut(&listCopy, __func__);
    return nodeCopy.data;
}

std::int32_t APS5_VABI ulist_getListSize_nid_postfix(const UList* list) {
    if (!list) return -1;
    return ReadObject(list, __func__).size;
}

void APS5_VABI ulist_resetList_nid_postfix(UList* list) {
    if (!list) return;
    UList listCopy = ReadObject(list, __func__);
    const CheckedWrite listWrite(list, sizeof(UList), __func__);
    listCopy.current = listCopy.head;
    listWrite.CopyOut(&listCopy, __func__);
}

void APS5_VABI ulist_deleteList_nid_postfix(UList* list) {
    if (!list) return;
    const UList listCopy = ReadObject(list, __func__);
    std::vector<std::pair<UListNode*, UListNode>> nodes;
    std::unordered_set<const UListNode*> visited;
    for (UListNode* node = listCopy.head; node;) {
        if (!visited.insert(node).second) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
        const UListNode nodeCopy = ReadObject(node, __func__);
        nodes.emplace_back(node, nodeCopy);
        node = nodeCopy.next;
    }
    for (const auto& [node, nodeCopy] : nodes) {
        if (nodeCopy.forceDelete) IcuReleaseMemory_nid_no_patch(nodeCopy.data);
        IcuReleaseMemory_nid_no_patch(node);
    }
    IcuReleaseMemory_nid_no_patch(list);
}

void APS5_VABI ulist_close_keyword_values_iterator_nid_postfix(UEnumeration* enumeration) {
    if (!enumeration) return;
    const UEnumeration copy = ReadObject(enumeration, __func__);
    ulist_deleteList_nid_postfix(static_cast<UList*>(copy.context));
    IcuReleaseMemory_nid_no_patch(enumeration);
}

std::int32_t APS5_VABI ulist_count_keyword_values_nid_postfix(UEnumeration* enumeration, std::int32_t* status) {
    if (ReadStatus(status, __func__) > 0) return -1;
    return ulist_getListSize_nid_postfix(ListOf(enumeration, __func__));
}

const char* APS5_VABI ulist_next_keyword_value_nid_postfix(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    if (ReadStatus(status, __func__) > 0) return nullptr;
    UList* list = ListOf(enumeration, __func__);
    if (!list) return nullptr;
    UList listCopy = ReadObject(list, __func__);
    if (!listCopy.current) return nullptr;
    const UListNode nodeCopy = ReadObject(listCopy.current, __func__);
    const CheckedWrite listWrite(list, sizeof(UList), __func__);
    const auto* value = static_cast<const char*>(nodeCopy.data);
    if (value && resultLength) {
        const auto length = static_cast<std::int32_t>(ReadString(value, __func__).size());
        const CheckedWrite lengthWrite(resultLength, sizeof(length), __func__);
        lengthWrite.CopyOut(&length, __func__);
    }
    listCopy.current = nodeCopy.next;
    listWrite.CopyOut(&listCopy, __func__);
    return value;
}

void APS5_VABI ulist_reset_keyword_values_iterator_nid_postfix(UEnumeration* enumeration, std::int32_t* status) {
    if (ReadStatus(status, __func__) > 0) return;
    ulist_resetList_nid_postfix(ListOf(enumeration, __func__));
}

UList* APS5_VABI ulist_getListFromEnum_nid_postfix(UEnumeration* enumeration) {
    return ListOf(enumeration, __func__);
}

}
