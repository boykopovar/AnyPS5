#ifndef CORE_SHADER_RECOMPILER_SHAREDLIST_HPP
#define CORE_SHADER_RECOMPILER_SHAREDLIST_HPP

#include <atomic>
#include <compare>
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace ShaderRecompiler {

inline bool SharesResultBindings() {
    static const bool shares = std::getenv("APS5_NO_SHARED_RESULT_BINDINGS") == nullptr;
    return shares;
}

template<typename TValue>
class SharedList {
    template<bool Constant>
    class Iterator {
        using List = std::conditional_t<Constant, const SharedList, SharedList>;

    public:
        using iterator_category = std::random_access_iterator_tag;
        using value_type = TValue;
        using difference_type = std::ptrdiff_t;
        using reference = std::conditional_t<Constant, const TValue&, TValue&>;
        using pointer = std::add_pointer_t<reference>;

        Iterator() = default;
        Iterator(List* list, difference_type index) : list(list), index(index) {}
        operator Iterator<true>() const requires(!Constant) { return {list, index}; }

        reference operator*() const { return (*list)[static_cast<std::size_t>(index)]; }
        pointer operator->() const { return &**this; }
        reference operator[](difference_type offset) const { return *(*this + offset); }
        Iterator& operator++() { return *this += 1; }
        Iterator& operator--() { return *this -= 1; }
        Iterator operator++(int) { return std::exchange(*this, *this + 1); }
        Iterator operator--(int) { return std::exchange(*this, *this - 1); }
        Iterator& operator+=(difference_type offset) {
            index += offset;
            return *this;
        }
        Iterator& operator-=(difference_type offset) { return *this += -offset; }
        friend Iterator operator+(Iterator at, difference_type offset) { return at += offset; }
        friend Iterator operator+(difference_type offset, Iterator at) { return at += offset; }
        friend Iterator operator-(Iterator at, difference_type offset) { return at -= offset; }
        friend difference_type operator-(const Iterator& left, const Iterator& right) { return left.index - right.index; }
        friend bool operator==(const Iterator& left, const Iterator& right) { return left.index == right.index; }
        friend auto operator<=>(const Iterator& left, const Iterator& right) { return left.index <=> right.index; }

    private:
        List* list = nullptr;
        difference_type index = 0;
    };

public:
    using value_type = TValue;
    using size_type = std::size_t;
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    SharedList() = default;
    SharedList(std::initializer_list<TValue> values) {
        reserve(values.size());
        for (const auto& value : values) push_back(value);
    }
    SharedList(std::vector<TValue> values) {
        reserve(values.size());
        for (auto& value : values) push_back(std::move(value));
    }
    SharedList(const SharedList& other) : shared(other.shared && SharesResultBindings()) {
        if (shared) {
            items = other.items;
            return;
        }
        items.reserve(other.items.size());
        for (const auto& item : other.items) items.push_back(std::make_shared<TValue>(*item));
    }
    SharedList(SharedList&& other) noexcept : items(std::move(other.items)), shared(std::exchange(other.shared, false)) {}
    SharedList& operator=(SharedList other) noexcept {
        items = std::move(other.items);
        shared = other.shared;
        return *this;
    }
    ~SharedList() = default;

    std::size_t size() const { return items.size(); }
    bool empty() const { return items.empty(); }
    std::size_t Bytes() const { return items.capacity() * sizeof(items[0]) + items.size() * sizeof(TValue); }
    void Share() { shared = true; }
    bool SharesItem(const SharedList& other, std::size_t index) const { return items.at(index) == other.items.at(index); }

    const TValue& operator[](std::size_t index) const { return *items[index]; }
    TValue& operator[](std::size_t index) { return own(items[index]); }
    const TValue& at(std::size_t index) const { return *items.at(index); }
    TValue& at(std::size_t index) { return own(items.at(index)); }
    const TValue& front() const { return *items.front(); }
    TValue& front() { return own(items.front()); }
    const TValue& back() const { return *items.back(); }
    TValue& back() { return own(items.back()); }
    const_iterator begin() const { return {this, 0}; }
    const_iterator end() const { return {this, static_cast<std::ptrdiff_t>(items.size())}; }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }
    iterator begin() { return {this, 0}; }
    iterator end() { return {this, static_cast<std::ptrdiff_t>(items.size())}; }

    void reserve(std::size_t count) { items.reserve(count); }
    void clear() { items.clear(); }
    void resize(std::size_t count) {
        const auto held = items.size();
        items.resize(count);
        for (auto index = held; index < count; ++index) items[index] = std::make_shared<TValue>();
    }
    template<typename... TArguments>
    TValue& emplace_back(TArguments&&... arguments) {
        shared = false;
        return *items.emplace_back(std::make_shared<TValue>(TValue{std::forward<TArguments>(arguments)...}));
    }
    void push_back(TValue value) { emplace_back(std::move(value)); }
    void pop_back() { items.pop_back(); }
    void erase(const_iterator at) { items.erase(items.begin() + (at - cbegin())); }

private:
    TValue& own(std::shared_ptr<TValue>& item) {
        shared = false;
        if (item.use_count() != 1) item = std::make_shared<TValue>(*item);
        else std::atomic_thread_fence(std::memory_order_acquire);
        return *item;
    }

    std::vector<std::shared_ptr<TValue>> items;
    bool shared = false;
};

}

#endif
