#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstddef>
#include <memory>
#include <new>
#include <utility>

namespace NKWebKit::WtfAbi {

template<typename T>
class ProgramOptional {
public:
    ProgramOptional() : storage{} {}
    ProgramOptional(const ProgramOptional&) = delete;
    ProgramOptional& operator=(const ProgramOptional&) = delete;
    ~ProgramOptional() { Reset(); }

    bool HasValue() const { return *reinterpret_cast<const bool*>(storage + FlagOffset()); }
    T& Value() { return *reinterpret_cast<T*>(storage + ValueOffset()); }
    void Set(T&& value) {
        Reset();
        new (storage + ValueOffset()) T(std::move(value));
        SetFlag(true);
    }
    void Reset() {
        if (!HasValue()) return;
        SetFlag(false);
        std::destroy_at(&Value());
    }

private:
    static bool IsFlagFirst() { return ProgramWebKitVersion() == WebKitVersion::V610; }
    static std::size_t FlagOffset() { return IsFlagFirst() ? 0 : sizeof(T); }
    static std::size_t ValueOffset() { return IsFlagFirst() ? alignof(T) : 0; }
    void SetFlag(bool flag) { *reinterpret_cast<bool*>(storage + FlagOffset()) = flag; }

    alignas(T) unsigned char storage[sizeof(T) + alignof(T)];
};

}  // namespace NKWebKit::WtfAbi
