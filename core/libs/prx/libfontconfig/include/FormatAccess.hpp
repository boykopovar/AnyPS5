#pragma once

#include "prx/libfontconfig/include/Types.hpp"
#include <string>
#include <string_view>
#include <vector>

std::vector<std::string> FontconfigLanguages_nid_no_patch(const FcLangSet* set, bool enumerate = false);
std::string FontconfigDowncase_nid_no_patch(std::string_view text);
std::string FontconfigReadGuestCString_nid_no_patch(const char* source, const char* caller);
bool FontconfigGlobMatch_nid_no_patch(std::string_view glob, std::string_view text);
std::vector<FcValue> FontconfigPatternValues_nid_no_patch(const FcPattern* pattern, std::string_view object);
