#pragma once

#include "prx/libSceNKWebKit/include/TreeWalkerExports.hpp"
#include "prx/libSceNKWebKit/src/StaticNodeList.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace NKWebKit::WebCoreAbi {

template <typename TValue>
struct ExceptionOr {
    union {
        TValue value;
        DomException exception;
    };
    bool hasValue;

    explicit ExceptionOr(TValue result) : value(result), hasValue(true) {}
    explicit ExceptionOr(DomException error) : exception(error), hasValue(false) {}
    ExceptionOr(const ExceptionOr&) = delete;
    ExceptionOr& operator=(const ExceptionOr&) = delete;
    ~ExceptionOr() { if (!hasValue) WtfAbi::Release(exception.message); }
};

static_assert(sizeof(ExceptionOr<bool>) == 24);
static_assert(sizeof(ExceptionOr<void*>) == 24);
static_assert(offsetof(ExceptionOr<void*>, value) == 0);
static_assert(offsetof(ExceptionOr<void*>, exception) == 0);
static_assert(offsetof(ExceptionOr<void*>, hasValue) == 16);

}

extern "C" {

NKWebKit::WebCoreAbi::ExceptionOr<NKWebKit::WebCoreAbi::Element*> APS5_VABI _ZN7WebCore13ContainerNode13querySelectorERKN3WTF6StringE(NKWebKit::WebCoreAbi::ContainerNode* self, const NKWebKit::WtfAbi::String* selectors);
NKWebKit::WebCoreAbi::ExceptionOr<NKWebKit::WebCoreAbi::StaticNodeList*> APS5_VABI _ZN7WebCore13ContainerNode16querySelectorAllERKN3WTF6StringE(NKWebKit::WebCoreAbi::ContainerNode* self, const NKWebKit::WtfAbi::String* selectors);
NKWebKit::WebCoreAbi::ExceptionOr<bool> APS5_VABI _ZN7WebCore7Element7matchesERKN3WTF6StringE(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::String* selector);
NKWebKit::WebCoreAbi::ExceptionOr<NKWebKit::WebCoreAbi::Element*> APS5_VABI _ZN7WebCore7Element7closestERKN3WTF6StringE(NKWebKit::WebCoreAbi::Element* self, const NKWebKit::WtfAbi::String* selector);

NKWebKit::WebCoreAbi::Node* APS5_VABI _ZNK7WebCore14StaticNodeList4itemEj(const NKWebKit::WebCoreAbi::StaticNodeList* self, std::uint32_t index);
void APS5_VABI _ZN7WebCore14StaticNodeListD0Ev(NKWebKit::WebCoreAbi::StaticNodeList* self);
void APS5_VABI _ZN7WebCore14StaticNodeListD1Ev(NKWebKit::WebCoreAbi::StaticNodeList* self);

}
