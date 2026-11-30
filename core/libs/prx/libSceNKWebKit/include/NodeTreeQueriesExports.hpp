#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/NodeAbi.hpp"
#include "prx/libSceNKWebKit/src/ShadowTreeAbi.hpp"

#include <cstdint>

extern "C" {

std::uint32_t APS5_VABI _ZNK7WebCore4Node16computeNodeIndexEv(const NKWebKit::WebCoreAbi::Node* self);
std::uint32_t APS5_VABI _ZNK7WebCore13ContainerNode15countChildNodesEv(const NKWebKit::WebCoreAbi::ContainerNode* self);
bool APS5_VABI _ZNK7WebCore4Node14isDescendantOfERKS0_(const NKWebKit::WebCoreAbi::Node* self, const NKWebKit::WebCoreAbi::Node* other);
bool APS5_VABI _ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_(const NKWebKit::WebCoreAbi::Node* self, const NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::Node* APS5_VABI _ZNK7WebCore4Node10shadowHostEv(const NKWebKit::WebCoreAbi::Node* self);
NKWebKit::WebCoreAbi::Node* APS5_VABI _ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE(const NKWebKit::WebCoreAbi::TreeScope* self, NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::Node* APS5_VABI _ZNK7WebCore9TreeScope26ancestorElementInThisScopeEPNS_7ElementE(const NKWebKit::WebCoreAbi::TreeScope* self, NKWebKit::WebCoreAbi::Node* element);

}
