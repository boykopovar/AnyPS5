#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxStringbufSet.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

constexpr std::uint32_t Append = 0x01;
constexpr std::uint32_t AtEnd = 0x02;
constexpr std::uint32_t Input = 0x08;
constexpr std::uint32_t Output = 0x10;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

template <typename TAction>
void RequireInvalid(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    Require(thrown, location);
}

struct String {
    std::array<unsigned char, 24> bytes{};

    explicit String(std::string_view text = {}, std::uint64_t allocation = 0) {
        if (allocation == 0) {
            Require(text.size() <= 22);
            bytes[0] = static_cast<unsigned char>(text.size() << 1);
            std::memcpy(bytes.data() + 1, text.data(), text.size());
            return;
        }
        Require(text.size() < allocation);
        auto* data = static_cast<char*>(_Znwm_nid_postfix(allocation));
        std::memset(data, '#', allocation);
        std::memcpy(data, text.data(), text.size());
        data[text.size()] = '\0';
        const std::uint64_t flagged = allocation | 1;
        const std::uint64_t size = text.size();
        std::memcpy(bytes.data(), &flagged, sizeof(flagged));
        std::memcpy(bytes.data() + 8, &size, sizeof(size));
        std::memcpy(bytes.data() + 16, &data, sizeof(data));
    }

    bool IsLong() const { return (bytes[0] & 1) != 0; }

    template <typename T>
    T Field(std::size_t offset) const {
        T value{};
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        return value;
    }

    std::uint64_t Allocation() const { return IsLong() ? Field<std::uint64_t>(0) & ~std::uint64_t{1} : 23; }
    std::uint64_t Size() const { return IsLong() ? Field<std::uint64_t>(8) : bytes[0] >> 1; }
    char* Data() { return IsLong() ? Field<char*>(16) : reinterpret_cast<char*>(bytes.data() + 1); }

    void Free() {
        if (IsLong()) _ZdlPv_nid_postfix(Data());
        bytes = {};
    }
};

struct Stringbuf {
    const void* vtable = reinterpret_cast<const void*>(0x1111);
    const void* locale = reinterpret_cast<const void*>(0x2222);
    char* getStart = reinterpret_cast<char*>(0x10);
    char* getCurrent = reinterpret_cast<char*>(0x11);
    char* getEnd = reinterpret_cast<char*>(0x12);
    char* putStart = reinterpret_cast<char*>(0x13);
    char* putCurrent = reinterpret_cast<char*>(0x14);
    char* putEnd = reinterpret_cast<char*>(0x15);
    String storage{};
    char* highWater = reinterpret_cast<char*>(0x16);
    std::uint32_t mode = 0;
    std::uint32_t padding = 0x3333;
};

static_assert(offsetof(Stringbuf, storage) == 0x40 && offsetof(Stringbuf, highWater) == 0x58 && sizeof(Stringbuf) == 0x68);

void Set(Stringbuf& stream, const void* string) {
    _ZNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strERKNS_12basic_stringIcS2_S4_EE_nid_postfix(&stream, string);
}

void Check(Stringbuf& stream, std::uint32_t mode, std::string_view text, std::uint64_t allocation, std::source_location location = std::source_location::current()) {
    auto* const data = stream.storage.Data();
    const bool output = (mode & Output) != 0;
    const auto stored = output ? allocation - 1 : text.size();
    Require(stream.mode == mode && stream.padding == 0x3333, location);
    Require(stream.vtable == reinterpret_cast<const void*>(0x1111) && stream.locale == reinterpret_cast<const void*>(0x2222), location);
    Require(stream.storage.Allocation() == allocation && stream.storage.Size() == stored, location);
    Require(std::string_view(data, text.size()) == text, location);
    Require(std::all_of(data + text.size(), data + stored + 1, [](char value) { return value == '\0'; }), location);
    if ((mode & Input) != 0) {
        Require(stream.getStart == data && stream.getCurrent == data && stream.getEnd == data + text.size(), location);
    } else {
        Require(stream.getStart == reinterpret_cast<char*>(0x10) && stream.getCurrent == reinterpret_cast<char*>(0x11) && stream.getEnd == reinterpret_cast<char*>(0x12), location);
    }
    if (output) {
        Require(stream.putStart == data && stream.putEnd == data + stored, location);
        Require(stream.putCurrent == data + ((mode & (Append | AtEnd)) != 0 ? text.size() : 0), location);
    } else {
        Require(stream.putStart == reinterpret_cast<char*>(0x13) && stream.putCurrent == reinterpret_cast<char*>(0x14) && stream.putEnd == reinterpret_cast<char*>(0x15), location);
    }
    Require(stream.highWater == ((mode & (Input | Output)) != 0 ? data + text.size() : nullptr), location);
}

