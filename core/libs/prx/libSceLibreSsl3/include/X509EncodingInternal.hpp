#pragma once

#include <span>
#include <vector>

namespace LibreSsl3Internal {

std::vector<unsigned char> EncodeCertificateInfo_nid_no_patch(const void* guestInfo, std::span<const unsigned char> algorithm);

}
