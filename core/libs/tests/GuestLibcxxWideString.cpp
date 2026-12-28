#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/MallocManagedSize.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

const auto growAndReplace = _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE21__grow_by_and_replaceEmmmmmmPKw_nid_postfix;
const auto reserve = _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE7reserveEm_nid_postfix;
const auto resize = _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEE6resizeEmw_nid_postfix;
const auto assign = _ZNSt3__112basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEEaSERKS5__nid_postfix;

constexpr std::uint64_t MaximumSize = UINT64_MAX / 2 - 16;

struct Fields {
    std::uint64_t taggedAllocation;
    std::uint64_t size;
    const char16_t* data;
};

struct WideString {
    alignas(8) std::array<std::uint16_t, 12> words{};

    WideString() = default;
    explicit WideString(const std::u16string& text) {
        if (text.size() <= 10) {
            words[0] = static_cast<std::uint16_t>(2 * text.size());
            std::memcpy(words.data() + 1, text.c_str(), 2 * text.size() + 2);
            return;
        }
        const auto allocation = (text.size() + 2) & ~std::uint64_t{1};
        auto* const data = static_cast<char16_t*>(_Znwm_nid_postfix(2 * allocation));
        std::memcpy(data, text.c_str(), 2 * text.size() + 2);
        const Fields fields{allocation | 1, text.size(), data};
        std::memcpy(words.data(), &fields, sizeof(fields));
    }
    WideString(const WideString&) = delete;
    WideString& operator=(const WideString&) = delete;
    ~WideString() {
        if (IsLong()) _ZdlPv_nid_postfix(const_cast<char16_t*>(Long().data));
    }

    bool IsLong() const { return (words[0] & 1) != 0; }
    Fields Long() const {
        Fields fields;
        std::memcpy(&fields, words.data(), sizeof(fields));
        return fields;
    }
    std::uint64_t Capacity() const { return IsLong() ? (Long().taggedAllocation & ~std::uint64_t{1}) - 1 : 10; }
    std::u16string Text() const {
        const auto size = IsLong() ? Long().size : (words[0] & 0xffu) >> 1u;
        const auto* const data = IsLong() ? Long().data : reinterpret_cast<const char16_t*>(words.data() + 1);
        Require(size <= Capacity() && data[size] == 0);
        return {data, size};
    }
};

static_assert(sizeof(WideString) == sizeof(Fields));

std::u16string Sample(std::size_t size) {
    std::u16string text;
    for (std::size_t i = 0; i < size; ++i) text.push_back(i % 7 == 3 ? u'\0' : static_cast<char16_t>(0x20ac + 257 * i));
    return text;
}

std::uint64_t BytesInUse() {
    MallocManagedSize stats{};
    stats.size = sizeof(stats);
    stats.version = 1;
    Require(malloc_stats_fast_nid_postfix(&stats) == 0);
    return stats.currentInuseSize;
}

template <typename TError, typename TAction>
void RequireThrows(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const TError&) {
        thrown = true;
    }
    Require(thrown, location);
}

std::uint64_t Recommended(std::uint64_t size) {
    return size <= 10 ? 10 : (size + 8) / 8 * 8 - 1;
}

void TestResize() {
    for (const std::size_t before : {0u, 1u, 10u, 11u, 15u, 40u, 5000u}) {
        for (const std::size_t after : {0u, 1u, 9u, 10u, 11u, 15u, 16u, 20u, 21u, 41u, 79u, 81u, 5000u, 9000u}) {
            WideString string(Sample(before));
            const auto capacity = string.Capacity();
            const auto* const data = string.IsLong() ? string.Long().data : nullptr;
            auto expected = Sample(before);
            expected.resize(after, u'\xd834');
            resize(string.words.data(), after, 0xd834);
            Require(string.Text() == expected);
            if (after <= capacity) Require(string.Capacity() == capacity && (!data || string.Long().data == data));
            else Require(string.Capacity() == Recommended(std::max<std::uint64_t>(after, 2 * capacity)));
        }
    }
    WideString string(Sample(4));
    RequireThrows<std::length_error>([&] { resize(string.words.data(), MaximumSize + 1, 0); });
    RequireThrows<std::length_error>([&] { resize(string.words.data(), UINT64_MAX, 0); });
    RequireThrows<std::bad_alloc>([&] { resize(string.words.data(), MaximumSize, 0); });
    Require(!string.IsLong() && string.Text() == Sample(4));
}

