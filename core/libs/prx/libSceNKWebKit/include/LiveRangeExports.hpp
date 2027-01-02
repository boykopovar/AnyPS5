#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/DocumentStateExports.hpp"
#include "prx/libSceNKWebKit/include/TreeWalkerExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/DomLiveRange.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace NKWebKit::WebCoreAbi {

template <typename TNumber>
struct ExceptionOrNumber {
    union {
        TNumber value;
        DomException exception;
    };
    bool hasValue;

    explicit ExceptionOrNumber(TNumber number) : value(number), hasValue(true) {}
    explicit ExceptionOrNumber(DomException error) : exception(error), hasValue(false) {}
    ExceptionOrNumber(const ExceptionOrNumber&) = delete;
    ExceptionOrNumber& operator=(const ExceptionOrNumber&) = delete;
    ~ExceptionOrNumber() { if (!hasValue) WtfAbi::Release(exception.message); }
};

static_assert(sizeof(ExceptionOrNumber<std::int16_t>) == 24);
static_assert(offsetof(ExceptionOrNumber<std::int16_t>, value) == 0);
static_assert(offsetof(ExceptionOrNumber<std::int16_t>, exception) == 0);
static_assert(offsetof(ExceptionOrNumber<std::int16_t>, hasValue) == 16);

}

extern "C" {

NKWebKit::Dom::LiveRangeRef APS5_VABI _ZN7WebCore5Range6createERNS_8DocumentE(NKWebKit::WebCoreAbi::Document* document);
NKWebKit::Dom::LiveRangeRef APS5_VABI _ZN7WebCore8Document11createRangeEv(NKWebKit::WebCoreAbi::Document* self);
NKWebKit::Dom::LiveRangeRef APS5_VABI _ZNK7WebCore5Range10cloneRangeEv(const NKWebKit::WebCoreAbi::LiveRange* self);
NKWebKit::Dom::LiveRangeRef APS5_VABI _ZN7WebCore15createLiveRangeERKNS_11SimpleRangeE(const NKWebKit::Dom::TreeSpan* range);
void APS5_VABI _ZN7WebCore5RangeD1Ev(NKWebKit::WebCoreAbi::LiveRange* self);
void APS5_VABI _ZN7WebCore5RangeD2Ev(NKWebKit::WebCoreAbi::LiveRange* self);

NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore5Range14setStartBeforeERNS_4NodeE(NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore5Range13setStartAfterERNS_4NodeE(NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore5Range12setEndBeforeERNS_4NodeE(NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore5Range11setEndAfterERNS_4NodeE(NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore5Range10selectNodeERNS_4NodeE(NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::ExceptionOrVoid APS5_VABI _ZN7WebCore5Range18selectNodeContentsERNS_4NodeE(NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* node);
void APS5_VABI _ZN7WebCore5Range8collapseEb(NKWebKit::WebCoreAbi::LiveRange* self, bool toStart);

NKWebKit::WebCoreAbi::ExceptionOrNumber<bool> APS5_VABI _ZN7WebCore5Range14isPointInRangeERNS_4NodeEj(NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* container, std::uint32_t offset);
NKWebKit::WebCoreAbi::ExceptionOrNumber<std::int16_t> APS5_VABI _ZNK7WebCore5Range12comparePointERNS_4NodeEj(const NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* container, std::uint32_t offset);
NKWebKit::WebCoreAbi::ExceptionOrNumber<std::uint8_t> APS5_VABI _ZNK7WebCore5Range11compareNodeERNS_4NodeE(const NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* node);
bool APS5_VABI _ZNK7WebCore5Range14intersectsNodeERNS_4NodeE(const NKWebKit::WebCoreAbi::LiveRange* self, NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore5Range8toStringEv(const NKWebKit::WebCoreAbi::LiveRange* self);

NKWebKit::Dom::TreeSpan APS5_VABI _ZN7WebCore15makeSimpleRangeERKNS_5RangeE(const NKWebKit::WebCoreAbi::LiveRange* range);
std::optional<NKWebKit::Dom::TreeSpan> APS5_VABI _ZN7WebCore15makeSimpleRangeEPKNS_5RangeE(const NKWebKit::WebCoreAbi::LiveRange* range);
std::optional<NKWebKit::Dom::TreeSpan> APS5_VABI _ZN7WebCore22makeRangeSelectingNodeERNS_4NodeE(NKWebKit::WebCoreAbi::Node* node);

}
