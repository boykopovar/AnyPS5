#pragma once

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>
#include <new>

template<typename Result>
class ReturnedObject {
public:
    template<typename Function, typename... Arguments>
    explicit ReturnedObject(Function function, Arguments... arguments) {
        std::memset(m_storage, untouched, sizeof(m_storage));
        const void* const returned = function(m_storage, arguments...);
        const bool isInBounds = std::all_of(m_storage + sizeof(Result), std::end(m_storage), [](unsigned char byte) { return byte == untouched; });
        if (returned == m_storage && isInBounds) return;
        std::fprintf(stderr, "A returned object is not at its result pointer or too long\n");
        std::abort();
    }

    ReturnedObject(const ReturnedObject&) = delete;
    ReturnedObject& operator=(const ReturnedObject&) = delete;

    ~ReturnedObject() { std::destroy_at(Get()); }

    Result& operator*() { return *Get(); }
    Result* operator->() { return Get(); }

private:
    static constexpr unsigned char untouched = 0xA5;

    Result* Get() { return std::launder(reinterpret_cast<Result*>(m_storage)); }

    alignas(Result) unsigned char m_storage[sizeof(Result) + 16];
};