void TestReserve() {
    for (const std::size_t size : {0u, 7u, 10u, 11u, 30u, 3000u}) {
        for (const std::uint64_t requested : {0u, 5u, 10u, 11u, 15u, 16u, 31u, 32u, 4000u}) {
            WideString string(Sample(size));
            const auto before = string.words;
            const auto capacity = string.Capacity();
            reserve(string.words.data(), requested);
            Require(string.Text() == Sample(size));
            if (requested <= capacity) Require(string.words == before);
            else Require(string.IsLong() && string.Capacity() == Recommended(requested));
        }
    }
    WideString string(Sample(3));
    RequireThrows<std::length_error>([&] { reserve(string.words.data(), MaximumSize + 1); });
    RequireThrows<std::bad_alloc>([&] { reserve(string.words.data(), MaximumSize); });
    Require(!string.IsLong() && string.Text() == Sample(3));
}

void TestAssignment() {
    for (const std::size_t before : {0u, 10u, 11u, 40u}) {
        for (const std::size_t after : {0u, 3u, 10u, 11u, 12u, 25u, 41u, 100u, 5000u}) {
            WideString target(Sample(before));
            const WideString source(Sample(after));
            const auto original = source.words;
            const auto capacity = target.Capacity();
            Require(assign(target.words.data(), source.words.data()) == target.words.data());
            Require(target.Text() == Sample(after) && source.words == original && source.Text() == Sample(after));
            if (after <= capacity) Require(target.Capacity() == capacity);
            else Require(target.Capacity() == Recommended(std::max<std::uint64_t>(after, 2 * capacity)));
        }
    }
    WideString longWithShortText(Sample(30));
    resize(longWithShortText.words.data(), 4, 0);
    WideString target(Sample(2));
    assign(target.words.data(), longWithShortText.words.data());
    Require(!target.IsLong() && target.Text() == Sample(4));
    WideString string(Sample(30));
    const auto before = string.words;
    Require(assign(string.words.data(), string.words.data()) == string.words.data() && string.words == before);
}

void TestGrowAndReplace() {
    const auto added = Sample(17);
    for (const std::size_t size : {0u, 6u, 10u, 11u, 33u}) {
        for (const std::size_t copied : {std::size_t{0}, size / 2, size}) {
            for (const std::size_t deleted : {std::size_t{0}, (size - copied) / 2, size - copied}) {
                WideString string(Sample(size));
                const auto capacity = string.Capacity();
                auto expected = Sample(size);
                expected.replace(copied, deleted, added);
                growAndReplace(string.words.data(), capacity, 20, size, copied, deleted, added.size(),
                               reinterpret_cast<const std::uint16_t*>(added.data()));
                Require(string.IsLong() && string.Text() == expected);
                Require(string.Capacity() == Recommended(std::max<std::uint64_t>(capacity + 20, 2 * capacity)));
            }
        }
    }
    WideString self(Sample(20));
    auto expected = Sample(20);
    expected.insert(5, Sample(20).substr(2, 9));
    growAndReplace(self.words.data(), self.Capacity(), 10, 20, 5, 0, 9, reinterpret_cast<const std::uint16_t*>(self.Long().data) + 2);
    Require(self.Text() == expected);

    WideString string(Sample(10));
    RequireThrows<std::length_error>([&] { growAndReplace(string.words.data(), 10, MaximumSize - 10, 10, 10, 0, 0, nullptr); });
    RequireThrows<std::invalid_argument>([&] { growAndReplace(string.words.data(), 11, 5, 10, 10, 0, 0, nullptr); });
    RequireThrows<std::invalid_argument>([&] { growAndReplace(string.words.data(), 10, 5, 10, 8, 3, 0, nullptr); });
    RequireThrows<std::invalid_argument>([&] { growAndReplace(string.words.data(), 10, 5, 10, 10, 0, 1, nullptr); });
    Require(string.Text() == Sample(10));
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    const auto before = BytesInUse();
    for (const auto test : {TestResize, TestReserve, TestAssignment, TestGrowAndReplace}) {
        test();
        Require(BytesInUse() == before);
    }
    std::puts("libc++ wide string tests passed");
    return 0;
}
