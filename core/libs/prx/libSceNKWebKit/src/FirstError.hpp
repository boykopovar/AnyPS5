#pragma once

#include <exception>

namespace NKWebKit {

class FirstError {
public:
    template <typename TStep>
    void Keep(TStep&& step) {
        try {
            step();
        } catch (...) {
            if (!first) first = std::current_exception();
        }
    }

    explicit operator bool() const { return first != nullptr; }

    void Throw() const {
        if (first) std::rethrow_exception(first);
    }

private:
    std::exception_ptr first;
};

}  // namespace NKWebKit
