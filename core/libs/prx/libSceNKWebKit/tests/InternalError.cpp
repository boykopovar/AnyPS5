#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "ProgramSdkVersion.hpp"
#include "ResourceErrorForms.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <cerrno>
#include <cstdint>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using NKWebKit::WebCoreAbi::ResourceErrorType;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::URL;
using ResourceErrorForms::CodeOffset;
using ResourceErrorForms::DescriptionOffset;
using ResourceErrorForms::FailingUrlOffset;
using ResourceErrorForms::Form;
using ResourceErrorForms::Memory;
using ResourceErrorForms::TypeOffset;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "InternalError check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

std::string Read(const StringImpl* impl) {
    if (!impl) return "<null>";
    Require((impl->hashAndFlags & 4) != 0);
    return std::string(static_cast<const char*>(impl->data), impl->length);
}

StringImpl* Domain(const Memory& error) {
    return error.Read<StringImpl*>(0);
}

StringImpl* Description(const Memory& error) {
    return error.Read<StringImpl*>(DescriptionOffset);
}

StringImpl* UrlText(const Memory& error) {
    return error.Read<StringImpl*>(FailingUrlOffset);
}

void CheckFields(const Memory& error, const Form& form) {
    Require(Read(Domain(error)) == "WebKitErrorDomain");
    Require(Read(Description(error)) == "WebKit encountered an internal error");
    Require(error.Read<int>(CodeOffset) == 300);
    Require(error.Read<ResourceErrorType>(TypeOffset) == ResourceErrorType::General);
    Require(error.HasUnsetPlatformFields(form));
}

void ReleaseTexts(const Memory& error) {
    NKWebKit::WtfAbi::Release(Domain(error));
    NKWebKit::WtfAbi::Release(Description(error));
    NKWebKit::WtfAbi::Release(UrlText(error));
}

void TestInternalError(const Form& form) {
    ProgramSdkVersion::Set(form.sdk);
    const char text[] = "https://user@example.com/path?q#f";
    StringImpl urlImpl{0x40000002, static_cast<unsigned>(sizeof(text) - 1), text, 4};
    URL url{};
    url.impl = &urlImpl;
    url.bits = 0x12345678;
    url.userStart = 8;
    url.userEnd = 12;
    url.passwordEnd = 12;
    url.hostEnd = 24;
    url.pathAfterLastSlash = 25;
    url.pathEnd = 29;
    url.queryEnd = 31;

    Memory first;
    Require(_ZN7WebCore13internalErrorERKN3WTF3URLE(first.Get(), &url) == first.Get());
    CheckFields(first, form);
    Require(Domain(first)->refCount == 2);
    const URL failingUrl = first.Read<URL>(FailingUrlOffset);
    Require(std::memcmp(&failingUrl, &url, sizeof(URL)) == 0);
    Require(urlImpl.refCount == 0x40000004);

    Memory copy;
    _ZNK7WebCore17ResourceErrorBase12isolatedCopyEv(copy.Get(), first.Get());
    CheckFields(copy, form);
    Require(Domain(copy) != Domain(first) && UrlText(copy) != &urlImpl && Read(UrlText(copy)) == text);

    Memory second;
    _ZN7WebCore13internalErrorERKN3WTF3URLE(second.Get(), &url);
    Require(Domain(second) != Domain(first));
    Require(urlImpl.refCount == 0x40000006);

    URL null{};
    Memory withoutURL;
    _ZN7WebCore13internalErrorERKN3WTF3URLE(withoutURL.Get(), &null);
    Require(withoutURL.IsZero({FailingUrlOffset, sizeof(URL)}));
    CheckFields(withoutURL, form);

    Memory unused;
    bool threw = false;
    try {
        _ZN7WebCore13internalErrorERKN3WTF3URLE(unused.Get(), nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    threw = false;
    try {
        _ZN7WebCore13internalErrorERKN3WTF3URLE(nullptr, &url);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    Require(urlImpl.refCount == 0x40000006);

    unsigned char savedBytes[sizeof(URL)];
    std::memcpy(savedBytes, &url, sizeof(URL));
    for (auto bad : {static_cast<const URL*>(nullptr), reinterpret_cast<const URL*>(std::uintptr_t{0x10}), reinterpret_cast<const URL*>(~std::uintptr_t{0})}) {
        if (!bad) continue;
        threw = false;
        int savedErrno = errno;
        try {
            _ZN7WebCore13internalErrorERKN3WTF3URLE(unused.Get(), bad);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
        Require(errno == savedErrno);
        Require(std::memcmp(&url, savedBytes, sizeof(URL)) == 0);
        Require(urlImpl.refCount == 0x40000006);
    }

    URL badImplGuest{};
    badImplGuest.impl = reinterpret_cast<StringImpl*>(std::uintptr_t{0x10});
    threw = false;
    try {
        _ZN7WebCore13internalErrorERKN3WTF3URLE(unused.Get(), &badImplGuest);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    Require(urlImpl.refCount == 0x40000006);

    unsigned char implBefore[sizeof(StringImpl)];
    std::memcpy(implBefore, &urlImpl, sizeof(StringImpl));
#ifdef _WIN32
    void* readOnlyPage = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void* readOnlyPage = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
#endif
#ifdef _WIN32
    Require(readOnlyPage != nullptr);
#else
    Require(readOnlyPage != MAP_FAILED);
#endif
    std::memcpy(readOnlyPage, &urlImpl, sizeof(StringImpl));
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(readOnlyPage, 4096, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(readOnlyPage, 4096, PROT_READ) == 0);
#endif
    URL readOnlyImplGuest{};
    readOnlyImplGuest.impl = static_cast<StringImpl*>(readOnlyPage);
    threw = false;
    try {
        _ZN7WebCore13internalErrorERKN3WTF3URLE(unused.Get(), &readOnlyImplGuest);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    unsigned char implAfter[sizeof(StringImpl)];
    std::memcpy(implAfter, readOnlyPage, sizeof(StringImpl));
    Require(std::memcmp(implBefore, implAfter, sizeof(StringImpl)) == 0);
    Require(urlImpl.refCount == 0x40000006);
#ifdef _WIN32
    Require(VirtualFree(readOnlyPage, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(readOnlyPage, 4096) == 0);
#endif

    for (const auto* error : {&first, &copy, &second, &withoutURL}) ReleaseTexts(*error);
    Require(urlImpl.refCount == 0x40000002);
}

}

int main() {
    for (const auto& form : ResourceErrorForms::Forms) TestInternalError(form);
    return 0;
}
