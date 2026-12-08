#include "prx/libc/include/LibcxxIosInit.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace {

using GuestLocale::LibcxxLocale;

constexpr std::uint32_t BadBit = 0x1;
constexpr std::uint32_t Decimal = 0x2;
constexpr std::uint32_t SkipWhitespace = 0x1000;

constexpr int EraseEvent = 0;
constexpr int ImbueEvent = 1;

using Callback = void (APS5_VABI*)(int event, void* stream, int index);

struct IosBase {
    const void* vtable;
    std::uint32_t flags;
    std::int64_t precision;
    std::int64_t width;
    std::uint32_t state;
    std::uint32_t exceptions;
    void* buffer;
    LibcxxLocale locale;
    const Callback* callbacks;
    const int* callbackIndexes;
    std::uint64_t callbackCount;
    std::uint64_t callbackCapacity;
    void* integers;
    std::uint64_t integerCount;
    std::uint64_t integerCapacity;
    void* pointers;
    std::uint64_t pointerCount;
    std::uint64_t pointerCapacity;
};

static_assert(offsetof(IosBase, precision) == 0x10);
static_assert(offsetof(IosBase, state) == 0x20);
static_assert(offsetof(IosBase, buffer) == 0x28);
static_assert(offsetof(IosBase, locale) == 0x30);
static_assert(offsetof(IosBase, callbackCount) == 0x48);
static_assert(offsetof(IosBase, integers) == 0x58);
static_assert(offsetof(IosBase, pointers) == 0x70);
static_assert(sizeof(IosBase) == 0x88);

[[noreturn]] void Inaccessible() {
    throw std::invalid_argument("libc++ ios_base: inaccessible guest object");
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

class OwnedLocale {
public:
    OwnedLocale() { _ZNSt3__16localeC1Ev_nid_postfix(&locale); }
    explicit OwnedLocale(const LibcxxLocale& other) { _ZNSt3__16localeC1ERKS0__nid_postfix(&locale, &other); }
    explicit OwnedLocale(LibcxxLocale&& other) : locale(other) {}
    ~OwnedLocale() {
        if (locale.imp != nullptr) _ZNSt3__16localeD1Ev_nid_postfix(&locale);
    }
    OwnedLocale(const OwnedLocale&) = delete;
    OwnedLocale& operator=(const OwnedLocale&) = delete;

    const LibcxxLocale& Get() const { return locale; }
    void Release() { locale.imp = nullptr; }

private:
    LibcxxLocale locale{};
};

template <typename T>
T* Member(void* ios, T IosBase::*member) {
    static const IosBase layout{};
    const auto offset = reinterpret_cast<const std::byte*>(&(layout.*member)) - reinterpret_cast<const std::byte*>(&layout);
    return reinterpret_cast<T*>(reinterpret_cast<std::uintptr_t>(ios) + offset);
}

template <typename T>
const T* Member(const void* ios, T IosBase::*member) {
    return Member(const_cast<void*>(ios), member);
}

template <typename T>
const T* Element(const T* array, std::uint64_t index) {
    return reinterpret_cast<const T*>(reinterpret_cast<std::uintptr_t>(array) + index * sizeof(T));
}

void Notify(void* ios, int event) {
    for (auto index = Read(Member(ios, &IosBase::callbackCount)); index != 0;) {
        --index;
        const auto callback = Read(Element(Read(Member(ios, &IosBase::callbacks)), index));
        if (callback == nullptr) Inaccessible();
        callback(event, ios, Read(Element(Read(Member(ios, &IosBase::callbackIndexes)), index)));
    }
}

}

extern "C" {

void APS5_VABI _ZNSt3__18ios_base4initEPv_nid_postfix(void* self, void* buffer) {
    auto* const ios = static_cast<IosBase*>(self);
    OwnedLocale classic;
    auto base = Read(ios);
    base = {
        .vtable = base.vtable,
        .flags = SkipWhitespace | Decimal,
        .precision = 6,
        .state = buffer == nullptr ? BadBit : 0u,
        .buffer = buffer,
        .locale = classic.Get(),
    };
    constexpr auto First = offsetof(IosBase, flags);
    if (!GuestBytes(reinterpret_cast<std::byte*>(ios) + First).CopyOut(reinterpret_cast<const std::byte*>(&base) + First, sizeof(base) - First)) Inaccessible();
    classic.Release();
}

void* APS5_VABI _ZNKSt3__18ios_base6getlocEv_nid_postfix(void* result, const void* self) {
    const auto locale = Read(Member(self, &IosBase::locale));
    OwnedLocale copy(locale);
    Write(static_cast<LibcxxLocale*>(result), copy.Get());
    copy.Release();
    return result;
}

void* APS5_VABI _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(void* result, void* self, const void* locale) {
    auto previous = Read(Member(self, &IosBase::locale));
    if (previous.imp == nullptr) Inaccessible();
    const auto given = Read(static_cast<const LibcxxLocale*>(locale));
    OwnedLocale replacement(given);
    Write(static_cast<LibcxxLocale*>(result), previous);
    Write(Member(self, &IosBase::locale), replacement.Get());
    replacement.Release();
    OwnedLocale returned(std::move(previous));
    Notify(self, ImbueEvent);
    returned.Release();
    return result;
}

void APS5_VABI _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(void* self) {
    if (Read(Member(self, &IosBase::locale)).imp == nullptr) return;
    Notify(self, EraseEvent);
    auto base = Read(static_cast<const IosBase*>(self));
    _ZNSt3__16localeD1Ev_nid_postfix(&base.locale);
    free_nid_postfix(const_cast<Callback*>(base.callbacks));
    free_nid_postfix(const_cast<int*>(base.callbackIndexes));
    free_nid_postfix(base.integers);
    free_nid_postfix(base.pointers);
}

}
