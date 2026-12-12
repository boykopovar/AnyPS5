#ifndef CORE_LIBS_PRX_LIBSCEFREETYPE_INCLUDE_SMALLBUFFER_HPP
#define CORE_LIBS_PRX_LIBSCEFREETYPE_INCLUDE_SMALLBUFFER_HPP

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace FreeType {

template <typename T, std::size_t InlineCapacity>
class SmallBuffer {
public:
    SmallBuffer() = default;
    SmallBuffer(const SmallBuffer&) = delete;
    SmallBuffer& operator=(const SmallBuffer&) = delete;

    void ResizeUninitialized(std::size_t count) {
        if (count <= InlineCapacity) {
            if (size_ > InlineCapacity) {
                std::copy_n(heap_.data(), count, inline_.data());
                heap_.clear();
            }
            size_ = count;
            return;
        }
        if (size_ <= InlineCapacity && size_ > 0) {
            heap_.assign(inline_.data(), inline_.data() + size_);
        }
        heap_.resize(count);
        size_ = count;
    }

    void Resize(std::size_t count) {
        if (count <= InlineCapacity) {
            if (size_ > InlineCapacity) {
                std::copy_n(heap_.data(), count, inline_.data());
                heap_.clear();
            } else if (count > size_) {
                std::fill(inline_.data() + size_, inline_.data() + count, T{});
            }
            size_ = count;
            return;
        }
        if (size_ <= InlineCapacity && size_ > 0) {
            heap_.assign(inline_.data(), inline_.data() + size_);
        }
        heap_.resize(count);
        size_ = count;
    }

    void Assign(std::size_t count, const T& value) {
        if (count <= InlineCapacity) {
            if (!heap_.empty()) heap_.clear();
            std::fill_n(inline_.data(), count, value);
            size_ = count;
            return;
        }
        heap_.assign(count, value);
        size_ = count;
    }

    T* Data() {
        if (size_ == 0) return nullptr;
        return size_ <= InlineCapacity ? inline_.data() : heap_.data();
    }

    const T* Data() const {
        if (size_ == 0) return nullptr;
        return size_ <= InlineCapacity ? inline_.data() : heap_.data();
    }

    std::size_t Size() const { return size_; }
    bool Empty() const { return size_ == 0; }

    T& operator[](std::size_t index) { return Data()[index]; }
    const T& operator[](std::size_t index) const { return Data()[index]; }

    T* begin() { return Data(); }
    T* end() { return Data() + size_; }
    const T* begin() const { return Data(); }
    const T* end() const { return Data() + size_; }

private:
    std::size_t size_ = 0;
    std::array<T, InlineCapacity> inline_;
    std::vector<T> heap_;
};

}

#endif
