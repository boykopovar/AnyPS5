#pragma once

#include "prx/libSceNKWebKit/src/LengthValue.hpp"

extern "C" {

NKWebKit::Lengths::CalculationValue** APS5_VABI _ZN7WebCore16CalculationValue6createESt10unique_ptrINS_18CalcExpressionNodeESt14default_deleteIS2_EENS_10ValueRangeE(NKWebKit::Lengths::CalculationValue** result, std::unique_ptr<NKWebKit::Lengths::CalcExpressionNode>& expression, NKWebKit::Lengths::ValueRange range);
void APS5_VABI _ZNK7WebCore6Length3refEv(const unsigned* self);
void APS5_VABI _ZNK7WebCore6Length5derefEv(const unsigned* self);

}
