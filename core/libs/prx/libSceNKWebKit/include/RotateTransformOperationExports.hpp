#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/RegionExports.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

#include <cstddef>

namespace WebCore {

struct RotateTransformOperation : TransformOperation {
    double m_x;
    double m_y;
    double m_z;
    double m_angle;
};

static_assert(sizeof(RotateTransformOperation) == 48);
static_assert(offsetof(RotateTransformOperation, m_x) == 16);

}

extern "C" {

WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore24RotateTransformOperation6createEdNS_18TransformOperation13OperationTypeE(WebCore::TransformOperationRef* result, double angle, WebCore::TransformOperation::Type type);
WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore24RotateTransformOperation6createEddddNS_18TransformOperation13OperationTypeE(WebCore::TransformOperationRef* result, double x, double y, double z, double angle, WebCore::TransformOperation::Type type);
void APS5_VABI _ZN7WebCore24RotateTransformOperationC1EddddNS_18TransformOperation13OperationTypeE(WebCore::RotateTransformOperation* self, double x, double y, double z, double angle, WebCore::TransformOperation::Type type);
void APS5_VABI _ZN7WebCore24RotateTransformOperationC2EddddNS_18TransformOperation13OperationTypeE(WebCore::RotateTransformOperation* self, double x, double y, double z, double angle, WebCore::TransformOperation::Type type);
void APS5_VABI _ZN7WebCore24RotateTransformOperationD0Ev(WebCore::RotateTransformOperation* self);
void APS5_VABI _ZN7WebCore24RotateTransformOperationD1Ev(WebCore::RotateTransformOperation* self);
void APS5_VABI _ZN7WebCore24RotateTransformOperationD2Ev(WebCore::RotateTransformOperation* self);
double APS5_VABI _ZNK7WebCore24RotateTransformOperation1xEv(const WebCore::RotateTransformOperation* self);
double APS5_VABI _ZNK7WebCore24RotateTransformOperation1yEv(const WebCore::RotateTransformOperation* self);
double APS5_VABI _ZNK7WebCore24RotateTransformOperation1zEv(const WebCore::RotateTransformOperation* self);
double APS5_VABI _ZNK7WebCore24RotateTransformOperation5angleEv(const WebCore::RotateTransformOperation* self);
bool APS5_VABI _ZNK7WebCore24RotateTransformOperation10isIdentityEv(const WebCore::RotateTransformOperation* self);
bool APS5_VABI _ZNK7WebCore24RotateTransformOperation19isRepresentableIn2DEv(const WebCore::RotateTransformOperation* self);
bool APS5_VABI _ZNK7WebCore24RotateTransformOperation27isAffectedByTransformOriginEv(const WebCore::RotateTransformOperation* self);
bool APS5_VABI _ZNK7WebCore24RotateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(const WebCore::RotateTransformOperation* self, WebCore::TransformationMatrix& transform, const WebCore::FloatSize& borderBoxSize);
WebCore::TransformOperationRef* APS5_VABI _ZNK7WebCore24RotateTransformOperation5cloneEv(WebCore::TransformOperationRef* result, const WebCore::RotateTransformOperation* self);
bool APS5_VABI _ZNK7WebCore24RotateTransformOperationeqERKNS_18TransformOperationE(const WebCore::RotateTransformOperation* self, const WebCore::TransformOperation& other);
WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore24RotateTransformOperation5blendEPKNS_18TransformOperationEdb(WebCore::TransformOperationRef* result, WebCore::RotateTransformOperation* self, const WebCore::TransformOperation* from, double progress, bool blendToIdentity);
void APS5_VABI _ZNK7WebCore24RotateTransformOperation4dumpERN3WTF10TextStreamE(const WebCore::RotateTransformOperation* self, NKWebKit::WtfAbi::TextStream& stream);

}
