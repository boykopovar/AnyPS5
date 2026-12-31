#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using Jsc::WtfAbi::StringImpl;
using Jsc::YarrAbi::RegularExpression;
using Jsc::YarrAbi::RegularExpressionPrivate;
using Jsc::YarrAbi::StringReference;
using NKWebKit::WtfAbi::String;

namespace {

const auto Construct = &_ZN3JSC4Yarr17RegularExpressionC1ERKN3WTF6StringENS0_19TextCaseSensitivityENS0_13MultilineModeENS0_11UnicodeModeE;
const auto Copy = &_ZN3JSC4Yarr17RegularExpressionC1ERKS1_;
const auto CopyBase = &_ZN3JSC4Yarr17RegularExpressionC2ERKS1_;
const auto Match = &_ZNK3JSC4Yarr17RegularExpression5matchERKN3WTF6StringEiPi;
const auto Destroy = &_ZN3JSC4Yarr17RegularExpressionD1Ev;
const auto DestroyBase = &_ZN3JSC4Yarr17RegularExpressionD2Ev;
const auto Assign = &_ZN3JSC4Yarr17RegularExpressionaSERKS1_;
const auto MatchedLength = &_ZNK3JSC4Yarr17RegularExpression13matchedLengthEv;
const auto Replace = &_ZN3JSC4Yarr7replaceERN3WTF6StringERKNS0_17RegularExpressionERKS2_;

std::set<void*> live;

void* APS5_VABI TestAllocate(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    if (pointer) live.insert(pointer);
    return pointer;
}

void APS5_VABI TestFree(void* pointer) {
    if (!pointer) return;
    if (live.erase(pointer) != 1) std::abort();
    std::free(pointer);
}

void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) {
    void* pointer = TestAllocate(count * size);
    if (pointer) std::memset(pointer, 0, count * size);
    return pointer;
}

void* APS5_VABI TestReallocate(void*, std::size_t) { std::abort(); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return TestAllocate(size); }
void* APS5_VABI TestRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = TestAllocate(size);
    return *pointer ? 0 : 12;
}

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Yarr RegularExpression lifetime check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

RegularExpression Make(const std::string& pattern) {
    StringImpl impl{2, static_cast<unsigned>(pattern.size()), pattern.data(), 4};
    const StringReference reference{&impl};
    RegularExpression expression{};
    Construct(&expression, &reference, 0, 0, 0);
    return expression;
}

int MatchIn(const RegularExpression& expression, const std::string& text) {
    StringImpl impl{2, static_cast<unsigned>(text.size()), text.data(), 4};
    const StringReference reference{&impl};
    return Match(&expression, &reference, 0, nullptr);
}

