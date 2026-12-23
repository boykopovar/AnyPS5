#pragma once

#include <vector>

namespace LibreSsl3Internal {

std::vector<unsigned char> EncodeX509Name_nid_no_patch(const void* name);

}
