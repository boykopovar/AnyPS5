#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using NKWebKit::WtfAbi::DoubleConversionStringBuilder;
using NKWebKit::WtfAbi::DoubleToStringConverter;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "DoubleToStringConverter check failed at line %u\n", location.line());
        std::abort();
    }
}

template<typename T>
class MappedObject {
public:
    MappedObject() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        const std::size_t page = info.dwPageSize;
        size_ = ((sizeof(T) + page - 1) / page) * page;
        base_ = VirtualAlloc(nullptr, size_, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(base_ != nullptr);
#else
        const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        size_ = ((sizeof(T) + page - 1) / page) * page;
        base_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base_ != MAP_FAILED);
#endif
        new (base_) T{};
    }
    ~MappedObject() {
        if (!base_)
            return;
        get()->~T();
#ifdef _WIN32
        VirtualFree(base_, 0, MEM_RELEASE);
#else
        munmap(base_, size_);
#endif
    }
    MappedObject(const MappedObject&) = delete;
    MappedObject& operator=(const MappedObject&) = delete;
    T* get() const { return static_cast<T*>(base_); }
    T& ref() const { return *get(); }

private:
    void* base_ = nullptr;
    std::size_t size_ = 0;
};

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteSize = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

std::string FormatExponential(const DoubleToStringConverter* converter, double value, int digits, bool* outOk = nullptr) {
    MappedObject<std::array<char, 256>> bufferObj;
    auto& buffer = bufferObj.ref();
    MappedObject<DoubleConversionStringBuilder> builderObj;
    auto& builder = builderObj.ref();
    builder = {{buffer.data(), static_cast<int>(buffer.size())}, 0};
    bool ok = _ZNK3WTF17double_conversion23DoubleToStringConverter13ToExponentialEdiPNS0_13StringBuilderE(
        converter, value, digits, &builder);
    if (outOk)
        *outOk = ok;
    else
        Require(ok);
    if (!ok) {
        Require(builder.position == 0);
        return {};
    }
    Require(builder.position > 0 && builder.position < builder.buffer.length);
    buffer[static_cast<std::size_t>(builder.position)] = '\0';
    return std::string(buffer.data(), static_cast<std::size_t>(builder.position));
}

template<typename Fn>
void ExpectThrows(Fn&& fn, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        fn();
    } catch (const std::exception&) {
        threw = true;
    }
    if (!threw) {
        std::fprintf(stderr, "Expected exception at line %u\n", location.line());
        std::abort();
    }
}

}  // namespace

