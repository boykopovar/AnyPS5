#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/libSceJsc.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using Jsc::WtfAbi::Utf8CString;
using Jsc::WtfAbi::CStringBuffer;
using Jsc::WtfAbi::ExpectedCString;
using Jsc::WtfAbi::String;
using Jsc::WtfAbi::StringImpl;
using Jsc::WtfAbi::StringView;
using Jsc::WtfAbi::UTF8ConversionError;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF UTF-8 check failed at line %d\n", line);
        std::abort();
    }
}

template<typename Exception, typename Function> bool Throws(Function function) {
    try {
        function();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

unsigned char* MapGuardedPages() {
    const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
    auto* const pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Check(pages != nullptr, __LINE__);
    DWORD previous = 0;
    Check(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0, __LINE__);
#else
    void* const mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    Check(mapped != MAP_FAILED, __LINE__);
    auto* const pages = static_cast<unsigned char*>(mapped);
    Check(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0, __LINE__);
#endif
    return pages;
}

void ProtectReadOnly(void* page) {
    const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
    DWORD previous = 0;
    Check(VirtualProtect(page, pageSize, PAGE_READONLY, &previous) != 0, __LINE__);
#else
    Check(mprotect(page, pageSize, PROT_READ) == 0, __LINE__);
#endif
}

void UnmapGuardedPages(unsigned char* pages) {
#ifdef _WIN32
    Check(VirtualFree(pages, 0, MEM_RELEASE) != 0, __LINE__);
#else
    Check(munmap(pages, HostPageSize() * 3) == 0, __LINE__);
#endif
}

template<typename Function> bool GuestFaults(Function function) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

template<typename Function> bool GuestFaultsKeepingErrno(Function function) {
    errno = 71;
    return GuestFaults(function) && errno == 71;
}

std::string Bytes(const Utf8CString& string) {
    return string.buffer ? std::string(reinterpret_cast<const char*>(string.buffer + 1), string.buffer->length) : std::string();
}

bool HoldsBytes(const Utf8CString& string, const std::string& expected) {
    if (!string.buffer || string.buffer->refCount != 1 || string.buffer->length != expected.size()) return false;
    const char* data = reinterpret_cast<const char*>(string.buffer + 1);
    return !std::memcmp(data, expected.data(), expected.size()) && !data[expected.size()];
}

bool HoldsBytes(const ExpectedCString& expected, const std::string& bytes) {
    return expected.hasValue && HoldsBytes(expected.value, bytes);
}

bool HoldsError(const ExpectedCString& expected, UTF8ConversionError error) {
    return !expected.hasValue && expected.error == error;
}

String Make8(const char* text) {
    return _ZN3WTF10StringImpl6createEPKh(reinterpret_cast<const unsigned char*>(text));
}

String Make16(const char16_t* text) {
    String result;
    _ZN3WTF6StringC1EPKDs(&result, text);
    return result;
}

struct ImplResult {
    UTF8ConversionError error;
    std::string output;
};

ImplResult Utf8Impl(const std::u16string& source, Jsc::WtfAbi::ConversionMode mode) {
    char storage[64] = {};
    char* buffer = storage;
    const UTF8ConversionError error = _ZN3WTF10StringImpl8utf8ImplEPKDsjRPcmNS_14ConversionModeE(source.data(), static_cast<unsigned>(source.size()), buffer, source.size() * 3, mode);
    return {error, std::string(storage, buffer)};
}

void TestUtf8Impl() {
    const std::u16string leadAtEnd{u'a', char16_t(0xD800)};
    auto lenientEnd = Utf8Impl(leadAtEnd, Jsc::WtfAbi::LenientConversion);
    Check(lenientEnd.error == UTF8ConversionError::None && lenientEnd.output == "a\xED\xA0\x80", __LINE__);
    auto strictEnd = Utf8Impl(leadAtEnd, Jsc::WtfAbi::StrictConversion);
    Check(strictEnd.error == UTF8ConversionError::SourceExhausted && strictEnd.output == "a", __LINE__);
    auto replacedEnd = Utf8Impl(leadAtEnd, Jsc::WtfAbi::StrictConversionReplacingUnpairedSurrogatesWithFFFD);
    Check(replacedEnd.error == UTF8ConversionError::None && replacedEnd.output == "a\xEF\xBF\xBD", __LINE__);

    const std::u16string leadFirst{char16_t(0xD800), u'a'};
    Check(Utf8Impl(leadFirst, Jsc::WtfAbi::LenientConversion).output == "\xEF\xBF\xBD" "a", __LINE__);
    auto strictIllegal = Utf8Impl(leadFirst, Jsc::WtfAbi::StrictConversion);
    Check(strictIllegal.error == UTF8ConversionError::IllegalSource && strictIllegal.output.empty(), __LINE__);

    const std::u16string mixed{char16_t(0xDC00), u'a', char16_t(0xD83D), char16_t(0xDE00), char16_t(0xD800)};
    auto mixedReplaced = Utf8Impl(mixed, Jsc::WtfAbi::StrictConversionReplacingUnpairedSurrogatesWithFFFD);
    Check(mixedReplaced.error == UTF8ConversionError::None && mixedReplaced.output == "\xEF\xBF\xBD" "a\xF0\x9F\x98\x80\xEF\xBF\xBD", __LINE__);

    Check(Throws<std::length_error>([] {
        const char16_t source[] = {0x20AC};
        char storage[2];
        char* buffer = storage;
        _ZN3WTF10StringImpl8utf8ImplEPKDsjRPcmNS_14ConversionModeE(source, 1, buffer, 2, Jsc::WtfAbi::LenientConversion);
    }), __LINE__);
}

void TestStringImplUtf8() {
    String latin1 = Make8("caf\xE9");
    Check(HoldsBytes(_ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(latin1.impl, Jsc::WtfAbi::StrictConversion), "caf\xC3\xA9"), __LINE__);
    Check(HoldsBytes(_ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(latin1.impl, 3, 1, Jsc::WtfAbi::StrictConversion), "\xC3\xA9"), __LINE__);
    Check(HoldsBytes(_ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(latin1.impl, 4, 0, Jsc::WtfAbi::StrictConversion), ""), __LINE__);
    Check(Throws<std::out_of_range>([&] { _ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(latin1.impl, 2, 3, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(Throws<std::out_of_range>([&] { _ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(latin1.impl, 5, 0, Jsc::WtfAbi::LenientConversion); }), __LINE__);

    const char16_t text[] = {u'x', 0xDC00, u'y', 0x4E2D, 0};
    String wide = Make16(text);
    Check(HoldsBytes(_ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(wide.impl, Jsc::WtfAbi::LenientConversion), "x\xEF\xBF\xBDy\xE4\xB8\xAD"), __LINE__);
    Check(HoldsError(_ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(wide.impl, Jsc::WtfAbi::StrictConversion), UTF8ConversionError::IllegalSource), __LINE__);
    Check(HoldsBytes(_ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(wide.impl, 2, 2, Jsc::WtfAbi::StrictConversion), "y\xE4\xB8\xAD"), __LINE__);
    Check(Throws<std::invalid_argument>([] { _ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(nullptr, Jsc::WtfAbi::LenientConversion); }), __LINE__);
}

void TestStringViewUtf8() {
    StringView null{nullptr, 0, true};
    Check(HoldsBytes(_ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&null, Jsc::WtfAbi::StrictConversion), ""), __LINE__);
    const unsigned char latin1[] = {'a', 0xFC};
    StringView narrow{latin1, 2, true};
    Check(HoldsBytes(_ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&narrow, Jsc::WtfAbi::StrictConversion), "a\xC3\xBC"), __LINE__);
    const char16_t utf16[] = {0xD83D, 0xDE00, 0xD83D};
    StringView wide{utf16, 3, false};
    Check(HoldsError(_ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&wide, Jsc::WtfAbi::StrictConversion), UTF8ConversionError::SourceExhausted), __LINE__);
    Check(HoldsBytes(_ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&wide, Jsc::WtfAbi::StrictConversionReplacingUnpairedSurrogatesWithFFFD), "\xF0\x9F\x98\x80\xEF\xBF\xBD"), __LINE__);
    Check(HoldsBytes(_ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&wide, Jsc::WtfAbi::LenientConversion), "\xF0\x9F\x98\x80\xED\xA0\xBD"), __LINE__);
    StringView emptyWide{utf16, 0, false};
    Check(HoldsBytes(_ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&emptyWide, Jsc::WtfAbi::StrictConversion), ""), __LINE__);
}

