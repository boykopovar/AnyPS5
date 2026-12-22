#include "prx/libSceIcu/UVectorObject.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU UVector check failed at line %u\n", location.line());
    std::abort();
}

template<class TCall>
void RequireRejected(TCall call, std::source_location location = std::source_location::current()) {
    errno = 77;
    try {
        call();
    } catch (const std::invalid_argument&) {
        Require(errno == 77, location);
        return;
    }
    Require(false, location);
}

template<class TValue>
TValue* Unmapped() {
    return reinterpret_cast<TValue*>(std::uintptr_t{0x1000});
}

Icu::Element Pointer(std::uintptr_t value) {
    Icu::Element element{};
    element.pointer = reinterpret_cast<void*>(value);
    return element;
}

std::int8_t APS5_VABI SameLowByte(Icu::Element left, Icu::Element right) {
    return (reinterpret_cast<std::uintptr_t>(left.pointer) & 0xff) == (reinterpret_cast<std::uintptr_t>(right.pointer) & 0xff);
}

void Elements() {
    Icu::Element elements[] = {Pointer(0x111), Pointer(0x7000000222), Pointer(0x333)};
    Icu::UVectorObject vector{nullptr, 0, 3, elements, nullptr, nullptr};
    Require(_ZNK6icu_687UVector7isEmptyEv_nid_postfix(&vector) == 1);
    Require(!_ZNK6icu_687UVector11lastElementEv_nid_postfix(&vector));
    Require(_ZNK6icu_687UVector12lastElementiEv_nid_postfix(&vector) == 0);
    vector.count = 2;
    Require(_ZNK6icu_687UVector7isEmptyEv_nid_postfix(&vector) == 0);
    Require(_ZNK6icu_687UVectorixEi_nid_postfix(&vector, 0) == elements[0].pointer);
    Require(!_ZNK6icu_687UVectorixEi_nid_postfix(&vector, -1) && !_ZNK6icu_687UVectorixEi_nid_postfix(&vector, 2));
    Require(_ZNK6icu_687UVector11lastElementEv_nid_postfix(&vector) == elements[1].pointer);
    Require(_ZNK6icu_687UVector12lastElementiEv_nid_postfix(&vector) == 0x222);
}

void Contains() {
    Icu::Element elements[] = {Pointer(0x111), Pointer(0x222), Pointer(0x333)};
    Icu::UVectorObject vector{nullptr, 2, 3, elements, nullptr, nullptr};
    Require(_ZNK6icu_687UVector8containsEPv_nid_postfix(&vector, elements[1].pointer) == 1);
    Require(_ZNK6icu_687UVector8containsEPv_nid_postfix(&vector, elements[2].pointer) == 0);
    Require(_ZNK6icu_687UVector8containsEPv_nid_postfix(&vector, Pointer(0x522).pointer) == 0);
    vector.comparer = SameLowByte;
    Require(_ZNK6icu_687UVector8containsEPv_nid_postfix(&vector, Pointer(0x522).pointer) == 1);
    Require(_ZNK6icu_687UVector8containsEPv_nid_postfix(&vector, elements[2].pointer) == 0);
}

void Inequality() {
    Icu::Element elements[] = {Pointer(0x111), Pointer(0x222)};
    Icu::Element others[] = {Pointer(0x911), Pointer(0x222)};
    Icu::UVectorObject left{nullptr, 2, 2, elements, nullptr, SameLowByte};
    Icu::UVectorObject right{nullptr, 2, 2, others, nullptr, nullptr};
    Require(_ZN6icu_687UVectorneERKS0__nid_postfix(&left, &right) == 0);
    others[1] = Pointer(0x223);
    Require(_ZN6icu_687UVectorneERKS0__nid_postfix(&left, &right) == 1);
    Require(_ZN6icu_687UVectorneERKS0__nid_postfix(&right, &left) == 0);
    right.count = 1;
    Require(_ZN6icu_687UVectorneERKS0__nid_postfix(&right, &left) == 1);
}

void Unreadable() {
    RequireRejected([] { _ZNK6icu_687UVector7isEmptyEv_nid_postfix(Unmapped<Icu::UVectorObject>()); });
    const Icu::UVectorObject vector{nullptr, 1, 1, Unmapped<Icu::Element>(), nullptr, nullptr};
    RequireRejected([&] { _ZNK6icu_687UVector11lastElementEv_nid_postfix(&vector); });
    RequireRejected([&] { _ZNK6icu_687UVector8containsEPv_nid_postfix(&vector, nullptr); });
}

}

int main() {
    Elements();
    Contains();
    Inequality();
    Unreadable();
}