int main() {
    const DoubleToStringConverter* ecma = _ZN3WTF17double_conversion23DoubleToStringConverter19EcmaScriptConverterEv();
    Require(ecma != nullptr);
    Require(ecma == _ZN3WTF17double_conversion23DoubleToStringConverter19EcmaScriptConverterEv());
    Require(ecma->flags == 9);
    Require(std::string_view(ecma->infinitySymbol) == "Infinity");
    Require(std::string_view(ecma->nanSymbol) == "NaN");
    Require(ecma->exponentCharacter == 'e');
    Require(ecma->decimalInShortestLow == -6);
    Require(ecma->decimalInShortestHigh == 21);

    const DoubleToStringConverter* css = _ZN3WTF17double_conversion23DoubleToStringConverter12CSSConverterEv();
    Require(css != nullptr);
    Require(css == _ZN3WTF17double_conversion23DoubleToStringConverter12CSSConverterEv());
    Require(css->flags == 9);
    Require(std::string_view(css->infinitySymbol) == "infinity");
    Require(std::string_view(css->nanSymbol) == "NaN");
    Require(css->exponentCharacter == 'e');
    Require(css->decimalInShortestLow == -6);
    Require(css->decimalInShortestHigh == 21);
    Require(css->maxLeadingPaddingZeroesInPrecisionMode == 6);
    Require(css->maxTrailingPaddingZeroesInPrecisionMode == 0);

    Require(FormatExponential(css, std::numeric_limits<double>::infinity(), -1) == "infinity");
    Require(FormatExponential(css, -std::numeric_limits<double>::infinity(), -1) == "-infinity");
    Require(FormatExponential(css, std::numeric_limits<double>::quiet_NaN(), -1) == "NaN");

    Require(FormatExponential(ecma, 3.1415, -1) == "3.1415e+0");
    Require(FormatExponential(ecma, 3.1415, 0) == "3e+0");
    Require(FormatExponential(ecma, 3.1415, 3) == "3.142e+0");
    Require(FormatExponential(ecma, 3.12, 1) == "3.1e+0");
    Require(FormatExponential(ecma, 5.0, 3) == "5.000e+0");
    Require(FormatExponential(ecma, 0.001, 2) == "1.00e-3");
    Require(FormatExponential(ecma, -123456.0, 2) == "-1.23e+5");
    Require(FormatExponential(ecma, 0.0, -1) == "0e+0");
    Require(FormatExponential(ecma, -0.0, -1) == "0e+0");
    Require(FormatExponential(ecma, -0.0, 2) == "0.00e+0");
    Require(FormatExponential(ecma, 1.5, 20) == "1.5" + std::string(19, '0') + "e+0");
    Require(FormatExponential(ecma, 1.5, 100) == "1.5" + std::string(99, '0') + "e+0");

    Require(FormatExponential(ecma, std::numeric_limits<double>::infinity(), -1) == "Infinity");
    Require(FormatExponential(ecma, -std::numeric_limits<double>::infinity(), 2) == "-Infinity");
    Require(FormatExponential(ecma, std::numeric_limits<double>::quiet_NaN(), 2) == "NaN");

    DoubleToStringConverter custom{0, "inf", "nan", 'E', -6, 21, 6, 0};
    Require(FormatExponential(&custom, 12.5, 1) == "1.3E1");
    Require(FormatExponential(&custom, 12.5, -1) == "1.25E1");
    Require(FormatExponential(ecma, 12.5, 1) == "1.3e+1");
    Require(FormatExponential(ecma, 2.5, 0) == "3e+0");
    Require(FormatExponential(ecma, 1.25, 1) == "1.3e+0");
    Require(FormatExponential(ecma, 0.125, 1) == "1.3e-1");
    Require(FormatExponential(ecma, 9.5, 0) == "1e+1");
    Require(FormatExponential(ecma, 0.15, 0) == "1e-1");
    Require(FormatExponential(&custom, -0.0, 2) == "-0.00E0");
    Require(FormatExponential(&custom, 0.005, -1) == "5E-3");
    Require(FormatExponential(&custom, -std::numeric_limits<double>::infinity(), -1) == "-inf");

    DoubleToStringConverter noSpecials{0, nullptr, nullptr, 'e', -6, 21, 6, 0};
    bool ok = true;
    FormatExponential(&noSpecials, std::numeric_limits<double>::infinity(), -1, &ok);
    Require(!ok);
    ok = true;
    FormatExponential(&noSpecials, -std::numeric_limits<double>::infinity(), -1, &ok);
    Require(!ok);
    ok = true;
    FormatExponential(&noSpecials, std::numeric_limits<double>::quiet_NaN(), -1, &ok);
    Require(!ok);

    ok = true;
    FormatExponential(ecma, 1.0, -2, &ok);
    Require(!ok);
    ok = true;
    FormatExponential(ecma, 1.0, 101, &ok);
    Require(!ok);

    MappedObject<std::array<char, 4>> smallObj;
    auto& small = smallObj.ref();
    MappedObject<DoubleConversionStringBuilder> tooSmallObj;
    auto& tooSmall = tooSmallObj.ref();
    tooSmall = {{small.data(), static_cast<int>(small.size())}, 0};
    ExpectThrows([&] {
        _ZNK3WTF17double_conversion23DoubleToStringConverter13ToExponentialEdiPNS0_13StringBuilderE(
            ecma, 1.0, 2, &tooSmall);
    });

    MappedObject<DoubleConversionStringBuilder> finalizedObj;
    auto& finalized = finalizedObj.ref();
    finalized = {{small.data(), static_cast<int>(small.size())}, -1};
    ExpectThrows([&] {
        _ZNK3WTF17double_conversion23DoubleToStringConverter13ToExponentialEdiPNS0_13StringBuilderE(
            ecma, 1.0, -1, &finalized);
    });

    ExpectThrows([&] {
        _ZNK3WTF17double_conversion23DoubleToStringConverter13ToExponentialEdiPNS0_13StringBuilderE(
            nullptr, 1.0, -1, &tooSmall);
    });
    ExpectThrows([&] {
        _ZNK3WTF17double_conversion23DoubleToStringConverter13ToExponentialEdiPNS0_13StringBuilderE(
            ecma, 1.0, -1, nullptr);
    });

    MappedObject<std::array<char, 64>> outBufObj;
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const auto pageSize = static_cast<std::size_t>(info.dwPageSize);
    auto* readOnlyBuilder = static_cast<DoubleConversionStringBuilder*>(
        VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(readOnlyBuilder != nullptr);
#else
    const auto pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* readOnlyBuilder = static_cast<DoubleConversionStringBuilder*>(
        mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(readOnlyBuilder != MAP_FAILED);
#endif
    *readOnlyBuilder = {{outBufObj.ref().data(), static_cast<int>(outBufObj.ref().size())}, 0};
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(readOnlyBuilder, pageSize, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(readOnlyBuilder, pageSize, PROT_READ) == 0);
#endif
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnlyBuilder);
        g_expectedHostWriteSize = sizeof(DoubleConversionStringBuilder);
        g_expectedHostWriteHits = 0;
        errno = 37;
        ExpectThrows([&] {
            _ZNK3WTF17double_conversion23DoubleToStringConverter13ToExponentialEdiPNS0_13StringBuilderE(
                ecma, 3.1415, 2, readOnlyBuilder);
        });
        Require(g_expectedHostWriteHits == 1 && errno == 37);
    }
#ifdef _WIN32
    Require(VirtualFree(readOnlyBuilder, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(readOnlyBuilder, pageSize) == 0);
#endif
    return 0;
}