void TestStringUtf8() {
    String null;
    Check(HoldsBytes(_ZNK3WTF6String10tryGetUtf8Ev(&null), ""), __LINE__);
    Check(HoldsBytes(_ZNK3WTF6String4utf8Ev(&null), ""), __LINE__);

    const char16_t text[] = {u'a', 0xDFFF, 0};
    String wide = Make16(text);
    Check(HoldsBytes(_ZNK3WTF6String10tryGetUtf8Ev(&wide), "a\xEF\xBF\xBD"), __LINE__);
    Check(HoldsBytes(_ZNK3WTF6String4utf8Ev(&wide), "a\xEF\xBF\xBD"), __LINE__);
    Check(HoldsError(_ZNK3WTF6String10tryGetUtf8ENS_14ConversionModeE(&wide, Jsc::WtfAbi::StrictConversion), UTF8ConversionError::IllegalSource), __LINE__);
    Check(HoldsBytes(_ZNK3WTF6String10tryGetUtf8ENS_14ConversionModeE(&wide, Jsc::WtfAbi::StrictConversionReplacingUnpairedSurrogatesWithFFFD), "a\xEF\xBF\xBD"), __LINE__);

    String ascii = Make8("hello");
    Utf8CString converted = _ZNK3WTF6String4utf8Ev(&ascii);
    Check(Bytes(converted) == "hello", __LINE__);
    ++converted.buffer->refCount;
    {
        Utf8CString second(converted.buffer);
    }
    Check(converted.buffer->refCount == 1, __LINE__);
    Check(Throws<std::invalid_argument>([] { _ZNK3WTF6String4utf8Ev(nullptr); }), __LINE__);
}