String Latin1(const std::string& text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

void ReplaceIn(String& string, const RegularExpression& expression, const std::string& replacement) {
    const String text = Latin1(replacement);
    Replace(reinterpret_cast<StringReference*>(&string), &expression, reinterpret_cast<const StringReference*>(&text));
}

bool IsOnlyReference(const String& string, const std::string& text) {
    return string.impl->refCount == 2 && string.impl->length == text.size() && !std::memcmp(string.impl->data, text.data(), text.size());
}

template<typename TCall>
bool ThrowsInvalid(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

unsigned char* MapReadOnlyPage(const RegularExpression& value) {
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
    std::memcpy(page, &value, sizeof(value));
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memcpy(page, &value, sizeof(value));
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    return page;
}

void UnmapPage(unsigned char* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
}

std::uintptr_t g_throwingWriteAddress = 0;

void ThrowingWriteHook(std::uintptr_t address, std::size_t) {
    if (address == g_throwingWriteAddress)
        throw std::runtime_error("host write hook failure");
}

void TestDestructors() {
    RegularExpression first = Make("a+");
    RegularExpressionPrivate* const d = first.d;
    Require(live.count(d) == 1 && d->refCount == 1);
    d->refCount = 2;
    Destroy(&first);
    Require(first.d == d && d->refCount == 1 && live.count(d) == 1);
    DestroyBase(&first);
    Require(live.empty());

    RegularExpression empty{};
    Destroy(&empty);
    DestroyBase(&empty);
    Require(empty.d == nullptr);
    Require(ThrowsInvalid([] { Destroy(nullptr); }));
    Require(ThrowsInvalid([] { DestroyBase(nullptr); }));
}

void TestAssignment() {
    RegularExpression a = Make("a+");
    RegularExpression b = Make("b+");
    RegularExpressionPrivate* const first = a.d;
    RegularExpressionPrivate* const second = b.d;
    Require(live.size() == 2 && MatchIn(b, "xab") == 2);

    Require(Assign(&b, &a) == &b);
    Require(b.d == first && a.d == first && first->refCount == 2);
    Require(live.count(second) == 0 && live.size() == 1);
    Require(MatchIn(b, "xab") == 1);
    Require(first->lastMatchLength == 1);

    Require(Assign(&a, &a) == &a);
    Require(a.d == first && first->refCount == 2 && live.size() == 1);

    RegularExpression empty{};
    Require(Assign(&b, &empty) == &b);
    Require(b.d == nullptr && first->refCount == 1 && live.size() == 1);
    Require(Assign(&b, &a) == &b);
    Require(b.d == first && first->refCount == 2);

    Require(ThrowsInvalid([&] { Assign(nullptr, &a); }));
    Require(ThrowsInvalid([&] { Assign(&a, nullptr); }));
    Require(first->refCount == 2);

    Destroy(&a);
    Require(first->refCount == 1 && live.size() == 1);
    Destroy(&b);
    Require(live.empty());
}

void TestMatchedLength() {
    RegularExpression expression = Make("a+");
    Require(MatchedLength(&expression) == -1);
    Require(MatchIn(expression, "xaa") == 1);
    Require(MatchedLength(&expression) == 2);
    Require(MatchIn(expression, "zzz") == -1);
    Require(MatchedLength(&expression) == -1);
    Require(MatchIn(expression, "aa") == 0);
    Require(MatchedLength(&expression) == 2);
    Require(MatchIn(expression, "a") == 0);
    Require(MatchedLength(&expression) == 1);
    Destroy(&expression);

    RegularExpression empty{};
    Require(ThrowsInvalid([&] { MatchedLength(nullptr); }));
    Require(ThrowsInvalid([&] { MatchedLength(&empty); }));
}

void TestReplaceReleasesTheOldString() {
    RegularExpression space = Make(" ");
    RegularExpression dash = Make("-");
    const String base = Latin1("one two three four five six seven eight");
    String text = _ZNK3WTF6String20substringSharingImplEjj(&base, 4, 35);
    Require(base.impl->refCount == 4);
    ReplaceIn(text, space, "-");
    Require(IsOnlyReference(text, "two-three-four-five-six-seven-eight"));
    Require(IsOnlyReference(base, "one two three four five six seven eight"));

    const String shared = text;
    ReplaceIn(text, dash, " ");
    Require(IsOnlyReference(shared, "two-three-four-five-six-seven-eight"));
    for (int round = 0; round < 1000; ++round) {
        ReplaceIn(text, space, "-");
        Require(IsOnlyReference(text, "two-three-four-five-six-seven-eight"));
        ReplaceIn(text, dash, " ");
        Require(IsOnlyReference(text, "two three four five six seven eight"));
    }
    Destroy(&space);
    Destroy(&dash);
    Require(live.empty());
}

void TestGuestPointers() {
    RegularExpression expression = Make("a+");
    RegularExpressionPrivate* const d = expression.d;
    Require(ThrowsInvalid([] { Destroy(reinterpret_cast<RegularExpression*>(std::uintptr_t{0x10})); }));
    Require(ThrowsInvalid([] { MatchedLength(reinterpret_cast<const RegularExpression*>(std::uintptr_t{0x10})); }));
    Require(ThrowsInvalid([&] { Assign(reinterpret_cast<RegularExpression*>(std::uintptr_t{0x10}), &expression); }));
    Require(ThrowsInvalid([&] { Assign(&expression, reinterpret_cast<const RegularExpression*>(std::uintptr_t{0x10})); }));
    RegularExpression broken{reinterpret_cast<RegularExpressionPrivate*>(std::uintptr_t{0x10})};
    Require(ThrowsInvalid([&] { MatchedLength(&broken); }));
    Require(ThrowsInvalid([&] { Destroy(&broken); }));
    Require(ThrowsInvalid([&] { Assign(&expression, &broken); }));
    Require(expression.d == d && d->refCount == 1 && live.size() == 1);

    unsigned char* page = MapReadOnlyPage(expression);
    auto* readOnly = reinterpret_cast<RegularExpression*>(page);
    Require(ThrowsInvalid([&] { Assign(readOnly, &expression); }));
    Require(expression.d == d && d->refCount == 1 && live.size() == 1);
    UnmapPage(page);

    RegularExpression source = Make("b+");
    RegularExpressionPrivate* const sourceState = source.d;
    g_throwingWriteAddress = reinterpret_cast<std::uintptr_t>(&expression);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ThrowingWriteHook);
    bool threw = false;
    try {
        Assign(&expression, &source);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    g_throwingWriteAddress = 0;
    Require(threw);
    Require(expression.d == d && d->refCount == 1 && sourceState->refCount == 1 && live.size() == 2);
    Destroy(&source);
    Require(live.size() == 1);

    RegularExpression invalidTarget{};
    invalidTarget.d = reinterpret_cast<RegularExpressionPrivate*>(std::uintptr_t{0x10});
    Require(ThrowsInvalid([&] { Assign(&invalidTarget, &expression); }));
    Require(invalidTarget.d == reinterpret_cast<RegularExpressionPrivate*>(std::uintptr_t{0x10}));
    Require(expression.d == d && d->refCount == 1 && live.size() == 1);
    RegularExpressionPrivate zeroState{};
    RegularExpression zeroTarget{&zeroState};
    Require(ThrowsInvalid([&] { Assign(&zeroTarget, &expression); }));
    Require(zeroTarget.d == &zeroState && zeroState.refCount == 0);
    Require(expression.d == d && d->refCount == 1 && live.size() == 1);
    RegularExpressionPrivate unownedState{};
    unownedState.refCount = 1;
    RegularExpression unownedTarget{&unownedState};
    Require(ThrowsInvalid([&] { Assign(&unownedTarget, &expression); }));
    Require(unownedTarget.d == &unownedState && unownedState.refCount == 1);
    Require(expression.d == d && d->refCount == 1 && live.size() == 1);

    Destroy(&expression);
    Require(live.empty());
}

void TestCopyConstruction() {
    RegularExpression source = Make("a+");
    RegularExpressionPrivate* const state = source.d;
    Require(live.size() == 1 && state->refCount == 1);

    RegularExpression firstCopy{reinterpret_cast<RegularExpressionPrivate*>(std::uintptr_t{0x10})};
    Copy(&firstCopy, &source);
    Require(firstCopy.d == state && source.d == state && state->refCount == 2);
    Require(MatchIn(firstCopy, "xaa") == 1 && MatchedLength(&source) == 2);

    RegularExpression secondCopy{};
    CopyBase(&secondCopy, &firstCopy);
    Require(secondCopy.d == state && state->refCount == 3);

    RegularExpression empty{};
    RegularExpression emptyCopy{reinterpret_cast<RegularExpressionPrivate*>(std::uintptr_t{0x10})};
    Copy(&emptyCopy, &empty);
    Require(emptyCopy.d == nullptr && state->refCount == 3);

    Require(ThrowsInvalid([&] { Copy(nullptr, &source); }));
    Require(ThrowsInvalid([&] { CopyBase(nullptr, &source); }));
    Require(ThrowsInvalid([&] { Copy(&emptyCopy, nullptr); }));
    Require(ThrowsInvalid([&] { CopyBase(&emptyCopy, nullptr); }));
    Require(ThrowsInvalid([&] { Copy(reinterpret_cast<RegularExpression*>(std::uintptr_t{0x10}), &source); }));
    Require(ThrowsInvalid([&] { Copy(&emptyCopy, reinterpret_cast<const RegularExpression*>(std::uintptr_t{0x10})); }));

    RegularExpression broken{reinterpret_cast<RegularExpressionPrivate*>(std::uintptr_t{0x10})};
    Require(ThrowsInvalid([&] { Copy(&emptyCopy, &broken); }));
    RegularExpressionPrivate zeroState{};
    RegularExpression zeroSource{&zeroState};
    Require(ThrowsInvalid([&] { Copy(&emptyCopy, &zeroSource); }));
    RegularExpressionPrivate unownedState{};
    unownedState.refCount = 1;
    RegularExpression unownedSource{&unownedState};
    Require(ThrowsInvalid([&] { Copy(&emptyCopy, &unownedSource); }));
    Require(unownedState.refCount == 1);

    unsigned char* page = MapReadOnlyPage(empty);
    auto* readOnly = reinterpret_cast<RegularExpression*>(page);
    Require(ThrowsInvalid([&] { Copy(readOnly, &source); }));
    Require(state->refCount == 3);
    UnmapPage(page);

    g_throwingWriteAddress = reinterpret_cast<std::uintptr_t>(&emptyCopy);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ThrowingWriteHook);
    bool threw = false;
    try {
        Copy(&emptyCopy, &source);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    g_throwingWriteAddress = 0;
    Require(threw);
    Require(emptyCopy.d == nullptr && state->refCount == 3);

    const std::uint32_t savedRefCount = state->refCount;
    state->refCount = std::numeric_limits<std::uint32_t>::max();
    Require(ThrowsInvalid([&] { Copy(&emptyCopy, &source); }));
    Require(emptyCopy.d == nullptr && state->refCount == std::numeric_limits<std::uint32_t>::max());
    state->refCount = savedRefCount;

    Destroy(&secondCopy);
    Require(state->refCount == 2 && live.size() == 1);
    Destroy(&firstCopy);
    Require(state->refCount == 1 && live.size() == 1);
    Destroy(&source);
    Require(live.empty());
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestDestructors();
    TestAssignment();
    TestCopyConstruction();
    TestGuestPointers();
    TestMatchedLength();
    TestReplaceReleasesTheOldString();
    Require(live.empty());
    return 0;
}
