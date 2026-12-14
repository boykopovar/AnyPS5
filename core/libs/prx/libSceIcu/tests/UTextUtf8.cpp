#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/UTextUtf8Trace.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error("icu utext utf8: " + message);
}

constexpr std::uint32_t Magic = 0x345ad82c;
constexpr std::size_t StructSize = 144;

struct GuestApi {
    using Text = UText;

    static UText* Open(const char* source, std::int64_t length, std::int32_t* status) {
        return utext_openUTF8_nid_postfix(nullptr, source, length, status);
    }

    static std::int64_t NativeLength(UText* text) { return utext_nativeLength_nid_postfix(text); }
    static std::int64_t IsLengthExpensive(UText* text) { return utext_isLengthExpensive_nid_postfix(text); }
    static void SetNativeIndex(UText* text, std::int64_t index) { utext_setNativeIndex_nid_postfix(text, index); }
    static std::int64_t GetNativeIndex(UText* text) { return utext_getNativeIndex_nid_postfix(text); }
    static std::int64_t Next32(UText* text) { return utext_next32_nid_postfix(text); }
    static std::int64_t Previous32(UText* text) { return utext_previous32_nid_postfix(text); }
    static std::int64_t Current32(UText* text) { return utext_current32_nid_postfix(text); }
    static std::int64_t Char32At(UText* text, std::int64_t index) { return utext_char32At_nid_postfix(text, index); }
    static std::int64_t Next32From(UText* text, std::int64_t index) { return utext_next32From_nid_postfix(text, index); }
    static std::int64_t Previous32From(UText* text, std::int64_t index) {
        return utext_previous32From_nid_postfix(text, index);
    }
    static std::int64_t MoveIndex32(UText* text, std::int32_t delta) { return utext_moveIndex32_nid_postfix(text, delta); }
    static std::int64_t GetPreviousNativeIndex(UText* text) { return utext_getPreviousNativeIndex_nid_postfix(text); }

    static std::int64_t Extract(UText* text, std::int64_t start, std::int64_t limit, char16_t* destination,
        std::int32_t capacity, std::int32_t* status) {
        return utext_extract_nid_postfix(text, start, limit, destination, capacity, status);
    }

    static UText* Clone(UText* text, bool deep, std::int32_t* status) {
        return utext_clone_nid_postfix(nullptr, text, deep ? 1 : 0, 0, status);
    }

    static void Close(UText* text) { utext_close(text); }
    static void Fields(const UText* text, std::vector<std::int64_t>& out) { AppendFields<GuestApi>(text, out); }
};

void* APS5_VABI Allocate(const void*, std::size_t size) { return std::malloc(size); }
void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) { return std::realloc(memory, size); }
void APS5_VABI Release(const void*, void* memory) { std::free(memory); }

UText* Prepare(std::uint8_t* storage) {
    std::memset(storage, 0, StructSize);
    std::memcpy(storage, &Magic, sizeof(Magic));
    const auto size = static_cast<std::int32_t>(StructSize);
    std::memcpy(storage + 12, &size, sizeof(size));
    return reinterpret_cast<UText*>(storage);
}

void Compare(const std::vector<std::int64_t>& guest, const std::vector<std::int64_t>& host, const std::string& label) {
    if (guest == host) return;
    std::size_t index = 0;
    while (index < guest.size() && index < host.size() && guest[index] == host[index]) ++index;
    const std::string guestValue = index < guest.size() ? std::to_string(guest[index]) : "end";
    const std::string hostValue = index < host.size() ? std::to_string(host[index]) : "end";
    Require(false, label + " differs from ICU at entry " + std::to_string(index) + ": " + guestValue + " instead of " +
        hostValue);
}

}

