#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <source_location>
#include <type_traits>

namespace UtextClose {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

static_assert(std::is_same_v<decltype(&utext_close), UText* (APS5_VABI*)(UText*)>);

constexpr std::uint32_t Magic = 0x345ad82c;
constexpr std::int32_t HeapAllocated = 1;
constexpr std::int32_t ExtraHeapAllocated = 2;
constexpr std::int32_t Open = 4;
constexpr std::size_t StructSize = 144;

int closed = 0;
UText* closedText = nullptr;

void APS5_VABI CountClose(UText* text) {
    ++closed;
    closedText = text;
}

void* released[4]{};
int releases = 0;
UText* reenter = nullptr;

void* APS5_VABI NoAllocate(const void*, std::size_t) {
    return nullptr;
}

void* APS5_VABI NoReallocate(const void*, void*, std::size_t) {
    return nullptr;
}

void APS5_VABI RecordRelease(const void*, void* memory) {
    if (releases < 4) released[releases] = memory;
    ++releases;
    if (reenter != nullptr) {
        UText* text = reenter;
        reenter = nullptr;
        Require(utext_close(text) == text);
    }
}

template <typename T>
T Read(const void* base, std::size_t offset) {
    T value{};
    std::memcpy(&value, static_cast<const std::uint8_t*>(base) + offset, sizeof(value));
    return value;
}

template <typename T>
void Write(void* base, std::size_t offset, T value) {
    std::memcpy(static_cast<std::uint8_t*>(base) + offset, &value, sizeof(value));
}

void Run() {
    UText* text = nullptr;
    Require(utext_close(nullptr) == nullptr);
    Require(utext_close(text) == nullptr);
    Require(text == nullptr);

    alignas(8) std::uint8_t dummy[16]{};
    Require(utext_close(reinterpret_cast<UText*>(dummy)) == reinterpret_cast<UText*>(dummy));
    for (const auto byte : dummy) Require(byte == 0);

    alignas(8) std::uint8_t closedOne[StructSize]{};
    Write(closedOne, 0, Magic);
    Write(closedOne, 4, HeapAllocated | ExtraHeapAllocated);
    std::uint8_t before[StructSize];
    std::memcpy(before, closedOne, sizeof(before));
    Require(utext_close(reinterpret_cast<UText*>(closedOne)) == reinterpret_cast<UText*>(closedOne));
    Require(std::memcmp(before, closedOne, sizeof(before)) == 0);

    int marker = 0;
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(&marker, NoAllocate, NoReallocate, RecordRelease, &status);
    Require(status == 0);
    alignas(8) std::uint8_t extra[32]{};
    alignas(8) std::uint8_t functions[96]{};
    auto* close = &CountClose;
    std::memcpy(functions + 80, &close, sizeof(close));
    alignas(8) std::uint8_t open[StructSize]{};
    Write(open, 0, Magic);
    Write(open, 4, Open | ExtraHeapAllocated);
    Write<std::int32_t>(open, 24, 32);
    Write<const void*>(open, 56, functions);
    Write<void*>(open, 64, extra);
    reenter = reinterpret_cast<UText*>(open);
    Require(utext_close(reinterpret_cast<UText*>(open)) == reinterpret_cast<UText*>(open));
    Require(reenter == nullptr && closed == 1 && closedText == reinterpret_cast<UText*>(open));
    Require(Read<std::uint32_t>(open, 0) == Magic && Read<std::int32_t>(open, 4) == 0);
    Require(Read<std::int32_t>(open, 24) == 0 && Read<const void*>(open, 56) == nullptr && Read<void*>(open, 64) == nullptr);
    Require(releases == 1 && released[0] == extra);
    Require(utext_close(reinterpret_cast<UText*>(open)) == reinterpret_cast<UText*>(open) && closed == 1 && releases == 1);

    alignas(8) std::uint8_t heap[StructSize]{};
    alignas(8) std::uint8_t noClose[96]{};
    Write(heap, 0, Magic);
    Write(heap, 4, Open | HeapAllocated);
    Write<const void*>(heap, 56, noClose);
    Require(utext_close(reinterpret_cast<UText*>(heap)) == nullptr && closed == 1);
    Require(releases == 2 && released[1] == heap && Read<std::uint32_t>(heap, 0) == 0 && Read<const void*>(heap, 56) == nullptr);
    u_cleanup_nid_postfix();
}

struct CustomFuncs {
    std::int32_t tableSize;
    std::int32_t reserved1;
    std::int32_t reserved2;
    std::int32_t reserved3;
    UText* (APS5_VABI* clone)(UText*, const UText*, std::int8_t, std::int32_t*);
    std::int64_t (APS5_VABI* nativeLength)(UText*);
    std::int8_t (APS5_VABI* access)(UText*, std::int64_t, std::int8_t);
    std::int32_t (APS5_VABI* extract)(UText*, std::int64_t, std::int64_t, char16_t*, std::int32_t, std::int32_t*);
    std::int32_t (APS5_VABI* replace)(UText*, std::int64_t, std::int64_t, const char16_t*, std::int32_t, std::int32_t*);
    void (APS5_VABI* copy)(UText*, std::int64_t, std::int64_t, std::int64_t, std::int8_t, std::int32_t*);
    std::int64_t (APS5_VABI* mapOffsetToNative)(const UText*);
    std::int32_t (APS5_VABI* mapNativeIndexToUTF16)(const UText*, std::int64_t);
    void (APS5_VABI* close)(UText*);
    void (APS5_VABI* spare1)(UText*);
    void (APS5_VABI* spare2)(UText*);
    void (APS5_VABI* spare3)(UText*);
};

int customReplaceCalls = 0;
int customCopyCalls = 0;
std::int8_t customCopyMove = 0;

std::int32_t APS5_VABI CustomReplace(UText*, std::int64_t start, std::int64_t limit, const char16_t*, std::int32_t replacementLength, std::int32_t*) {
    ++customReplaceCalls;
    return replacementLength - static_cast<std::int32_t>(limit - start);
}

void APS5_VABI CustomCopy(UText*, std::int64_t, std::int64_t, std::int64_t, std::int8_t move, std::int32_t*) {
    ++customCopyCalls;
    customCopyMove = move;
}

void RunUCharsAndSetup() {
    std::int32_t status = 0;
    UText* heapUt = utext_setup(nullptr, 16, &status);
    Require(status == 0 && heapUt != nullptr);
    Require(Read<std::uint32_t>(heapUt, 0) == Magic);
    Require(Read<std::int32_t>(heapUt, 24) == 16);
    Require(Read<void*>(heapUt, 64) != nullptr);
    Require(utext_close(heapUt) == nullptr);

    alignas(8) std::uint8_t badMagic[StructSize]{};
    status = 0;
    utext_setup(reinterpret_cast<UText*>(badMagic), 0, &status);
    Require(status == 1);

    const char16_t sample[] = {u'A', 0xd83d, 0xde00, u'Z', 0};
    status = 0;
    UText* ut = utext_openUChars(nullptr, sample, 4, &status);
    Require(status == 0 && ut != nullptr);
    Require(utext_isLengthExpensive_nid_postfix(ut) == 0);
    Require(utext_nativeLength_nid_postfix(ut) == 4);
    Require(utext_isWritable_nid_postfix(ut) == 0);
    Require(utext_hasMetaData_nid_postfix(ut) == 0);
    Require(utext_getNativeIndex_nid_postfix(ut) == 0);
    Require(utext_current32_nid_postfix(ut) == u'A');
    Require(utext_next32_nid_postfix(ut) == u'A');
    Require(utext_getNativeIndex_nid_postfix(ut) == 1);
    Require(utext_getPreviousNativeIndex_nid_postfix(ut) == 0);
    Require(utext_current32_nid_postfix(ut) == 0x1f600);
    Require(utext_next32_nid_postfix(ut) == 0x1f600);
    Require(utext_getNativeIndex_nid_postfix(ut) == 3);
    Require(utext_getPreviousNativeIndex_nid_postfix(ut) == 1);
    Require(utext_next32_nid_postfix(ut) == u'Z');
    Require(utext_getNativeIndex_nid_postfix(ut) == 4);
    Require(utext_next32_nid_postfix(ut) == -1);
    Require(utext_previous32_nid_postfix(ut) == u'Z');
    Require(utext_previous32_nid_postfix(ut) == 0x1f600);
    Require(utext_previous32_nid_postfix(ut) == u'A');
    Require(utext_previous32_nid_postfix(ut) == -1);

    Require(utext_char32At_nid_postfix(ut, 1) == 0x1f600);
    Require(utext_char32At_nid_postfix(ut, 2) == 0x1f600);
    Require(utext_getNativeIndex_nid_postfix(ut) == 1);
    Require(utext_next32From_nid_postfix(ut, 3) == u'Z');
    Require(utext_previous32From_nid_postfix(ut, 3) == 0x1f600);
    Require(utext_getNativeIndex_nid_postfix(ut) == 1);

    utext_setNativeIndex_nid_postfix(ut, 0);
    Require(utext_moveIndex32_nid_postfix(ut, 2) == 1);
    Require(utext_getNativeIndex_nid_postfix(ut) == 3);
    Require(utext_moveIndex32_nid_postfix(ut, -1) == 1);
    Require(utext_getNativeIndex_nid_postfix(ut) == 1);
    Require(utext_moveIndex32_nid_postfix(ut, 5) == 0);

    char16_t buf[8]{};
    status = 0;
    Require(utext_extract_nid_postfix(ut, 0, 4, buf, 8, &status) == 4 && status == 0);
    Require(buf[0] == u'A' && buf[1] == 0xd83d && buf[2] == 0xde00 && buf[3] == u'Z' && buf[4] == 0);
    status = 0;
    Require(utext_extract_nid_postfix(ut, 0, 4, buf, 4, &status) == 4 && status == -124);
    status = 0;
    Require(utext_extract_nid_postfix(ut, 0, 4, buf, 2, &status) == 4 && status == 15);

    status = 0;
    UText* shallow = utext_clone_nid_postfix(nullptr, ut, 0, 0, &status);
    Require(status == 0 && shallow != nullptr);
    Require(utext_equals_nid_postfix(ut, shallow) == 1);
    utext_setNativeIndex_nid_postfix(shallow, 0);
    Require(utext_equals_nid_postfix(ut, shallow) == 0);

    status = 0;
    UText* deep = utext_clone_nid_postfix(nullptr, ut, 1, 1, &status);
    Require(status == 0 && deep != nullptr);
    Require(utext_equals_nid_postfix(ut, deep) == 0);
    Require(utext_char32At_nid_postfix(deep, 1) == 0x1f600);

    status = 0;
    Require(utext_replace_nid_postfix(ut, 0, 1, sample, 1, &status) == 0 && status == 30);
    status = 0;
    utext_copy_nid_postfix(ut, 0, 1, 2, 0, &status);
    Require(status == 30);

    Require(utext_close(deep) == nullptr);
    Require(utext_close(shallow) == nullptr);
    Require(utext_close(ut) == nullptr);

    status = 0;
    UText* nulUt = utext_openUChars(nullptr, sample, -1, &status);
    Require(status == 0 && nulUt != nullptr);
    Require(utext_isLengthExpensive_nid_postfix(nulUt) == 1);
    Require(utext_nativeLength_nid_postfix(nulUt) == 4);
    Require(utext_isLengthExpensive_nid_postfix(nulUt) == 0);
    Require(utext_close(nulUt) == nullptr);
}

void RunUtf8() {
    const char utf8[] = {'A', '\xc3', '\xa9', '\xe2', '\x82', '\xac', '\xf0', '\x9f', '\x98', '\x80', '\xff', 'Z', 0};
    std::int32_t status = 0;
    UText* ut = utext_openUTF8_nid_postfix(nullptr, utf8, -1, &status);
    Require(status == 0 && ut != nullptr);
    Require(utext_isLengthExpensive_nid_postfix(ut) == 1);
    Require(utext_nativeLength_nid_postfix(ut) == 12);
    Require(utext_isLengthExpensive_nid_postfix(ut) == 0);

    Require(utext_next32_nid_postfix(ut) == 'A');
    Require(utext_getNativeIndex_nid_postfix(ut) == 1);
    Require(utext_next32_nid_postfix(ut) == 0x00e9);
    Require(utext_getNativeIndex_nid_postfix(ut) == 3);
    Require(utext_next32_nid_postfix(ut) == 0x20ac);
    Require(utext_getNativeIndex_nid_postfix(ut) == 6);
    Require(utext_next32_nid_postfix(ut) == 0x1f600);
    Require(utext_getNativeIndex_nid_postfix(ut) == 10);
    Require(utext_next32_nid_postfix(ut) == 0xfffd);
    Require(utext_getNativeIndex_nid_postfix(ut) == 11);
    Require(utext_next32_nid_postfix(ut) == 'Z');
    Require(utext_getNativeIndex_nid_postfix(ut) == 12);
    Require(utext_next32_nid_postfix(ut) == -1);

    Require(utext_previous32_nid_postfix(ut) == 'Z');
    Require(utext_previous32_nid_postfix(ut) == 0xfffd);
    Require(utext_previous32_nid_postfix(ut) == 0x1f600);
    Require(utext_getNativeIndex_nid_postfix(ut) == 6);
    Require(utext_previous32_nid_postfix(ut) == 0x20ac);
    Require(utext_previous32_nid_postfix(ut) == 0x00e9);
    Require(utext_previous32_nid_postfix(ut) == 'A');
    Require(utext_previous32_nid_postfix(ut) == -1);

    Require(utext_char32At_nid_postfix(ut, 7) == 0x1f600);
    Require(utext_getNativeIndex_nid_postfix(ut) == 6);

    char16_t out[16]{};
    status = 0;
    Require(utext_extract_nid_postfix(ut, 0, 12, out, 16, &status) == 7 && status == 0);
    Require(out[0] == u'A' && out[1] == 0x00e9 && out[2] == 0x20ac && out[3] == 0xd83d && out[4] == 0xde00 && out[5] == 0xfffd && out[6] == u'Z' && out[7] == 0);

    status = 0;
    UText* cloned = utext_clone_nid_postfix(nullptr, ut, 0, 0, &status);
    Require(status == 0 && cloned != nullptr);
    Require(utext_equals_nid_postfix(ut, cloned) == 1);

    status = 0;
    UText* deep = utext_clone_nid_postfix(nullptr, ut, 1, 0, &status);
    Require(status == 0 && deep != nullptr);
    Require(utext_char32At_nid_postfix(deep, 3) == 0x20ac);

    Require(utext_close(deep) == nullptr);
    Require(utext_close(cloned) == nullptr);
    Require(utext_close(ut) == nullptr);
}

void RunWritableCustom() {
    static const CustomFuncs funcs = {
        static_cast<std::int32_t>(sizeof(CustomFuncs)), 0, 0, 0,
        nullptr, nullptr, nullptr, nullptr,
        CustomReplace, CustomCopy, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr
    };
    std::int32_t status = 0;
    UText* ut = utext_setup(nullptr, 0, &status);
    Require(status == 0 && ut != nullptr);
    Write<const void*>(ut, 56, &funcs);
    Write<std::int32_t>(ut, 8, (1 << 3) | (1 << 4));
    Require(utext_isWritable_nid_postfix(ut) == 1);
    Require(utext_hasMetaData_nid_postfix(ut) == 1);

    const char16_t rep[] = {u'x', u'y', u'z'};
    Require(utext_replace_nid_postfix(ut, 1, 2, rep, 3, &status) == 2 && status == 0 && customReplaceCalls == 1);
    utext_copy_nid_postfix(ut, 0, 2, 4, 1, &status);
    Require(status == 0 && customCopyCalls == 1 && customCopyMove == 1);

    utext_freeze_nid_postfix(ut);
    Require(utext_isWritable_nid_postfix(ut) == 0);
    status = 0;
    Require(utext_replace_nid_postfix(ut, 0, 1, rep, 1, &status) == 0 && status == 30);
    Require(utext_close(ut) == nullptr);
}

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI HostRelease(const void*, void* memory) {
    std::free(memory);
}

}

void CheckIcuUText() {
    UtextClose::Run();
    int marker = 0;
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(&marker, UtextClose::HostAllocate, UtextClose::HostReallocate, UtextClose::HostRelease, &status);
    UtextClose::Require(status == 0);
    UtextClose::RunUCharsAndSetup();
    UtextClose::RunUtf8();
    UtextClose::RunWritableCustom();
    u_cleanup_nid_postfix();
}
