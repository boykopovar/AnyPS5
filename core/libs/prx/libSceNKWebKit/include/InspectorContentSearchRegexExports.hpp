#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/include/YarrRegularExpressionExports.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

namespace NKWebKit::InspectorAbi {

inline constexpr int SearchStringTypeRegex = 0;
inline constexpr int SearchStringTypeExactString = 1;
inline constexpr int SearchStringTypeContainsString = 2;

}

extern "C" {

NKWebKit::JsonAbi::Ref<NKWebKit::JsonAbi::Array> APS5_VABI _ZN9Inspector22ContentSearchUtilities19searchInTextByLinesERKN3WTF6StringES4_bb(const Jsc::YarrAbi::StringReference* text, const Jsc::YarrAbi::StringReference* query, bool caseSensitive, bool isRegex);
Jsc::YarrAbi::RegularExpression* APS5_VABI _ZN9Inspector22ContentSearchUtilities38createRegularExpressionForSearchStringERKN3WTF6StringEbNS0_16SearchStringTypeE(Jsc::YarrAbi::RegularExpression* result, const Jsc::YarrAbi::StringReference* searchString, bool caseSensitive, int type);
int APS5_VABI _ZN9Inspector22ContentSearchUtilities29countRegularExpressionMatchesERKN3JSC4Yarr17RegularExpressionERKN3WTF6StringE(const Jsc::YarrAbi::RegularExpression* regex, const Jsc::YarrAbi::StringReference* content);
NKWebKit::WtfAbi::String APS5_VABI _ZN9Inspector22ContentSearchUtilities26findStylesheetSourceMapURLERKN3WTF6StringE(const Jsc::YarrAbi::StringReference* content);

}