std::vector<Utf8Case> Utf8Cases() {
    const std::vector<std::string> pieces = {
        "a", "Z", "0", " ", "~", "\xc3\xa9", "\xd0\x96", "\xdf\xbf", "\xe2\x82\xac", "\xe4\xb8\xad", "\xef\xbf\xbd",
        "\xf0\x9f\x98\x80", "\xf4\x8f\xbf\xbf", "\x80", "\xbf", "\xc0\x80", "\xc1\xbf", "\xe0\x80\x80", "\xe0\x9f\xbf",
        "\xed\xa0\x80", "\xed\xbf\xbf", "\xf0\x80\x80\x80", "\xf0\x8f\xbf\xbf", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80",
        "\xf8\x88\x80\x80\x80", "\xfe", "\xff", "\xc3", "\xe2\x82", "\xf0\x9f\x98", "\xf0\x9f", "\xe2", "\xf0",
    };
    std::vector<Utf8Case> cases = {
        {"", false}, {"", true}, {"a", false}, {"a", true}, {"\xf0\x9f\x98\x80", false}, {"\xf0\x9f\x98\x80", true},
        {"\x80", false}, {"\xf0\x9f\x98", true}, {std::string("a\0b", 3), false}, {std::string(1, '\0'), false},
        {std::string(31, 'x') + "\xf0\x9f\x98\x80" + std::string(40, 'y'), false},
        {std::string(31, 'x') + "\xf0\x9f\x98\x80" + std::string(40, 'y'), true},
        {std::string(33, 'x'), true}, {std::string(96, 'q'), false},
    };
    std::string fourBytes;
    std::string threeBytes;
    std::string truncated;
    for (int count = 0; count < 70; ++count) {
        fourBytes += "\xf0\x9f\x98\x80";
        threeBytes += "\xe4\xb8\xad";
        truncated += "\xe2\x82";
    }
    for (const bool terminated : {false, true}) {
        cases.push_back({fourBytes, terminated});
        cases.push_back({threeBytes, terminated});
        cases.push_back({truncated, terminated});
    }
    std::uint32_t seed = 20261214u;
    const auto next = [&seed](std::uint32_t range) {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 8) % range;
    };
    for (int count = 0; count < 100; ++count) {
        const bool terminated = count % 2 == 1;
        const std::uint32_t mode = next(4);
        const std::size_t target = next(count < 20 ? 40 : 320);
        std::string bytes;
        while (bytes.size() < target) {
            std::uint32_t piece = next(static_cast<std::uint32_t>(pieces.size()));
            if (mode == 0 && piece > 4 && next(4) != 0) piece = next(5);
            if (mode == 1 && piece < 13 && next(3) != 0) piece = 13 + next(static_cast<std::uint32_t>(pieces.size()) - 13);
            bytes += pieces[piece];
            if (!terminated && next(40) == 0) bytes.push_back('\0');
        }
        cases.push_back({bytes, terminated});
    }
    return cases;
}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0, "u_setMemoryFunctions failed");

    Compare(Utf8OpenTrace<GuestApi>(), HostUtf8OpenTrace(), "utext_openUTF8 arguments");

    const auto cases = Utf8Cases();
    for (std::size_t index = 0; index < cases.size(); ++index) {
        std::vector<std::int64_t> guest;
        Utf8Tracer<GuestApi>(guest).Run(cases[index]);
        Compare(guest, HostUtf8Trace(cases[index]), "case " + std::to_string(index));
    }

    alignas(16) std::uint8_t storage[StructSize];
    UText* supplied = Prepare(storage);
    const char text[] = "x\xc3\xa9y";
    status = 0;
    UText* handle = utext_openUTF8_nid_postfix(supplied, text, -1, &status);
    Require(status == 0 && handle == supplied, "utext_openUTF8 did not fill the supplied struct");
    Require(handle->extraSize == 480 && handle->flags == 6 && handle->pExtra != nullptr,
        "utext_openUTF8 did not give the supplied struct two heap buffers");
    Require(handle->p == handle->pExtra && handle->q == reinterpret_cast<char*>(handle->pExtra) + 240,
        "utext_openUTF8 did not point at its buffers");
    Require(utext_next32_nid_postfix(handle) == 'x' && utext_next32_nid_postfix(handle) == 0xe9 &&
        utext_next32_nid_postfix(handle) == 'y' && utext_next32_nid_postfix(handle) == -1, "the supplied struct reads wrong");
    Require(utext_close(handle) == supplied && (supplied->flags & 6) == 0 && supplied->pExtra == nullptr,
        "utext_close did not release the buffers of the supplied struct");
    return 0;
}
