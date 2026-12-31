#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/include/YarrRegularExpressionExports.hpp"

extern "C" {
void APS5_VABI _ZN3JSC4Yarr17RegularExpressionC1ERKS1_(Jsc::YarrAbi::RegularExpression* self, const Jsc::YarrAbi::RegularExpression* other);
void APS5_VABI _ZN3JSC4Yarr17RegularExpressionC2ERKS1_(Jsc::YarrAbi::RegularExpression* self, const Jsc::YarrAbi::RegularExpression* other);
void APS5_VABI _ZN3JSC4Yarr17RegularExpressionD1Ev(Jsc::YarrAbi::RegularExpression* self);
void APS5_VABI _ZN3JSC4Yarr17RegularExpressionD2Ev(Jsc::YarrAbi::RegularExpression* self);
Jsc::YarrAbi::RegularExpression* APS5_VABI _ZN3JSC4Yarr17RegularExpressionaSERKS1_(Jsc::YarrAbi::RegularExpression* self, const Jsc::YarrAbi::RegularExpression* other);
int APS5_VABI _ZNK3JSC4Yarr17RegularExpression13matchedLengthEv(const Jsc::YarrAbi::RegularExpression* self);
}