void TestModes() {
    const std::string longText(100, 'q');
    for (const std::uint32_t mode : {0u, Input, Output, Input | Output, Output | Append, Output | AtEnd, Input | Output | Append | AtEnd, Input | AtEnd}) {
        for (const auto text : {std::string_view{}, std::string_view("abc"), std::string_view("0123456789abcdefghijkl"), std::string_view("0123456789abcdefghijklm"), std::string_view(longText)}) {
            Stringbuf stream;
            stream.mode = mode;
            String source(text, text.size() > 22 ? 128 : 0);
            Set(stream, &source);
            Check(stream, mode, text, text.size() <= 22 ? 23 : text.size() == 23 ? 48 : 112);
            Require(source.Size() == text.size() && std::string_view(source.Data(), source.Size()) == text);
            Require(!source.IsLong() || source.Data() != stream.storage.Data());
            stream.storage.Free();
            source.Free();
        }
    }
}

void TestReplacing() {
    Stringbuf stream;
    stream.mode = Input | Output;
    String source(std::string(100, 'q'), 112);
    Set(stream, &source);
    auto* const allocated = stream.storage.Data();
    String shorter("short");
    Set(stream, &shorter);
    Check(stream, Input | Output, "short", 112);
    Require(stream.storage.Data() == allocated);

    const std::string full(111, 'f');
    String fitting(full, 256);
    Set(stream, &fitting);
    Check(stream, Input | Output, full, 112);
    Require(stream.storage.Data() == allocated);

    const std::string next(112, 'n');
    String growing(next, 256);
    Set(stream, &growing);
    Check(stream, Input | Output, next, 224);

    const std::string large(10000, 'l');
    String larger(large, 10240);
    Set(stream, &larger);
    Check(stream, Input | Output, large, 10016);

    String shortInLong("held by a long string", 64);
    Stringbuf inlined;
    inlined.mode = Output;
    Set(inlined, &shortInLong);
    Check(inlined, Output, "held by a long string", 23);

    for (auto* string : {&source, &fitting, &growing, &larger, &shortInLong, &stream.storage}) string->Free();
}

void TestOwnStorage() {
    Stringbuf stream;
    stream.mode = Input | Output;
    stream.storage = String("itself");
    Set(stream, &stream.storage);
    Check(stream, Input | Output, "itself", 23);

    const std::string text(40, 's');
    Stringbuf longStream;
    longStream.mode = Output | AtEnd;
    longStream.storage = String(text, 64);
    auto* const data = longStream.storage.Data();
    Set(longStream, &longStream.storage);
    Check(longStream, Output | AtEnd, text, 64);
    Require(longStream.storage.Data() == data);
    longStream.storage.Free();
}

void RequireUnchanged(Stringbuf& stream, const void* string, std::source_location location = std::source_location::current()) {
    const auto before = stream;
    RequireInvalid([&] { Set(stream, string); }, location);
    Require(std::memcmp(&before, &stream, sizeof(stream)) == 0, location);
}

class Pages {
public:
    static constexpr std::size_t Size = 0x4000;