void TestGuestPointerGuards() {
    unsigned char* const pages = MapGuardedPages();
    const std::size_t pageSize = HostPageSize();
    unsigned char* const guard = pages + pageSize;
    unsigned char* const readOnly = pages + pageSize * 2;

    const auto* const unmapped8 = reinterpret_cast<const unsigned char*>(static_cast<std::uintptr_t>(0x10));
    const auto* const unmapped16 = reinterpret_cast<const char16_t*>(static_cast<std::uintptr_t>(0x10));
    auto* const unmappedImpl = reinterpret_cast<StringImpl*>(static_cast<std::uintptr_t>(0x10));
    auto* const unmappedView = reinterpret_cast<StringView*>(static_cast<std::uintptr_t>(0x10));
    auto* const unmappedString = reinterpret_cast<String*>(static_cast<std::uintptr_t>(0x10));
    auto* const guardImpl = reinterpret_cast<StringImpl*>(guard);
    auto* const guardView = reinterpret_cast<StringView*>(guard);
    auto* const guardString = reinterpret_cast<String*>(guard);

    const unsigned char latin1[] = {'a', 0xFC};
    StringImpl latin1Impl{2, 2, latin1, Jsc::WtfAbi::StringImplFlag8Bit};
    errno = 71;
    Check(HoldsBytes(_ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(&latin1Impl, Jsc::WtfAbi::StrictConversion), "a\xC3\xBC") && errno == 71, __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(unmappedImpl, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(guardImpl, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(unmappedImpl, 0, 1, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(guardImpl, 0, 1, Jsc::WtfAbi::LenientConversion); }), __LINE__);

    StringImpl unmappedData{2, 4, unmapped8, Jsc::WtfAbi::StringImplFlag8Bit};
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(&unmappedData, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    StringImpl guarded8{2, 4, guard, Jsc::WtfAbi::StringImplFlag8Bit};
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(&guarded8, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    StringImpl guarded16{2, 4, guard, 0};
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringImpl10tryGetUtf8ENS_14ConversionModeE(&guarded16, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(&guarded16, 0, 1, Jsc::WtfAbi::LenientConversion); }), __LINE__);

    std::memcpy(pages + pageSize - 2, "ab", 2);
    StringImpl straddle8{2, 4, pages + pageSize - 2, Jsc::WtfAbi::StringImplFlag8Bit};
    errno = 71;
    Check(HoldsBytes(_ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(&straddle8, 0, 2, Jsc::WtfAbi::StrictConversion), "ab") && errno == 71, __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringImpl18tryGetUtf8ForRangeEjjNS_14ConversionModeE(&straddle8, 2, 2, Jsc::WtfAbi::LenientConversion); }), __LINE__);

    StringView validView{latin1, 2, true};
    errno = 71;
    Check(HoldsBytes(_ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&validView, Jsc::WtfAbi::StrictConversion), "a\xC3\xBC") && errno == 71, __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(unmappedView, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(guardView, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    StringView unmappedChars8{unmapped8, 4, true};
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&unmappedChars8, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    StringView unmappedChars16{unmapped16, 2, false};
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&unmappedChars16, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    StringView guardedChars8{guard, 4, true};
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&guardedChars8, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    StringView guardedChars16{guard, 2, false};
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF10StringView10tryGetUtf8ENS_14ConversionModeE(&guardedChars16, Jsc::WtfAbi::LenientConversion); }), __LINE__);

    String ascii = Make8("hello");
    errno = 71;
    Check(HoldsBytes(_ZNK3WTF6String10tryGetUtf8Ev(&ascii), "hello") && errno == 71, __LINE__);
    errno = 71;
    Check(HoldsBytes(_ZNK3WTF6String4utf8Ev(&ascii), "hello") && errno == 71, __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String10tryGetUtf8ENS_14ConversionModeE(unmappedString, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String10tryGetUtf8Ev(unmappedString); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String4utf8Ev(unmappedString); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String10tryGetUtf8ENS_14ConversionModeE(guardString, Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String10tryGetUtf8Ev(guardString); }), __LINE__);
    Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String4utf8Ev(guardString); }), __LINE__);
    {
        String string(unmappedImpl);
        Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String10tryGetUtf8ENS_14ConversionModeE(&string, Jsc::WtfAbi::LenientConversion); }), __LINE__);
        Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String10tryGetUtf8Ev(&string); }), __LINE__);
        Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String4utf8Ev(&string); }), __LINE__);
        string.Release();
    }
    {
        String string(guardImpl);
        Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String10tryGetUtf8ENS_14ConversionModeE(&string, Jsc::WtfAbi::LenientConversion); }), __LINE__);
        Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String10tryGetUtf8Ev(&string); }), __LINE__);
        Check(GuestFaultsKeepingErrno([&] { _ZNK3WTF6String4utf8Ev(&string); }), __LINE__);
        string.Release();
    }

    const char16_t asciiText[] = {u'a'};
    char output[8] = {};
    char* outputBuffer = output;
    errno = 71;
    Check(_ZN3WTF10StringImpl8utf8ImplEPKDsjRPcmNS_14ConversionModeE(asciiText, 1, outputBuffer, sizeof(output), Jsc::WtfAbi::LenientConversion) == UTF8ConversionError::None && outputBuffer == output + 1 && output[0] == 'a' && errno == 71, __LINE__);
    outputBuffer = output;
    Check(GuestFaultsKeepingErrno([&] { _ZN3WTF10StringImpl8utf8ImplEPKDsjRPcmNS_14ConversionModeE(reinterpret_cast<const char16_t*>(guard), 1, outputBuffer, sizeof(output), Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(outputBuffer == output && output[0] == 'a', __LINE__);
    outputBuffer = output;
    Check(GuestFaultsKeepingErrno([&] { _ZN3WTF10StringImpl8utf8ImplEPKDsjRPcmNS_14ConversionModeE(unmapped16, 1, outputBuffer, sizeof(output), Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(outputBuffer == output && output[0] == 'a', __LINE__);
    readOnly[0] = 'Z';
    ProtectReadOnly(readOnly);
    outputBuffer = reinterpret_cast<char*>(readOnly);
    Check(GuestFaultsKeepingErrno([&] { _ZN3WTF10StringImpl8utf8ImplEPKDsjRPcmNS_14ConversionModeE(asciiText, 1, outputBuffer, sizeof(output), Jsc::WtfAbi::LenientConversion); }), __LINE__);
    Check(outputBuffer == reinterpret_cast<char*>(readOnly) && readOnly[0] == 'Z', __LINE__);

    UnmapGuardedPages(pages);
}

}  // namespace

int main() {
    TestUtf8Impl();
    TestStringImplUtf8();
    TestStringViewUtf8();
    TestStringUtf8();
    TestGuestPointerGuards();
    std::puts("WTF UTF-8 tests passed");
    return 0;
}
