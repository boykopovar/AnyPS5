#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/PerspectiveTransformOperationExports.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace WebCore {

enum class LegacyTransformOperationType : std::uint32_t {
    ScaleX,
    ScaleY,
    Scale,
    TranslateX,
    TranslateY,
    Translate,
    Rotate,
    SkewX,
    SkewY,
    Skew,
    Matrix,
    ScaleZ,
    Scale3D,
    TranslateZ,
    Translate3D,
    RotateX,
    RotateY,
    Rotate3D,
    Matrix3D,
    Perspective,
    Identity,
    None
};

using IdentityTransformOperation = LegacyTransformOperation;

struct ScaleTransformOperation {
    LegacyTransformOperation m_base;
    double m_x;
    double m_y;
    double m_z;
};

static_assert(sizeof(LegacyTransformOperationType) == 4);
static_assert(static_cast<std::uint32_t>(LegacyTransformOperationType::Scale3D) == 12);
static_assert(static_cast<std::uint32_t>(LegacyTransformOperationType::Perspective) == 19);
static_assert(static_cast<std::uint32_t>(LegacyTransformOperationType::Identity) == 20);
static_assert(sizeof(IdentityTransformOperation) == 16);
static_assert(sizeof(ScaleTransformOperation) == 40);
static_assert(offsetof(ScaleTransformOperation, m_x) == 16);
static_assert(offsetof(ScaleTransformOperation, m_y) == 24);
static_assert(offsetof(ScaleTransformOperation, m_z) == 32);

}

extern "C" {

WebCore::IdentityTransformOperation** APS5_VABI _ZN7WebCore26IdentityTransformOperation6createEv(WebCore::IdentityTransformOperation** result);
void APS5_VABI _ZN7WebCore26IdentityTransformOperationC1Ev(WebCore::IdentityTransformOperation* self);
void APS5_VABI _ZN7WebCore26IdentityTransformOperationC2Ev(WebCore::IdentityTransformOperation* self);
void APS5_VABI _ZN7WebCore26IdentityTransformOperationD0Ev(WebCore::IdentityTransformOperation* self);
void APS5_VABI _ZN7WebCore26IdentityTransformOperationD1Ev(WebCore::IdentityTransformOperation* self);
void APS5_VABI _ZN7WebCore26IdentityTransformOperationD2Ev(WebCore::IdentityTransformOperation* self);
WebCore::LegacyTransformOperation** APS5_VABI _ZNK7WebCore26IdentityTransformOperation5cloneEv(WebCore::LegacyTransformOperation** result, const WebCore::IdentityTransformOperation* self);
bool APS5_VABI _ZNK7WebCore26IdentityTransformOperation10isIdentityEv(const WebCore::IdentityTransformOperation* self);
bool APS5_VABI _ZNK7WebCore26IdentityTransformOperationeqERKNS_18TransformOperationE(const WebCore::IdentityTransformOperation* self, const WebCore::LegacyTransformOperation& other);
bool APS5_VABI _ZNK7WebCore26IdentityTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(const WebCore::IdentityTransformOperation* self, WebCore::TransformationMatrix& transform, const WebCore::FloatSize& borderBoxSize);
WebCore::LegacyTransformOperation** APS5_VABI _ZN7WebCore26IdentityTransformOperation5blendEPKNS_18TransformOperationEdb(WebCore::LegacyTransformOperation** result, WebCore::IdentityTransformOperation* self, const WebCore::LegacyTransformOperation* from, double progress, bool blendToIdentity);
void APS5_VABI _ZNK7WebCore26IdentityTransformOperation4dumpERN3WTF10TextStreamE(const WebCore::IdentityTransformOperation* self, NKWebKit::WtfAbi::TextStream& stream);

WebCore::ScaleTransformOperation** APS5_VABI _ZN7WebCore23ScaleTransformOperation6createEddNS_18TransformOperation13OperationTypeE(WebCore::ScaleTransformOperation** result, double sx, double sy, WebCore::LegacyTransformOperationType type);
WebCore::ScaleTransformOperation** APS5_VABI _ZN7WebCore23ScaleTransformOperation6createEdddNS_18TransformOperation13OperationTypeE(WebCore::ScaleTransformOperation** result, double sx, double sy, double sz, WebCore::LegacyTransformOperationType type);
void APS5_VABI _ZN7WebCore23ScaleTransformOperationC1EdddNS_18TransformOperation13OperationTypeE(WebCore::ScaleTransformOperation* self, double sx, double sy, double sz, WebCore::LegacyTransformOperationType type);
void APS5_VABI _ZN7WebCore23ScaleTransformOperationC2EdddNS_18TransformOperation13OperationTypeE(WebCore::ScaleTransformOperation* self, double sx, double sy, double sz, WebCore::LegacyTransformOperationType type);
void APS5_VABI _ZN7WebCore23ScaleTransformOperationD0Ev(WebCore::ScaleTransformOperation* self);
void APS5_VABI _ZN7WebCore23ScaleTransformOperationD1Ev(WebCore::ScaleTransformOperation* self);
void APS5_VABI _ZN7WebCore23ScaleTransformOperationD2Ev(WebCore::ScaleTransformOperation* self);
WebCore::LegacyTransformOperation** APS5_VABI _ZNK7WebCore23ScaleTransformOperation5cloneEv(WebCore::LegacyTransformOperation** result, const WebCore::ScaleTransformOperation* self);
double APS5_VABI _ZNK7WebCore23ScaleTransformOperation1xEv(const WebCore::ScaleTransformOperation* self);
double APS5_VABI _ZNK7WebCore23ScaleTransformOperation1yEv(const WebCore::ScaleTransformOperation* self);
double APS5_VABI _ZNK7WebCore23ScaleTransformOperation1zEv(const WebCore::ScaleTransformOperation* self);
bool APS5_VABI _ZNK7WebCore23ScaleTransformOperationeqERKNS_18TransformOperationE(const WebCore::ScaleTransformOperation* self, const WebCore::LegacyTransformOperation& other);
WebCore::LegacyTransformOperation** APS5_VABI _ZN7WebCore23ScaleTransformOperation5blendEPKNS_18TransformOperationEdb(WebCore::LegacyTransformOperation** result, WebCore::ScaleTransformOperation* self, const WebCore::LegacyTransformOperation* from, double progress, bool blendToIdentity);
bool APS5_VABI _ZNK7WebCore23ScaleTransformOperation10isIdentityEv(const WebCore::ScaleTransformOperation* self);
bool APS5_VABI _ZNK7WebCore23ScaleTransformOperation19isRepresentableIn2DEv(const WebCore::ScaleTransformOperation* self);
bool APS5_VABI _ZNK7WebCore23ScaleTransformOperation27isAffectedByTransformOriginEv(const WebCore::ScaleTransformOperation* self);
bool APS5_VABI _ZNK7WebCore23ScaleTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(const WebCore::ScaleTransformOperation* self, WebCore::TransformationMatrix& transform, const WebCore::FloatSize& borderBoxSize);
void APS5_VABI _ZNK7WebCore23ScaleTransformOperation4dumpERN3WTF10TextStreamE(const WebCore::ScaleTransformOperation* self, NKWebKit::WtfAbi::TextStream& stream);

}