    Pages() {
#ifdef _WIN32
        data = static_cast<char*>(VirtualAlloc(nullptr, Size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(data != nullptr);
#else
        data = static_cast<char*>(mmap(nullptr, Size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(data != MAP_FAILED);
#endif
    }
    ~Pages() {
#ifdef _WIN32
        Require(VirtualFree(data, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(data, Size * 2) == 0);
#endif
    }
    Pages(const Pages&) = delete;
    Pages& operator=(const Pages&) = delete;

    char* Data() { return data; }

    void MakeFirstReadOnly() {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(data, Size, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(data, Size, PROT_READ) == 0);
#endif
    }

    void MakeSecondInaccessible() {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(data + Size, Size, PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(data + Size, Size, PROT_NONE) == 0);
#endif
    }

private:
    char* data;
};

void TestRefusedReuse() {
    Pages object;
    auto& stream = *new (object.Data()) Stringbuf;
    stream.mode = Input | Output;
    stream.storage = String("old payload", 64);
    auto* const data = stream.storage.Data();
    const std::string payload(data, 64);
    object.MakeFirstReadOnly();
    String shorter("new");
    RequireUnchanged(stream, &shorter);
    RequireUnchanged(stream, &stream.storage);
    String longer(std::string(100, 'q'), 112);
    RequireUnchanged(stream, &longer);
    Require(std::string_view(data, payload.size()) == payload);
    _ZdlPv_nid_postfix(data);
    longer.Free();

    Pages text;
    std::memset(text.Data(), 't', Pages::Size);
    text.MakeSecondInaccessible();
    String unreadable;
    const std::uint64_t flagged = (Pages::Size * 2) | 1;
    const std::uint64_t size = Pages::Size + 1;
    auto* const source = text.Data();
    std::memcpy(unreadable.bytes.data(), &flagged, sizeof(flagged));
    std::memcpy(unreadable.bytes.data() + 8, &size, sizeof(size));
    std::memcpy(unreadable.bytes.data() + 16, &source, sizeof(source));
    Stringbuf reused;
    reused.mode = Output;
    reused.storage = String(std::string(size, 'k'), Pages::Size * 2);
    const std::string kept(reused.storage.Data(), Pages::Size * 2);
    RequireUnchanged(reused, &unreadable);
    Require(std::string_view(reused.storage.Data(), kept.size()) == kept);
    reused.storage.Free();
}

void TestInvalid() {
    Stringbuf stream;
    stream.mode = Input | Output;
    stream.storage = String("kept");
    RequireUnchanged(stream, nullptr);

    String shortSize("x");
    shortSize.bytes[0] = 23 << 1;
    RequireUnchanged(stream, &shortSize);

    const auto longString = [](std::uint64_t flagged, std::uint64_t size, const void* data) {
        String result;
        std::memcpy(result.bytes.data(), &flagged, sizeof(flagged));
        std::memcpy(result.bytes.data() + 8, &size, sizeof(size));
        std::memcpy(result.bytes.data() + 16, &data, sizeof(data));
        return result;
    };
    const auto noData = longString(33, 4, nullptr);
    RequireUnchanged(stream, &noData);
    const auto noTerminator = longString(33, 32, &stream);
    RequireUnchanged(stream, &noTerminator);

    GuardedBuffer guarded;
    const auto unreadable = longString(65, 40, guarded.At(8));
    RequireUnchanged(stream, &unreadable);
    const auto unreadableShort = longString(65, 10, guarded.At(8));
    RequireUnchanged(stream, &unreadableShort);
    const String valid("valid");
    RequireUnchanged(stream, guarded.At(8));
    RequireInvalid([&] {
        _ZNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strERKNS_12basic_stringIcS2_S4_EE_nid_postfix(guarded.At(0x40), &valid);
    });
    RequireInvalid([&] {
        _ZNSt3__115basic_stringbufIcNS_11char_traitsIcEENS_9allocatorIcEEE3strERKNS_12basic_stringIcS2_S4_EE_nid_postfix(nullptr, &valid);
    });

    auto broken = stream;
    broken.storage.bytes[0] = 23 << 1;
    RequireUnchanged(broken, &valid);
    broken.storage = longString(33, 4, nullptr);
    RequireUnchanged(broken, &valid);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestModes();
    TestReplacing();
    TestOwnStorage();
    TestRefusedReuse();
    TestInvalid();
    std::puts("libc++ stringbuf setter tests passed");
    return 0;
}
