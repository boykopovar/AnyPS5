#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/include/WtfSha1Exports.hpp"

extern "C" {

Jsc::WtfAbi::StringImpl** APS5_VABI _ZN3WTF14AtomStringImpl3addEPKh(Jsc::WtfAbi::StringImpl** result, const unsigned char* characters);
Jsc::WtfAbi::StringImpl** APS5_VABI _ZN3WTF14AtomStringImpl3addEPKDs(Jsc::WtfAbi::StringImpl** result, const char16_t* characters);
Jsc::WtfAbi::OptionalString* APS5_VABI _ZN3WTF11Persistence5CoderINS_10AtomStringEE6decodeERNS0_7DecoderE(
    Jsc::WtfAbi::OptionalString* result, Jsc::WtfAbi::PersistenceDecoder* decoder);

}
