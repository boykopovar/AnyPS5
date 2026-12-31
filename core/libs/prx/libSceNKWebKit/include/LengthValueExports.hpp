#pragma once

#include "prx/libSceNKWebKit/src/LengthValue.hpp"

extern "C" {

NKWebKit::Lengths::CalculationValue** APS5_VABI _ZN7WebCore16CalculationValue6createESt10unique_ptrINS_18CalcExpressionNodeESt14default_deleteIS2_EENS_10ValueRangeE(NKWebKit::Lengths::CalculationValue** result, std::unique_ptr<NKWebKit::Lengths::CalcExpressionNode>& expression, NKWebKit::Lengths::ValueRange range);
void APS5_VABI _ZN7WebCore6LengthC1EON3WTF3RefINS_16CalculationValueENS1_13DumbPtrTraitsIS3_EEEE(WebCore::Length* self, NKWebKit::Lengths::CalculationValue** value);
void APS5_VABI _ZN7WebCore6LengthC2EON3WTF3RefINS_16CalculationValueENS1_13DumbPtrTraitsIS3_EEEE(WebCore::Length* self, NKWebKit::Lengths::CalculationValue** value);
void APS5_VABI _ZNK7WebCore6Length3refEv(const unsigned* self);
void APS5_VABI _ZNK7WebCore6Length5derefEv(const unsigned* self);
float APS5_VABI _ZNK7WebCore6Length21nonNanCalculatedValueEi(const WebCore::Length* self, int maxValue);

}
