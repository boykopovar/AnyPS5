#pragma once

#include "prx/libSceNKWebKit/src/FastAllocated.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>

namespace NKWebKit::WtfAbi {

template<typename TElement, std::uint32_t InlineCapacity = 0>
class GrowableVector {
public:
    GrowableVector() : m_buffer(InlineBuffer()) {}
    GrowableVector(GrowableVector&& other) noexcept : GrowableVector() { Swap(other); }
    GrowableVector(const GrowableVector&) = delete;
    GrowableVector& operator=(const GrowableVector&) = delete;
    ~GrowableVector() {
        std::destroy(begin(), end());
        Release(m_buffer);
    }

    std::uint32_t Size() const { return m_size; }
    std::uint32_t Capacity() const { return m_capacity; }
    TElement* begin() { return m_buffer; }
    TElement* end() { return m_buffer + m_size; }
    const TElement* begin() const { return m_buffer; }
    const TElement* end() const { return m_buffer + m_size; }
    TElement& operator[](std::size_t index) { return m_buffer[index]; }
    const TElement& operator[](std::size_t index) const { return m_buffer[index]; }

    void Append(TElement element) {
        if (m_size == m_capacity) Expand(static_cast<std::size_t>(m_size) + 1);
        new (static_cast<void*>(end())) TElement(std::move(element));
        ++m_size;
    }

    void Append(const TElement* elements, std::size_t count) {
        static_assert(std::is_trivially_copyable_v<TElement>);
        const std::size_t newSize = m_size + count;
        if (newSize > m_capacity) Expand(newSize);
        if (count) std::memcpy(end(), elements, count * sizeof(TElement));
        m_size = static_cast<std::uint32_t>(newSize);
    }

    void Reserve(std::size_t capacity) {
        if (capacity <= m_capacity) return;
        if (capacity > std::numeric_limits<std::uint32_t>::max() / sizeof(TElement)) GuestFault_nid_no_patch(__func__);
        TElement* const oldBuffer = m_buffer;
        auto* const newBuffer = static_cast<TElement*>(FastAllocated::operator new(capacity * sizeof(TElement)));
        std::uninitialized_move_n(oldBuffer, m_size, newBuffer);
        std::destroy_n(oldBuffer, m_size);
        Release(oldBuffer);
        m_buffer = newBuffer;
        m_capacity = static_cast<std::uint32_t>(capacity);
    }

    void Resize(std::size_t size) {
        static_assert(std::is_trivially_copyable_v<TElement>);
        Reserve(size);
        m_size = static_cast<std::uint32_t>(size);
    }

    void Remove(TElement* element) {
        std::destroy_at(element);
        for (TElement* next = element + 1; next != end(); ++next) {
            new (static_cast<void*>(next - 1)) TElement(std::move(*next));
            std::destroy_at(next);
        }
        --m_size;
    }

    void Clear() {
        std::destroy(begin(), end());
        m_size = 0;
        if (m_buffer == InlineBuffer()) return;
        Release(m_buffer);
        m_buffer = InlineBuffer();
        m_capacity = InlineCapacity;
    }

    void ShrinkToFit() requires(InlineCapacity == 0) {
        if (m_capacity == m_size) return;
        GrowableVector exact;
        exact.Reserve(m_size);
        std::uninitialized_move_n(m_buffer, m_size, exact.m_buffer);
        exact.m_size = m_size;
        Swap(exact);
    }

    void Swap(GrowableVector& other) {
        if (this == &other) return;
        const bool isInline = InlineCapacity && m_buffer == InlineBuffer();
        const bool isOtherInline = InlineCapacity && other.m_buffer == other.InlineBuffer();
        if constexpr (InlineCapacity != 0) SwapInline(other, isInline ? m_size : 0, isOtherInline ? other.m_size : 0);
        TElement* const buffer = isInline ? other.InlineBuffer() : m_buffer;
        m_buffer = isOtherInline ? InlineBuffer() : other.m_buffer;
        other.m_buffer = buffer;
        std::swap(m_capacity, other.m_capacity);
        std::swap(m_size, other.m_size);
    }

private:
    static constexpr std::size_t MinimumCapacity = 16;

    struct NoInlineStorage {};
    struct InlineStorage {
        alignas(TElement) std::array<std::byte, sizeof(TElement) * std::max<std::uint32_t>(InlineCapacity, 1)> bytes;
    };

    TElement* InlineBuffer() {
        if constexpr (InlineCapacity == 0) return nullptr;
        else return reinterpret_cast<TElement*>(m_inlineStorage.bytes.data());
    }

    void Expand(std::size_t minimum) {
        const std::size_t grown = static_cast<std::size_t>(m_capacity) + m_capacity / 4 + 1;
        Reserve(std::max({minimum, MinimumCapacity, grown}));
    }

    void Release(TElement* buffer) {
        if (buffer && buffer != InlineBuffer()) FastAllocated::operator delete(buffer);
    }

    void SwapInline(GrowableVector& other, std::size_t size, std::size_t otherSize) {
        TElement* const left = InlineBuffer();
        TElement* const right = other.InlineBuffer();
        const std::size_t common = std::min(size, otherSize);
        for (std::size_t i = 0; i < common; ++i) {
            TElement element(std::move(left[i]));
            std::destroy_at(left + i);
            new (static_cast<void*>(left + i)) TElement(std::move(right[i]));
            std::destroy_at(right + i);
            new (static_cast<void*>(right + i)) TElement(std::move(element));
        }
        std::uninitialized_move(left + common, left + size, right + common);
        std::destroy(left + common, left + size);
        std::uninitialized_move(right + common, right + otherSize, left + common);
        std::destroy(right + common, right + otherSize);
    }

    TElement* m_buffer;
    std::uint32_t m_capacity{InlineCapacity};
    std::uint32_t m_size{0};
    [[no_unique_address]] std::conditional_t<InlineCapacity == 0, NoInlineStorage, InlineStorage> m_inlineStorage;
};

static_assert(sizeof(GrowableVector<std::uint64_t>) == 16);
static_assert(sizeof(GrowableVector<std::uint64_t, 2>) == 32);

}  // namespace NKWebKit::WtfAbi
