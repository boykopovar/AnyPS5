#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/IdentifierRepAbi.hpp"

extern "C" {

WebCore::IdentifierRep* APS5_VABI _ZN7WebCore13IdentifierRep3getEPKc(const char* name);
WebCore::IdentifierRep* APS5_VABI _ZN7WebCore13IdentifierRep3getEi(int number);
bool APS5_VABI _ZN7WebCore13IdentifierRep7isValidEPS0_(WebCore::IdentifierRep* identifier);

}
