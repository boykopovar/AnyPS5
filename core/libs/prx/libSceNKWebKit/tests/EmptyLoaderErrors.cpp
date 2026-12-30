#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "ProgramSdkVersion.hpp"
#include "ResourceErrorForms.hpp"

#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

using NKWebKit::WebCoreAbi::ResourceErrorType;
using ResourceErrorForms::Form;
using ResourceErrorForms::Memory;

using ErrorFunction = void* (APS5_VABI*)(void*, const void*, const void*);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "empty loader error check failed at line %u\n", location.line());
        std::abort();
    }
}

void CheckEmpty(const Memory& error, const Form& form, ResourceErrorType type) {
    Require(error.IsZero({0, ResourceErrorForms::TypeOffset}));
    Require(error.Read<ResourceErrorType>(ResourceErrorForms::TypeOffset) == type);
    Require(error.HasUnsetPlatformFields(form));
}

void Check(ErrorFunction function, ResourceErrorType type) {
    const int client = 0;
    const int argument = 0;
    for (const auto& form : ResourceErrorForms::Forms) {
        ProgramSdkVersion::Set(form.sdk);
        Memory error;
        Require(function(error.Get(), &client, &argument) == error.Get());
        CheckEmpty(error, form, type);
        Memory copy;
        Require(_ZNK7WebCore17ResourceErrorBase12isolatedCopyEv(copy.Get(), error.Get()) == copy.Get());
        CheckEmpty(copy, form, type);
        Memory withoutArguments;
        function(withoutArguments.Get(), nullptr, nullptr);
        CheckEmpty(withoutArguments, form, type);
    }
    bool threw = false;
    try {
        function(nullptr, &client, &argument);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

}

int main() {
    Require(static_cast<int>(ResourceErrorType::Null) == 0);
    Require(static_cast<int>(ResourceErrorType::General) == 1);
    Require(static_cast<int>(ResourceErrorType::AccessControl) == 2);
    Require(static_cast<int>(ResourceErrorType::Cancellation) == 3);
    Require(static_cast<int>(ResourceErrorType::Timeout) == 4);
    Check(_ZNK7WebCore22EmptyFrameLoaderClient14cancelledErrorERKNS_15ResourceRequestE, ResourceErrorType::Cancellation);
    Check(_ZNK7WebCore22EmptyFrameLoaderClient12blockedErrorERKNS_15ResourceRequestE, ResourceErrorType::Null);
    Check(_ZNK7WebCore22EmptyFrameLoaderClient18cannotShowURLErrorERKNS_15ResourceRequestE, ResourceErrorType::Null);
    Check(_ZNK7WebCore22EmptyFrameLoaderClient21fileDoesNotExistErrorERKNS_16ResourceResponseE, ResourceErrorType::Null);
    Check(_ZNK7WebCore22EmptyFrameLoaderClient23cannotShowMIMETypeErrorERKNS_16ResourceResponseE, ResourceErrorType::Null);
    Check(_ZNK7WebCore22EmptyFrameLoaderClient25pluginWillHandleLoadErrorERKNS_16ResourceResponseE, ResourceErrorType::Null);
    Check(_ZNK7WebCore22EmptyFrameLoaderClient28blockedByContentBlockerErrorERKNS_15ResourceRequestE, ResourceErrorType::Null);
    Check(_ZNK7WebCore22EmptyFrameLoaderClient31interruptedForPolicyChangeErrorERKNS_15ResourceRequestE, ResourceErrorType::Null);
    return 0;
}
